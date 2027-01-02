#include "DecodeSequenceCounter.h"
#include "DecodeChronology.h"
#include "DecodeMessageNormalization.h"
#include "DecodeUtcTime.h"

DecodeSequenceCounter::DecodeSequenceCounter(QObject* parent) : QObject(parent)
{
    m_expiry.setSingleShot(true);
    m_expiry.setTimerType(Qt::PreciseTimer);
    connect(&m_expiry, &QTimer::timeout, this, [this] {
        // Retain the identities so a re-sort cannot revive an expired badge.
        m_count = 0;
        emit countChanged();
    });
}

void DecodeSequenceCounter::setModel(DecodeListModel* model)
{
    if (m_model == model) return;
    if (m_model) disconnect(m_model, nullptr, this, nullptr);
    m_model = model;
    if (model) {
        connect(model, &QAbstractItemModel::rowsInserted, this,
                [this](QModelIndex const&, int first, int last) { observeRange(first, last); });
        connect(model, &QAbstractItemModel::dataChanged, this,
                [this](QModelIndex const& first, QModelIndex const& last) {
                    observeRange(first.row(), last.row());
                });
        connect(model, &QAbstractItemModel::modelReset, this, &DecodeSequenceCounter::refresh);
        connect(model, &DecodeListModel::snapshotApplied, this, [this] {
            // A budgeted replacement can remove rows before inserting the
            // next tranche. Only an empty *completed* snapshot means Clear.
            if (m_model->count() == 0) reset();
            publish();
        });
        connect(model, &QObject::destroyed, this, [this] {
            m_model = nullptr;
            refresh();
            emit modelChanged();
        });
    }
    refresh();
    emit modelChanged();
}

void DecodeSequenceCounter::setMode(QString mode)
{
    mode = mode.trimmed().toUpper();
    if (m_mode == mode) return;
    m_mode = mode;
    refresh();
    emit modeChanged();
}

void DecodeSequenceCounter::setPeriodMs(int ms)
{
    if (ms <= 0 || m_periodMs == ms) return;
    m_periodMs = ms;
    refresh();
    emit periodMsChanged();
}

void DecodeSequenceCounter::reset()
{
    m_seen.clear();
    m_slot = -1;
    m_changed = true;
}

void DecodeSequenceCounter::refresh()
{
    reset();
    if (m_model) observeRange(0, m_model->count() - 1);
    publish();
}

void DecodeSequenceCounter::observeRange(int first, int last)
{
    for (int i = first; i <= last; ++i)
        observe(m_model->entry(i));
}

void DecodeSequenceCounter::observeRows(QVariantList const& rows)
{
    if (m_model) return;
    if (rows.isEmpty()) reset();
    for (auto const& row : rows) observe(row.toMap());
    publish();
}

void DecodeSequenceCounter::observe(QVariantMap const& row)
{
    if (row.value(QStringLiteral("isSeparator")).toBool()
        || row.value(QStringLiteral("isTx")).toBool()
        || row.value(QStringLiteral("db")).toString().trimmed().compare(QLatin1String("TX"), Qt::CaseInsensitive) == 0)
        return;

    // The row's UTC belongs to the decoded audio. A final/deep pass can
    // arrive after the next period has already started on the wall clock.
    QString time = row.value(QStringLiteral("time")).toString().trimmed();
    if (time.isEmpty()) time = row.value(QStringLiteral("utc")).toString().trimmed();
    int const seconds = time.isEmpty() ? -1 : secondsFromUtcDisplayToken(time);
    qint64 const stamp = row.value(QStringLiteral("timestamp")).toLongLong();
    qint64 slot = -1;
    if (seconds >= 0) {
        // Resolve the date across midnight even for legacy HHmmss-only rows.
        qint64 const anchor = stamp > 0 ? stamp : (m_slot >= 0 ? m_slot * m_periodMs
                                                              : QDateTime::currentMSecsSinceEpoch());
        qint64 const utc = anchor / 1000 + signedUtcSecondDelta(int(anchor / 1000 % 86400), seconds);
        slot = decodeSlotForUtcSecond(utc, m_periodMs);
    } else if (stamp > 0) {
        slot = stamp / m_periodMs;
    }
    if (slot < 0 || slot < m_slot) return;

    QString const message = decodium::decode_message::canonicalDecodeMessage(
        row.value(QStringLiteral("message")).toString());
    if (message.isEmpty()) return;
    if (slot != m_slot) {
        m_slot = slot;
        m_seen.clear();
    }
    // Match Full Spectrum's own frequency grouping and AP normalisation.
    // SNR, DT, colours and other enrichment may change on later passes.
    QString const freq = decodeDisplayFrequencyKey(row.value(QStringLiteral("freq")).toString(), m_mode);
    auto const previousSize = m_seen.size();
    m_seen.insert(freq + QLatin1Char('|') + message);
    if (m_seen.size() != previousSize) m_changed = true;
}

void DecodeSequenceCounter::publish()
{
    if (!m_changed) return;
    m_changed = false;
    // Preserve the existing one-period grace during TX or a quiet band.
    // The wall clock only controls visibility, never the sequence identity.
    if (m_seen.isEmpty()) {
        m_expiry.stop();
    } else {
        auto const elapsed = QDateTime::currentMSecsSinceEpoch() % m_periodMs;
        m_expiry.start(int(2LL * m_periodMs - elapsed));
    }
    if (m_count == m_seen.size()) return;
    m_count = m_seen.size();
    emit countChanged();
}
