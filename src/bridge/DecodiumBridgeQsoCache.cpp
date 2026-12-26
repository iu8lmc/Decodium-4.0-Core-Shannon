#include "DecodiumBridge.h"
#include "DecodiumBridgeQsoCacheInternal.h"
#include <QAbstractListModel>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QMutexLocker>
#include <QPointer>
#include <QRegularExpression>
#include <QThread>
#include <QTimer>
#include <utility>

extern int decodiumBridgeCountAdifRecords(const QString&);
extern void decodiumBridgeLogbookLog(const QString&);

int         DecodiumBridge::qsoCount()         const
{
    if (m_qsoCountCache < 0) {
        QElapsedTimer timer;
        timer.start();
        m_qsoCountCache = decodiumBridgeCountAdifRecords(effectiveAdifLogPath());
        if (timer.elapsed() > 100) {
            decodiumBridgeLogbookLog(QStringLiteral("qsoCount lightweight count: qsos=%1 elapsed=%2ms")
                          .arg(m_qsoCountCache)
                          .arg(timer.elapsed()));
        }
    }
    return m_qsoCountCache;
}

void DecodiumBridge::invalidateQsoSearchCache()
{
    QMutexLocker locker(&m_qsoSearchCacheMutex);
    m_qsoSearchCacheGeneration.fetch_add(1, std::memory_order_relaxed);
    m_qsoSearchCacheReady = false;
    m_qsoSearchCachePath.clear();
    m_qsoSearchCacheModified = QDateTime();
    m_qsoSearchCacheSize = -1;
    m_qsoSearchCacheRows.clear();
    m_qsoSearchCacheStats.clear();
    m_qsoSearchCacheIndex = {};
}

QString DecodiumBridge::qsoLogRevision() const
{
    QString const path = effectiveAdifLogPath();
    QFileInfo const info(path);
    return QStringLiteral("%1\n%2\n%3\n%4")
        .arg(path)
        .arg(info.exists() ? info.lastModified().toMSecsSinceEpoch() : 0)
        .arg(info.exists() ? info.size() : 0)
        .arg(m_qsoSearchCacheGeneration.load(std::memory_order_relaxed));
}

void DecodiumBridge::warmLogCacheAsync()
{
    startLogCacheWarmup(effectiveAdifLogPath(), {}, -1, {});
}

void DecodiumBridge::startLogCacheWarmup(QString const& path, QDateTime const& previousModified,
                                         qint64 previousSize, QByteArray const& append)
{
    QFileInfo const info(path);
    QDateTime const modified = info.exists() ? info.lastModified() : QDateTime();
    qint64 const size = info.exists() ? info.size() : 0;
    QString const grid = m_grid;
    quint64 generation;
    QsoLogSnapshot base;
    {
        QMutexLocker locker(&m_qsoSearchCacheMutex);
        if (!append.isEmpty()) {
            m_qsoSearchCacheGeneration.fetch_add(1, std::memory_order_relaxed);
            if (m_qsoSearchCacheReady && !m_qsoSearchWarmupInProgress
                && previousSize >= 0 && previousModified.isValid()
                && m_qsoSearchCachePath == path && m_qsoSearchCacheSize == previousSize
                && m_qsoSearchCacheModified == previousModified && m_qsoSearchCacheIndex.cleanBoundary) {
                base.path = path;
                base.modified = modified;
                base.size = size;
                base.rows.swap(m_qsoSearchCacheRows);
                base.stats.swap(m_qsoSearchCacheStats);
                base.index = std::move(m_qsoSearchCacheIndex);
            }
            m_qsoSearchCacheReady = false;
            m_qsoSearchCacheRows.clear();
            m_qsoSearchCacheStats.clear();
            m_qsoSearchCacheIndex = {};
        } else if (m_qsoSearchCacheReady && m_qsoSearchCachePath == path
            && m_qsoSearchCacheIndex.myGrid == grid.trimmed().toUpper()
            && m_qsoSearchCacheModified == modified && m_qsoSearchCacheSize == size) {
            return;
        }
        if (m_qsoSearchWarmupInProgress) {
            return;
        }
        m_qsoSearchWarmupInProgress = true;
        generation = m_qsoSearchCacheGeneration.load(std::memory_order_relaxed);
    }

    QPointer<DecodiumBridge> guard(this);

    QThread* worker = QThread::create([guard, path, grid, generation, previousSize, append,
                                       snapshot = std::move(base)]() mutable {
        bool extended = false;
        if (snapshot.index.cleanBoundary) {
            // Verify the exact bytes flushed by the text-mode writer before
            // reusing export indices. Concurrent writes force a full read.
            QByteArray expected = append;
#ifdef Q_OS_WIN
            expected.replace("\n", "\r\n");
#endif
            QFile file(path);
            if (snapshot.size - previousSize == expected.size()
                && file.open(QIODevice::ReadOnly) && file.seek(previousSize)
                && file.read(expected.size()) == expected && file.atEnd()) {
                extended = extendQsoLogSnapshot(snapshot, expected, grid);
            }
        }
        if (!extended) {
            snapshot = {};
            snapshot = buildQsoLogSnapshot(path, grid);
        }
        if (!guard) {
            return;
        }

        QMetaObject::invokeMethod(guard.data(), [guard, snapshot = std::move(snapshot), generation]() {
            if (!guard) {
                return;
            }

            QFileInfo const current(snapshot.path);
            bool restartNeeded = guard->effectiveAdifLogPath() != snapshot.path
                || snapshot.size != (current.exists() ? current.size() : 0)
                || snapshot.modified != (current.exists() ? current.lastModified() : QDateTime())
                || snapshot.index.myGrid != guard->m_grid.trimmed().toUpper();
            {
                QMutexLocker locker(&guard->m_qsoSearchCacheMutex);
                if (!restartNeeded && generation == guard->m_qsoSearchCacheGeneration.load(std::memory_order_relaxed)) {
                    guard->m_qsoSearchCachePath = snapshot.path;
                    guard->m_qsoSearchCacheModified = snapshot.modified;
                    guard->m_qsoSearchCacheSize = snapshot.size;
                    guard->m_qsoSearchCacheRows = snapshot.rows;
                    guard->m_qsoSearchCacheStats = snapshot.stats;
                    guard->m_qsoSearchCacheIndex = snapshot.index;
                    guard->m_qsoSearchCacheReady = true;
                } else {
                    restartNeeded = true;
                }
                guard->m_qsoSearchWarmupInProgress = false;
            }

            if (restartNeeded) {
                QTimer::singleShot(0, guard.data(), [guard]() {
                    if (guard) {
                        guard->warmLogCacheAsync();
                    }
                });
                return;
            }
            emit guard->qsoLogCacheChanged();
        }, Qt::QueuedConnection);
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start(QThread::LowestPriority);
}

bool DecodiumBridge::currentQsoRows(QString& path, QList<QsoLogRow>& rows, QVariantMap& stats) const
{
    path = effectiveAdifLogPath();
    QFileInfo const info(path);
    QDateTime const modified = info.exists() ? info.lastModified() : QDateTime();
    qint64 const size = info.exists() ? info.size() : 0;
    {
        QMutexLocker locker(&m_qsoSearchCacheMutex);
        if (m_qsoSearchCacheReady && m_qsoSearchCachePath == path
            && m_qsoSearchCacheIndex.myGrid == m_grid.trimmed().toUpper()
            && m_qsoSearchCacheModified == modified && m_qsoSearchCacheSize == size) {
            rows = m_qsoSearchCacheRows;
            stats = m_qsoSearchCacheStats;
            return true;
        }
        if (m_qsoSearchWarmupInProgress) return false;
    }

    // Synchronous callers of searchQsos/getQsoStats retain their cold-load API.
    auto snapshot = buildQsoLogSnapshot(path, m_grid);
    QMutexLocker locker(&m_qsoSearchCacheMutex);
    m_qsoSearchCachePath = snapshot.path;
    m_qsoSearchCacheModified = snapshot.modified;
    m_qsoSearchCacheSize = snapshot.size;
    m_qsoSearchCacheRows = std::move(snapshot.rows);
    m_qsoSearchCacheStats = std::move(snapshot.stats);
    m_qsoSearchCacheIndex = std::move(snapshot.index);
    m_qsoSearchCacheReady = true;
    rows = m_qsoSearchCacheRows;
    stats = m_qsoSearchCacheStats;
    return true;
}

namespace {
struct QsoFilter
{
    QString needle, band, mode, from, to;

    QsoFilter(QString const& text, QString const& bandName, QString const& modeName,
              QString fromDate = {}, QString toDate = {})
        : needle(text.trimmed().toUpper()), band(bandName.trimmed().toUpper()),
          mode(modeName.trimmed().toUpper())
    {
        static const QRegularExpression nonDigits {R"([^0-9])"};
        from = fromDate.remove(nonDigits);
        to = toDate.remove(nonDigits);
    }

    bool empty() const
    {
        return needle.isEmpty() && band.isEmpty() && mode.isEmpty() && from.isEmpty() && to.isEmpty();
    }

    bool matches(QsoLogRow const& row) const
    {
        if (!band.isEmpty() && row.band != band) return false;
        if (!mode.isEmpty() && row.mode != mode) return false;
        if (!from.isEmpty() || !to.isEmpty()) {
            auto const date = row.dateTime.left(10).remove(QLatin1Char('-'));
            if ((!from.isEmpty() && date < from) || (!to.isEmpty() && date > to)) return false;
        }
        return needle.isEmpty() || row.call.contains(needle) || row.grid.contains(needle)
            || row.comment.toUpper().contains(needle) || row.dateTime.contains(needle)
            || row.band.contains(needle) || row.mode.contains(needle);
    }
};

// One model per browser. The immutable Qt list is shared with the bridge.
// A filter only stores matching offsets. QML receives maps for requested rows.
class QsoListModel final : public QAbstractListModel
{
public:
    using QAbstractListModel::QAbstractListModel;

    QHash<int, QByteArray> roleNames() const override
    {
        return {{Qt::UserRole, "qso"}};
    }

    int rowCount(QModelIndex const& parent = {}) const override
    {
        return parent.isValid() ? 0 : static_cast<int>(filtered ? offsets.size() : source.size());
    }

    QVariant data(QModelIndex const& idx, int role) const override
    {
        if (role != Qt::UserRole || !idx.isValid() || idx.column() != 0
            || idx.row() < 0 || idx.row() >= rowCount()) return {};
        int const i = filtered ? offsets.at(idx.row()) : idx.row();
        return source.at(i).toMap(path);
    }

    QVariantList exportSelection() const
    {
        QVariantList result;
        result.reserve(rowCount());
        for (int i = 0; i < rowCount(); ++i) {
            auto const& row = source.at(filtered ? offsets.at(i) : i);
            result.append(QVariantMap {
                {QStringLiteral("exportIndex"), row.exportIndex},
                {QStringLiteral("exportLogPath"), path},
                {QStringLiteral("exportFingerprint"), QString::fromLatin1(row.fingerprint.toHex())}
            });
        }
        return result;
    }

    QVariantMap refresh(QString const& file, QList<QsoLogRow> const& rows,
                        QVariantMap const& allStats, QsoFilter const& filter)
    {
        QList<int> matches;
        QsoStatistics stats;
        bool const useFilter = !filter.empty();
        if (useFilter) {
            for (qsizetype i = 0; i < rows.size(); ++i) {
                if (!filter.matches(rows.at(i))) continue;
                matches.append(static_cast<int>(i));
                stats.add(rows.at(i));
            }
        }
        if (path != file || !source.isSharedWith(rows) || filtered != useFilter || offsets != matches) {
            beginResetModel();
            path = file;
            source = rows;
            filtered = useFilter;
            offsets = std::move(matches);
            endResetModel();
        }
        return filtered ? stats.result(offsets.size()) : allStats;
    }

private:
    QString path;
    QList<QsoLogRow> source;
    QList<int> offsets;
    bool filtered {false};
};
} // namespace

QAbstractItemModel* DecodiumBridge::createQsoListModel(QObject* owner)
{
    return owner ? new QsoListModel(owner) : nullptr;
}

QVariantList DecodiumBridge::exportSelectionForQsoListModel(QAbstractItemModel* model) const
{
    auto const* list = dynamic_cast<QsoListModel const*>(model);
    return list ? list->exportSelection() : QVariantList{};
}

QVariantMap DecodiumBridge::refreshQsoListModel(QAbstractItemModel* model, const QString& search,
                                                const QString& band, const QString& mode) const
{
    auto* list = dynamic_cast<QsoListModel*>(model);
    if (!list) return {};
    QString path;
    QList<QsoLogRow> rows;
    QVariantMap stats;
    currentQsoRows(path, rows, stats);
    return list->refresh(path, rows, stats, QsoFilter(search, band, mode));
}

QVariantList DecodiumBridge::searchQsos(const QString& search,
                                       const QString& band,
                                       const QString& mode,
                                       const QString& fromDate,
                                       const QString& toDate) const
{
    QElapsedTimer timer;
    timer.start();
    QString path;
    QList<QsoLogRow> rows;
    QVariantMap stats;
    if (!currentQsoRows(path, rows, stats)) return {};
    QsoFilter const filter(search, band, mode, fromDate, toDate);
    QVariantList results;
    if (filter.empty()) results.reserve(rows.size());
    for (auto const& row : std::as_const(rows)) {
        if (filter.matches(row)) results.append(row.toMap(path));
    }
    if (timer.elapsed() > 250) {
        decodiumBridgeLogbookLog(QStringLiteral("searchQsos: rows=%1 results=%2 elapsed=%3ms")
                      .arg(rows.size()).arg(results.size()).arg(timer.elapsed()));
    }
    return results;
}

QVariantMap DecodiumBridge::getQsoStats() const
{
    QString path;
    QList<QsoLogRow> rows;
    QVariantMap stats;
    currentQsoRows(path, rows, stats);
    return stats;
}
