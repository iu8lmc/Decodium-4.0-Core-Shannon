#include "FlexRadioControls.h"

#include "FlexTrace.h"

#include <QMetaObject>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace decodium::flex {

namespace {

constexpr int kSendGapMs = 40;       // un cursore trascinato: un comando ogni tanto
constexpr int kEchoShieldMs = 500;   // dopo averlo toccato, l'eco della radio non lo riporta indietro
constexpr int kChangedGapMs = 30;    // il pannello si aggiorna a scaglioni
constexpr int kMetersGapMs = 100;    // 10 volte al secondo bastano

QString boolText(bool on) { return on ? QStringLiteral("1") : QStringLiteral("0"); }

} // namespace

// ── regole ──────────────────────────────────────────────────────────────────

const QHash<QString, FlexRadioControls::Rule>& FlexRadioControls::sliceRules()
{
    static const QHash<QString, Rule> rules = [] {
        QHash<QString, Rule> r;
        const auto flag = [&r](const char* key) { r.insert(QLatin1String(key), Rule{Kind::Bool, 0, 1, {}}); };
        const auto level = [&r](const char* key, int lo, int hi) {
            r.insert(QLatin1String(key), Rule{Kind::Int, lo, hi, {}});
        };
        for (const char* key : {"nb", "wnb", "nr", "anf", "apf", "squelch", "rit_on", "xit_on", "audio_mute"})
            flag(key);
        for (const char* key : {"nb_level", "wnb_level", "nr_level", "anf_level", "apf_level", "squelch_level",
                                "agc_threshold", "agc_off_level", "audio_level", "audio_pan"})
            level(key, 0, 100);
        level("rit_freq", -99999, 99999);
        level("xit_freq", -99999, 99999);
        level("step", 1, 1000000);
        r.insert(QStringLiteral("agc_mode"),
                 Rule{Kind::Enum, 0, 0, {QStringLiteral("off"), QStringLiteral("slow"), QStringLiteral("med"),
                                         QStringLiteral("fast")}});
        // Modo e antenne: la lista la da' la radio (mode_list, ant_list, tx_ant_list).
        r.insert(QStringLiteral("mode"), Rule{Kind::Enum, 0, 0, {}});
        r.insert(QStringLiteral("rxant"), Rule{Kind::Enum, 0, 0, {}});
        r.insert(QStringLiteral("txant"), Rule{Kind::Enum, 0, 0, {}});
        return r;
    }();
    return rules;
}

const QHash<QString, FlexRadioControls::Rule>& FlexRadioControls::transmitRules()
{
    static const QHash<QString, Rule> rules = [] {
        QHash<QString, Rule> r;
        r.insert(QStringLiteral("rfpower"), Rule{Kind::Int, 0, 100, {}});
        r.insert(QStringLiteral("tunepower"), Rule{Kind::Int, 0, 100, {}});
        r.insert(QStringLiteral("compander"), Rule{Kind::Bool, 0, 1, {}});
        r.insert(QStringLiteral("compander_level"), Rule{Kind::Int, 0, 100, {}});
        r.insert(QStringLiteral("speech_processor_enable"), Rule{Kind::Bool, 0, 1, {}});
        r.insert(QStringLiteral("speech_processor_level"), Rule{Kind::Int, 0, 2, {}});
        return r;
    }();
    return rules;
}

// ── conversioni ─────────────────────────────────────────────────────────────

QVariant FlexRadioControls::toVariant(const QString& text)
{
    bool ok = false;
    const qlonglong whole = text.toLongLong(&ok);
    if (ok && !text.startsWith(QLatin1Char('+')) && !(text.size() > 1 && text.startsWith(QLatin1Char('0'))))
        return whole;
    if (text.contains(QLatin1Char('.')) && !text.contains(QLatin1Char(',')) && !text.contains(QLatin1Char('^'))) {
        const double real = text.toDouble(&ok);
        if (ok)
            return real;
    }
    return text;
}

QVariantMap FlexRadioControls::toVariantMap(const QMap<QString, QString>& fields)
{
    QVariantMap out;
    for (auto it = fields.constBegin(); it != fields.constEnd(); ++it)
        out.insert(it.key(), toVariant(it.value()));
    return out;
}

QString FlexRadioControls::normalise(const Rule& rule, const QVariant& value, bool* ok)
{
    *ok = false;
    switch (rule.kind) {
    case Kind::Bool: {
        if (value.typeId() == QMetaType::Bool) {
            *ok = true;
            return boolText(value.toBool());
        }
        const QString text = value.toString().trimmed().toLower();
        if (text == QLatin1String("1") || text == QLatin1String("on") || text == QLatin1String("true")) {
            *ok = true;
            return QStringLiteral("1");
        }
        if (text == QLatin1String("0") || text == QLatin1String("off") || text == QLatin1String("false")) {
            *ok = true;
            return QStringLiteral("0");
        }
        return {};
    }
    case Kind::Int: {
        bool numeric = false;
        const double number = value.toDouble(&numeric);
        if (!numeric || !std::isfinite(number))
            return {};
        *ok = true;
        // Un cursore che esce dal bordo si ferma al bordo.
        return QString::number(std::clamp(static_cast<int>(std::lround(number)), rule.lo, rule.hi));
    }
    case Kind::Enum: {
        const QString text = value.toString().trimmed();
        for (const QString& choice : rule.choices) {
            if (choice.compare(text, Qt::CaseInsensitive) == 0) {
                *ok = true;
                return choice;
            }
        }
        return {};
    }
    }
    return {};
}

double FlexRadioControls::scaleMeter(qint16 raw, const QString& unit, double low, double high)
{
    const QString u = unit.trimmed().toLower();
    QList<double> divisors;
    if (u == QLatin1String("dbm") || u == QLatin1String("db") || u == QLatin1String("dbfs"))
        divisors = {128.0};
    else if (u == QLatin1String("volts") || u == QLatin1String("amps"))
        divisors = {256.0, 1024.0};     // la documentazione dice 1/256 in un punto e 1/1024 in un altro
    else if (u == QLatin1String("degc") || u == QLatin1String("degf"))
        divisors = {64.0, 128.0};
    else if (u == QLatin1String("swr"))
        divisors = {128.0, 1.0};
    else
        divisors = {1.0};
    // Quando i fattori possibili sono due, vale quello che porta il valore dentro
    // l'intervallo che la radio dichiara per quel meter.
    const double span = high - low;
    const double margin = std::max(1.0, span * 0.25);
    for (double d : divisors) {
        const double v = static_cast<double>(raw) / d;
        if (span <= 0.0 || (v >= low - margin && v <= high + margin))
            return v;
    }
    return static_cast<double>(raw) / divisors.first();
}

// ── costruzione e stato ─────────────────────────────────────────────────────

FlexRadioControls::FlexRadioControls(QObject* parent)
    : QObject(parent)
{
    m_clock.start();
    m_metersClock.start();
    m_pendingTimer.setSingleShot(true);
    m_pendingTimer.setInterval(kSendGapMs);
    connect(&m_pendingTimer, &QTimer::timeout, this, &FlexRadioControls::flushPending);
    m_changedTimer.setSingleShot(true);
    m_changedTimer.setInterval(kChangedGapMs);
    connect(&m_changedTimer, &QTimer::timeout, this, [this] {
        m_changedDue = false;
        emit changed();
    });
}

void FlexRadioControls::emitChanged()
{
    if (m_changedTimer.isActive()) {
        m_changedDue = true;
        return;
    }
    emit changed();
    m_changedTimer.start();
}

void FlexRadioControls::reset()
{
    m_pendingTimer.stop();
    m_pendingOrder.clear();
    m_pendingCommand.clear();
    m_pendingUndo.clear();
    m_pendingWhat.clear();
    m_touchedMs.clear();
    m_sliceIndex = -1;
    m_slice.clear();
    m_transmit.clear();
    m_radio.clear();
    m_atu.clear();
    m_amplifiers.clear();
    m_amplifierWanted.clear();
    m_txProfiles.clear();
    m_txProfile.clear();
    m_meterDefs.clear();
    m_meters.clear();
    m_lastError.clear();
    emit changed();
    emit metersChanged();
    emit errorChanged();
}

void FlexRadioControls::setMetersWanted(bool on)
{
    setMetersUser(QStringLiteral("default"), on);
}

void FlexRadioControls::setMetersUser(const QString& who, bool on)
{
    const bool before = !m_meterUsers.isEmpty();
    if (on)
        m_meterUsers.insert(who);
    else
        m_meterUsers.remove(who);
    if (before != !m_meterUsers.isEmpty())
        emit metersWantedChanged();
}

void FlexRadioControls::setError(const QString& text)
{
    if (m_lastError == text)
        return;
    m_lastError = text;
    if (!text.isEmpty())
        traceNote(QStringLiteral("controlli: %1").arg(text));
    emit errorChanged();
}

void FlexRadioControls::clearError() { setError(QString()); }

void FlexRadioControls::merge(QMap<QString, QString>& store, const QMap<QString, QString>& update)
{
    const qint64 now = m_clock.elapsed();
    bool differs = false;
    for (auto it = update.constBegin(); it != update.constEnd(); ++it) {
        const auto touched = m_touchedMs.constFind(it.key());
        if (touched != m_touchedMs.constEnd() && now - *touched < kEchoShieldMs)
            continue;   // l'operatore lo sta muovendo: quello che torna e' vecchio
        auto cur = store.find(it.key());
        if (cur == store.end() || *cur != it.value()) {
            store.insert(it.key(), it.value());
            differs = true;
        }
    }
    if (differs)
        emitChanged();
}

void FlexRadioControls::setSlice(int index, const QMap<QString, QString>& fields)
{
    m_sliceIndex = index;
    m_slice = fields;
    emitChanged();
}

void FlexRadioControls::applySliceUpdate(const QMap<QString, QString>& update)
{
    if (m_sliceIndex < 0)
        return;
    merge(m_slice, update);
}

void FlexRadioControls::applyStatus(const QString& object, const QMap<QString, QString>& kvs)
{
    if (object == QLatin1String("transmit")) {
        merge(m_transmit, kvs);
    } else if (object == QLatin1String("radio")) {
        merge(m_radio, kvs);
    } else if (object == QLatin1String("atu")) {
        merge(m_atu, kvs);
    } else if (object.startsWith(QLatin1String("amplifier "))) {
        // "amplifier 0x7BFE73CC ip=... model=PowerGeniusXL serial_num=... ant=... state=IDLE"
        const QString handle = object.mid(10).trimmed();
        if (!handle.isEmpty() && (!kvs.isEmpty() || m_amplifiers.contains(handle))) {
            merge(m_amplifiers[handle], kvs);
            emitChanged();
        }
    } else if (object == QLatin1String("profile tx")) {
        const auto list = kvs.constFind(QStringLiteral("list"));
        if (list != kvs.constEnd()) {
            m_txProfiles = list->split(QLatin1Char('^'), Qt::SkipEmptyParts);
            emitChanged();
        }
        const auto current = kvs.constFind(QStringLiteral("current"));
        if (current != kvs.constEnd() && *current != m_txProfile) {
            const auto touched = m_touchedMs.constFind(QStringLiteral("profile"));
            if (touched == m_touchedMs.constEnd() || m_clock.elapsed() - *touched >= kEchoShieldMs) {
                m_txProfile = *current;
                emitChanged();
            }
        }
    }
}

// ── meter ───────────────────────────────────────────────────────────────────

void FlexRadioControls::applyMeterDefinitions(const QMap<QString, QString>& kvs)
{
    QHash<quint16, MeterDef> found;
    for (auto it = kvs.constBegin(); it != kvs.constEnd(); ++it) {
        const int dot = it.key().indexOf(QLatin1Char('.'));
        if (dot <= 0)
            continue;
        bool ok = false;
        const uint id = it.key().left(dot).toUInt(&ok);
        if (!ok || id > 0xFFFF)
            continue;
        MeterDef& def = found[static_cast<quint16>(id)];
        const QString field = it.key().mid(dot + 1);
        if (field == QLatin1String("nam"))
            def.name = it.value();
        else if (field == QLatin1String("src"))
            def.source = it.value();
        else if (field == QLatin1String("unit"))
            def.unit = it.value();
        else if (field == QLatin1String("low"))
            def.low = it.value().toDouble();
        else if (field == QLatin1String("hi"))
            def.high = it.value().toDouble();
    }
    bool tx = false;
    for (auto it = found.constBegin(); it != found.constEnd(); ++it) {
        m_meterDefs.insert(it.key(), it.value());
        if (it->name == QLatin1String("FWDPWR"))
            tx = true;
    }
    if (tx && !m_meters.value(QStringLiteral("tx")).toBool()) {
        m_meters.insert(QStringLiteral("tx"), true);
        emit metersChanged();
    }
}

void FlexRadioControls::applyMeterValues(const QHash<quint16, qint16>& raw)
{
    bool changedAny = false;
    for (auto it = raw.constBegin(); it != raw.constEnd(); ++it) {
        const auto def = m_meterDefs.constFind(it.key());
        if (def == m_meterDefs.constEnd())
            continue;
        QString key;
        const QString& name = def->name;
        if (name == QLatin1String("FWDPWR"))
            key = QStringLiteral("fwdW");
        else if (name == QLatin1String("REFPWR"))
            key = QStringLiteral("refW");
        else if (name == QLatin1String("SWR"))
            key = QStringLiteral("swr");
        else if (name == QLatin1String("ALC") && def->source.startsWith(QLatin1String("TX")))
            key = QStringLiteral("alc");
        else if (name == QLatin1String("PATEMP"))
            key = QStringLiteral("paTemp");
        else if (name == QLatin1String("+13.8A"))
            key = QStringLiteral("supplyV");
        else
            continue;
        double value = scaleMeter(*it, def->unit, def->low, def->high);
        if (key == QLatin1String("fwdW") || key == QLatin1String("refW"))
            value = std::pow(10.0, value / 10.0) / 1000.0;   // dBm -> W
        if (key == QLatin1String("swr"))
            value = std::max(1.0, value);
        const double previous = m_meters.value(key, -1.0e9).toDouble();
        if (std::abs(previous - value) >= 0.005) {
            m_meters.insert(key, value);
            changedAny = true;
        }
    }
    if (changedAny && !m_meterUsers.isEmpty() && m_metersClock.elapsed() >= kMetersGapMs) {
        m_metersClock.restart();
        emit metersChanged();
    }
}

// ── comandi ─────────────────────────────────────────────────────────────────

void FlexRadioControls::flushPending()
{
    const QStringList order = m_pendingOrder;
    m_pendingOrder.clear();
    for (const QString& key : order) {
        const QString command = m_pendingCommand.take(key);
        const QString what = m_pendingWhat.take(key);
        const std::function<void()> undo = m_pendingUndo.take(key);
        if (command.isEmpty() || !m_sender)
            continue;
        m_sender(command, [this, what, undo](int code, const QString& body) {
            if (code == 0)
                return;
            if (undo)
                undo();
            QString text = tr("The radio refused %1 (code 0x%2)").arg(what).arg(code, 0, 16);
            if (!body.trimmed().isEmpty())
                text += QStringLiteral(": ") + body.trimmed();
            setError(text);
            emitChanged();
        });
    }
}

void FlexRadioControls::sendNow(const QString& command, const QString& what, std::function<void()> undo)
{
    if (!m_sender)
        return;
    m_sender(command, [this, what, undo](int code, const QString& body) {
        if (code == 0)
            return;
        if (undo)
            undo();
        QString text = tr("The radio refused %1 (code 0x%2)").arg(what).arg(code, 0, 16);
        if (!body.trimmed().isEmpty())
            text += QStringLiteral(": ") + body.trimmed();
        setError(text);
        emitChanged();
    });
}

bool FlexRadioControls::sendSet(QMap<QString, QString>& store, const QString& storeKey, const QString& value,
                                const QString& commandKey, const QString& command)
{
    if (!m_sender)
        return false;
    const QString previous = store.value(storeKey);
    const bool had = store.contains(storeKey);
    store.insert(storeKey, value);
    m_touchedMs.insert(storeKey, m_clock.elapsed());
    emitChanged();

    // Il comando va a scaglioni; se ne aspetta uno per lo stesso valore, il nuovo
    // prende il posto del vecchio (e si tiene la fotografia di prima del primo).
    std::function<void()> undo;
    if (m_pendingUndo.contains(commandKey)) {
        undo = m_pendingUndo.value(commandKey);
    } else {
        undo = [this, &store, storeKey, previous, had] {
            // Si torna a com'era prima del primo comando in coda.
            if (had)
                store.insert(storeKey, previous);
            else
                store.remove(storeKey);
            m_touchedMs.remove(storeKey);
        };
    }
    if (!m_pendingOrder.contains(commandKey))
        m_pendingOrder.append(commandKey);
    m_pendingCommand.insert(commandKey, command);
    m_pendingUndo.insert(commandKey, undo);
    m_pendingWhat.insert(commandKey, storeKey);
    if (!m_pendingTimer.isActive())
        m_pendingTimer.start();
    return true;
}

bool FlexRadioControls::setSliceOption(const QString& key, const QVariant& value)
{
    if (m_sliceIndex < 0 || !m_sender)
        return false;
    auto rule = sliceRules().constFind(key);
    if (rule == sliceRules().constEnd())
        return false;
    Rule effective = *rule;
    if (key == QLatin1String("mode"))
        effective.choices = m_slice.value(QStringLiteral("mode_list")).split(QLatin1Char(','), Qt::SkipEmptyParts);
    else if (key == QLatin1String("rxant"))
        effective.choices = m_slice.value(QStringLiteral("ant_list")).split(QLatin1Char(','), Qt::SkipEmptyParts);
    else if (key == QLatin1String("txant"))
        effective.choices = m_slice.value(QStringLiteral("tx_ant_list")).split(QLatin1Char(','), Qt::SkipEmptyParts);
    bool ok = false;
    const QString text = normalise(effective, value, &ok);
    if (!ok)
        return false;
    return sendSet(m_slice, key, text, QStringLiteral("slice:") + key,
                   QStringLiteral("slice set %1 %2=%3").arg(m_sliceIndex).arg(key, text));
}

bool FlexRadioControls::setSliceFilter(int lowHz, int highHz)
{
    if (m_sliceIndex < 0 || !m_sender)
        return false;
    lowHz = std::clamp(lowHz, -12000, 12000);
    highHz = std::clamp(highHz, -12000, 12000);
    if (highHz - lowHz < 10)
        return false;
    const bool undoPending = m_pendingUndo.contains(QStringLiteral("filt"));
    const bool hadHigh = m_slice.contains(QStringLiteral("filter_hi"));
    const QString previousHigh = m_slice.value(QStringLiteral("filter_hi"));
    const bool first = sendSet(m_slice, QStringLiteral("filter_lo"), QString::number(lowHz),
                               QStringLiteral("filt"),
                               QStringLiteral("filt %1 %2 %3").arg(m_sliceIndex).arg(lowHz).arg(highHz));
    if (first) {
        // Una coppia: il secondo valore non manda un altro comando, aggiorna solo
        // lo stato (il comando in coda ha gia' entrambi).
        m_slice.insert(QStringLiteral("filter_hi"), QString::number(highHz));
        m_touchedMs.insert(QStringLiteral("filter_hi"), m_clock.elapsed());
        if (!undoPending) {
            // Se la radio rifiuta, tornano tutti e due.
            const std::function<void()> lowUndo = m_pendingUndo.value(QStringLiteral("filt"));
            m_pendingUndo.insert(QStringLiteral("filt"), [this, lowUndo, hadHigh, previousHigh] {
                lowUndo();
                if (hadHigh)
                    m_slice.insert(QStringLiteral("filter_hi"), previousHigh);
                else
                    m_slice.remove(QStringLiteral("filter_hi"));
                m_touchedMs.remove(QStringLiteral("filter_hi"));
            });
        }
    }
    return first;
}

bool FlexRadioControls::setTransmitOption(const QString& key, const QVariant& value)
{
    if (!m_sender)
        return false;
    const auto rule = transmitRules().constFind(key);
    if (rule == transmitRules().constEnd())
        return false;
    bool ok = false;
    const QString text = normalise(*rule, value, &ok);
    if (!ok)
        return false;
    return sendSet(m_transmit, key, text, QStringLiteral("transmit:") + key,
                   QStringLiteral("transmit set %1=%2").arg(key, text));
}

bool FlexRadioControls::setMixer(const QString& output, const QString& what, int value)
{
    if (!m_sender)
        return false;
    if (output != QLatin1String("lineout") && output != QLatin1String("headphone"))
        return false;
    const QString storeKey = output + QLatin1Char('_') + what;
    if (what == QLatin1String("gain")) {
        const int level = std::clamp(value, 0, 100);
        return sendSet(m_radio, storeKey, QString::number(level), QStringLiteral("mixer:") + storeKey,
                       QStringLiteral("mixer %1 gain %2").arg(output).arg(level));
    }
    if (what == QLatin1String("mute")) {
        const bool on = value != 0;
        return sendSet(m_radio, storeKey, boolText(on), QStringLiteral("mixer:") + storeKey,
                       QStringLiteral("mixer %1 mute %2").arg(output, on ? QStringLiteral("on") : QStringLiteral("off")));
    }
    return false;
}

QVariantList FlexRadioControls::amplifiers() const
{
    QVariantList out;
    for (auto it = m_amplifiers.constBegin(); it != m_amplifiers.constEnd(); ++it) {
        const QMap<QString, QString>& f = it.value();
        const QString state = f.value(QStringLiteral("state")).toUpper();
        QVariantMap m;
        m.insert(QStringLiteral("handle"), it.key());
        m.insert(QStringLiteral("model"), f.value(QStringLiteral("model")));
        m.insert(QStringLiteral("serial"), f.value(QStringLiteral("serial_num")));
        m.insert(QStringLiteral("ip"), f.value(QStringLiteral("ip")));
        m.insert(QStringLiteral("ant"), f.value(QStringLiteral("ant")));
        m.insert(QStringLiteral("state"), state);
        // Come FlexLib: e' in operate ogni stato che non sia STANDBY. Per qualche
        // istante dopo la richiesta si mostra quella, senza aspettare il giro
        // radio -> amplificatore -> radio.
        bool operate = !state.isEmpty() && state != QLatin1String("STANDBY");
        const auto touched = m_touchedMs.constFind(QStringLiteral("amp:") + it.key());
        if (touched != m_touchedMs.constEnd() && m_clock.elapsed() - *touched < 1500
            && m_amplifierWanted.contains(it.key()))
            operate = m_amplifierWanted.value(it.key());
        m.insert(QStringLiteral("operate"), operate);
        m.insert(QStringLiteral("fault"), state == QLatin1String("FAULT"));
        m.insert(QStringLiteral("transmitting"), state.startsWith(QLatin1String("TRANSMIT")));
        m.insert(QStringLiteral("starting"),
                 state == QLatin1String("POWERUP") || state == QLatin1String("SELFCHECK"));
        out << m;
    }
    return out;
}

bool FlexRadioControls::setAmplifierOperate(const QString& handle, bool operate)
{
    if (!m_sender || !m_amplifiers.contains(handle))
        return false;
    // L'handle finisce in un comando: solo cifre esadecimali, con o senza 0x.
    static const QRegularExpression ok(QStringLiteral("^(0[xX])?[0-9A-Fa-f]+$"));
    if (!ok.match(handle).hasMatch())
        return false;
    const QString key = QStringLiteral("amp:") + handle;
    const bool hadWanted = m_amplifierWanted.contains(handle);
    const bool previousWanted = m_amplifierWanted.value(handle, false);
    const qint64 previousTouched = m_touchedMs.value(key, -1);
    m_amplifierWanted.insert(handle, operate);
    m_touchedMs.insert(key, m_clock.elapsed());
    emitChanged();
    // Passato lo scudo si torna a quello che dice la radio.
    QTimer::singleShot(1600, this, [this] { emitChanged(); });
    sendNow(QStringLiteral("amplifier set %1 operate=%2").arg(handle).arg(operate ? 1 : 0),
            tr("the amplifier operate/standby change"),
            [this, handle, key, hadWanted, previousWanted, previousTouched] {
                if (hadWanted)
                    m_amplifierWanted.insert(handle, previousWanted);
                else
                    m_amplifierWanted.remove(handle);
                if (previousTouched >= 0)
                    m_touchedMs.insert(key, previousTouched);
                else
                    m_touchedMs.remove(key);
            });
    return true;
}

void FlexRadioControls::atuStart()
{
    sendNow(QStringLiteral("atu start"), tr("the antenna tuner start"), {});
}

void FlexRadioControls::atuBypass()
{
    sendNow(QStringLiteral("atu bypass"), tr("the antenna tuner bypass"), {});
}

bool FlexRadioControls::loadTxProfile(const QString& name)
{
    if (!m_sender)
        return false;
    if (!m_txProfiles.isEmpty() && !m_txProfiles.contains(name))
        return false;
    QString clean = name;
    clean.remove(QLatin1Char('"'));
    if (clean.trimmed().isEmpty())
        return false;
    const QString previous = m_txProfile;
    m_txProfile = clean;
    m_touchedMs.insert(QStringLiteral("profile"), m_clock.elapsed());
    emitChanged();
    sendNow(QStringLiteral("profile transmit load \"%1\"").arg(clean), tr("the transmit profile"),
            [this, previous, clean] {
                if (m_txProfile == clean)
                    m_txProfile = previous;
            });
    return true;
}

} // namespace decodium::flex
