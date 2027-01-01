#include "CwController.h"
#include "CwAudioLimits.h"
#include "CwCatText.h"
#include <QKeyEvent>
#include <QKeySequence>

#include <algorithm>
#include <cmath>
#include <utility>
#include <QDateTime>
#include <QDebug>
#include <QPointer>
#include <QRegularExpression>

namespace decodium::cw {

namespace {
constexpr int kMinWpm = 5;
constexpr int kMaxWpm = 60;
constexpr int kRxTimeoutMs = 750;
constexpr double kAutoPitchSpanHz = 1000.0;
constexpr int kKeyerRetryIntervalMs = 250;
constexpr int kKeyerRetryLimit = 120;
// A native keyer request normally completes in a few milliseconds, but a
// double CAT bridge (Decodium -> DecoDXLog -> rigctld) can still be draining
// startup/polling work on both worker threads. Ten seconds was short enough
// for the safety timer to issue stop_morse before the queued send_morse had
// reached the downstream rig. Keep the watchdog finite, but allow the CAT
// chain to finish instead of cancelling a valid first macro after start-up.
constexpr int kRigDispatchWatchdogMs = 30000;
// Allow for Hamlib's FIFO polling, CAT latency and some keyer speed drift.
constexpr int kIcomRefillLeadMs = 1500;
const char kGroup[] = "CW";

// The physical Control key maps to Meta on macOS. Leave Command+H/W alone.
#ifdef Q_OS_MACOS
constexpr auto kCwControl = Qt::MetaModifier;
#else
constexpr auto kCwControl = Qt::ControlModifier;
#endif

bool cwActionKey(int key)
{
    return key == Qt::Key_H || key == Qt::Key_W || key == Qt::Key_Space;
}

Qt::Key reservedActionShortcut(const QString& text)
{
    const auto sequence = QKeySequence::fromString(text.trimmed(), QKeySequence::PortableText);
    // A longer sequence sharing this prefix would also intercept the key.
    // The macro editor uses portable names even for settings moved between
    // systems. Reserve the displayed spelling as well as the physical chord.
    if (!sequence.isEmpty() && cwActionKey(sequence[0].key())
        && (sequence[0].keyboardModifiers() == kCwControl
            || sequence[0].keyboardModifiers() == Qt::ControlModifier))
        return sequence[0].key();
    return Qt::Key_unknown;
}

bool looksLikeCwCallsign(const QString& token)
{
    // Keep this deliberately conservative. A CW decoder is allowed to emit
    // partial words, but only callsign-shaped tokens become clickable targets.
    // Both normal prefixes (EA3ABC) and numeric prefixes (3D2ABC) are
    // covered, as are portable suffixes (/P, /MM...).
    static const QRegularExpression callPattern(
        QStringLiteral(R"(^(?:[A-Z]{1,3}\d[A-Z]{1,4}|\d[A-Z]{1,3}\d[A-Z]{1,4})(?:/[A-Z0-9]{1,4})?$)"));
    return callPattern.match(token).hasMatch();
}

QStringList callsFromCwText(const QString& text)
{
    QStringList calls;
    static const QRegularExpression tokenPattern(
        QStringLiteral(R"([A-Z0-9]{2,}(?:/[A-Z0-9]+)?)"),
        QRegularExpression::CaseInsensitiveOption);

    auto it = tokenPattern.globalMatch(text);
    while (it.hasNext()) {
        const QString token = it.next().captured().toUpper();
        if (!looksLikeCwCallsign(token))
            continue;

        // Keep the most recently heard station at the right-hand end, while
        // preserving one chip per station in the compact UI.
        calls.removeAll(token);
        calls.append(token);
    }

    constexpr int kMaxClickableCalls = 16;
    while (calls.size() > kMaxClickableCalls)
        calls.removeFirst();
    return calls;
}

// A serial keyer and a K1EL WinKeyer are local devices opened through
// QSerialPort.  rigctld endpoints are commonly written as host:port, which
// QSerialPort otherwise tries to open as a (non-existent) device name and
// leaves the operator with the misleading "keyer is not open" message.
bool looksLikeTcpEndpoint(const QString& candidate)
{
    const QString value = candidate.trimmed();
    if (value.isEmpty())
        return false;

    static const QRegularExpression uriScheme(
        QStringLiteral(R"(^(?:tcp|rigctld|http|https|ws|wss)://)"),
        QRegularExpression::CaseInsensitiveOption);
    if (uriScheme.match(value).hasMatch())
        return true;

    // IPv6 endpoints use the conventional [address]:port spelling.
    static const QRegularExpression ipv6Endpoint(
        QStringLiteral(R"(^\[[0-9A-Fa-f:.]+\]:\d{1,5}$)"));
    if (ipv6Endpoint.match(value).hasMatch())
        return true;

    // Covers localhost:4533, 127.0.0.1:4533 and DNS names.  A real serial
    // device such as COM5, \\.\COM12 or /dev/ttyUSB0 cannot match this form.
    static const QRegularExpression hostPort(
        QStringLiteral(R"(^(?:(?:\d{1,3}\.){3}\d{1,3}|[A-Za-z0-9][A-Za-z0-9.-]*):\d{1,5}$)"));
    return hostPort.match(value).hasMatch();
}
}  // namespace

CwController::CwController(QObject* parent)
    : QObject(parent)
    , m_macros(defaultMacros())
{
    m_audioDone.setSingleShot(true);
    m_audioDone.setTimerType(Qt::PreciseTimer);
    m_progressTimer.setSingleShot(true);
    m_progressTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_progressTimer, &QTimer::timeout, this, &CwController::advanceProgress);
    m_keyTimer.setSingleShot(true);
    m_keyerRetryTimer.setSingleShot(true);
    m_straightTimeout.setSingleShot(true);
    m_straightTimeout.setTimerType(Qt::PreciseTimer);
    m_straightTimeout.setInterval(30000);
    connect(&m_straightTimeout, &QTimer::timeout, this, [this] {
        endStraightKey();
        emit message(tr("Straight Key released after 30 seconds. Release and press again to resume."),
                     QStringLiteral("warning"));
    });
    connect(&m_keyerRetryTimer, &QTimer::timeout, this, [this] {
        qInfo().noquote() << "[CW] queued keyer reopen attempt"
                          << m_keyerRetryAttempts << "of" << kKeyerRetryLimit;
        applyBackend();
    });
    connect(&m_keyTimer, &QTimer::timeout, this, [this] {
        if (m_keyAllSent)
            finishRemoteKey(false);
        else
            pumpRemoteKey();
    });
    connect(&m_audioDone, &QTimer::timeout, this, [this] {
        // CAT CW is active while a message is queued.  The application path
        // normally lets the radio own break-in/PTT; legacy embeddings may
        // still own it explicitly through rigPtt.
        if (m_rigActive) {
            if (m_rigWaiting) {
                // No completion from the CAT worker: stop before releasing PTT.
                if (m_hooks.stopRigMorse) m_hooks.stopRigMorse();
                if (!m_rigPttOwned && m_hooks.rigPtt) m_hooks.rigPtt(false);
                finishRigKey(true);
                emit message(tr("The CAT CW keyer did not confirm the send command"), QStringLiteral("warning"));
            } else if (!m_rigQueuedText.isEmpty()) {
                sendNextRigChunk();
            } else {
                finishRigKey();
            }
            return;
        }
        // The bridge may still be draining its audio device after the Morse
        // timeline ends. Poll its real transmit gate instead of imposing a
        // long fixed delay or declaring the controller idle too early.
        if (m_hooks.canTransmit && !m_hooks.canTransmit()) {
            m_audioDone.start(25);
            return;
        }
        setSending(false, -1);
    });

    connect(&m_keyer, &CwKeyer::charStarted, this, [this](quint64 job, int index) {
        const auto start = m_serialPositions.constFind(job);
        if (start != m_serialPositions.cend())
            setProgressPosition(*start + index);
    });
    connect(&m_keyer, &CwKeyer::finished, this, [this] {
        if (!straightKeyDown()) setSending(false, -1);
    });
    connect(&m_keyer, &CwKeyer::failed, this, [this](const QString& why) {
        endStraightKey();
        setSending(false, -1);
        emit message(why, QStringLiteral("warning"));
        emit txChanged();
    });
    connect(&m_winKeyer, &WinKeyer::busyChanged, this, [this](bool busy) {
        if (busy && !m_progressClock.isValid() && !m_progressMarks.isEmpty())
            advanceProgress();
        if (!busy && !straightKeyDown())
            setSending(false, -1);
        emit txChanged();
    });
    connect(&m_winKeyer, &WinKeyer::failed, this, [this](const QString& why) {
        endStraightKey();
        setSending(false, -1);
        emit message(why, QStringLiteral("warning"));
        emit txChanged();
    });
    connect(&m_winKeyer, &WinKeyer::versionReceived, this, [this](int) { emit txChanged(); });
}

CwController::~CwController()
{
    setStraightKeyWindow(nullptr);
    endStraightKey();
    // Il piedino torna giu' e la coda si svuota: non si lascia mai una radio
    // con il tasto abbassato.
    m_keyer.stop();
    m_winKeyer.stop();
}

void CwController::start(QSettings* settings)
{
    releaseDecoderToneHold();
    m_settings = settings;
    if (m_settings) {
        m_settings->beginGroup(QLatin1String(kGroup));
        m_backend = m_settings->value(QStringLiteral("backend"), m_backend).toString();
        m_keyerPort = m_settings->value(QStringLiteral("keyerPort")).toString();
        m_keyerLine = m_settings->value(QStringLiteral("keyerLine"), m_keyerLine).toString();
        m_winKeyerPort = m_settings->value(QStringLiteral("winKeyerPort")).toString();
        m_wpm = std::clamp(m_settings->value(QStringLiteral("wpm"), m_wpm).toInt(), kMinWpm, kMaxWpm);
        m_decoderToneLock = m_settings->value(QStringLiteral("toneLock"), 0).toInt();
        m_decoderSpeedLock = m_settings->value(QStringLiteral("speedLock"), 0).toInt();
        m_decoderOn = m_settings->value(QStringLiteral("decoderOn"), true).toBool();
        const bool showProgress = m_settings->value(QStringLiteral("showProgress"), true).toBool();
        m_tuningLowerSideband = m_settings->value(QStringLiteral("tuningLowerSideband"), false).toBool();
        m_remoteKey = m_settings->value(QStringLiteral("remoteKey"), true).toBool();
        m_toneHz = std::clamp(m_settings->value(QStringLiteral("toneHz"), 700).toInt(), 400, 1000);
        m_macros = macrosFromJson(m_settings->value(QStringLiteral("macros")).toString());
        for (auto& macro : m_macros) {
            if (reservedActionShortcut(macro.shortcut) != Qt::Key_unknown)
                macro.shortcut.clear();
        }
        m_settings->endGroup();
        if (m_showProgress != showProgress) {
            m_showProgress = showProgress;
            emit showProgressChanged();
        }
    }
    if (m_backend != QLatin1String("serial") && m_backend != QLatin1String("winkeyer"))
        m_backend = QStringLiteral("audio");

    // Never retry a saved rigctld address as a local COM/tty device.  Clear
    // it from the persisted CW setup as well, so every launch is safe and the
    // user can choose a real device once without fighting the old value.
    bool removedNetworkEndpoint = false;
    if (rejectNetworkKeyerPort(m_keyerPort, tr("serial keyer"))) {
        m_keyerPort.clear();
        removedNetworkEndpoint = true;
    }
    if (rejectNetworkKeyerPort(m_winKeyerPort, tr("WinKeyer"))) {
        m_winKeyerPort.clear();
        removedNetworkEndpoint = true;
    }
    if (removedNetworkEndpoint)
        save();

    m_decoder.setTone(m_decoderToneLock);
    m_decoder.setSpeed(m_decoderSpeedLock);
    applyBackend();
    emit decoderChanged();
    emit macrosChanged();
    emit txChanged();
}

void CwController::save()
{
    if (!m_settings)
        return;
    m_settings->beginGroup(QLatin1String(kGroup));
    m_settings->setValue(QStringLiteral("backend"), m_backend);
    m_settings->setValue(QStringLiteral("keyerPort"), m_keyerPort);
    m_settings->setValue(QStringLiteral("keyerLine"), m_keyerLine);
    m_settings->setValue(QStringLiteral("winKeyerPort"), m_winKeyerPort);
    m_settings->setValue(QStringLiteral("wpm"), m_wpm);
    m_settings->setValue(QStringLiteral("toneLock"), m_decoderToneLock);
    m_settings->setValue(QStringLiteral("speedLock"), m_decoderSpeedLock);
    m_settings->setValue(QStringLiteral("decoderOn"), m_decoderOn);
    m_settings->setValue(QStringLiteral("showProgress"), m_showProgress);
    m_settings->setValue(QStringLiteral("tuningLowerSideband"), m_tuningLowerSideband);
    m_settings->setValue(QStringLiteral("remoteKey"), m_remoteKey);
    m_settings->setValue(QStringLiteral("toneHz"), m_toneHz);
    m_settings->setValue(QStringLiteral("macros"), macrosToJson(m_macros));
    m_settings->endGroup();
}

// ── decodificatore ─────────────────────────────────────────────────────────

void CwController::setDecoderOn(bool on)
{
    if (m_decoderOn == on)
        return;
    if (!on) {
        // L'ultima lettera sta ancora nel decodificatore: la finestra di
        // analisi e' lunga tre secondi, e spegnendo si chiuderebbe con una
        // lettera in meno.
        const QString last = m_decoder.flush();
        if (!last.isEmpty())
            m_decoderText += last;
        rebuildDecoderCalls();
        releaseDecoderToneHold();
        m_lastRxClock.invalidate();
        m_scope.clear();
        emit decoderScopeChanged();
    }
    m_decoderOn = on;
    save();
    emit decoderChanged();
}

void CwController::setDecoderToneLock(int hz)
{
    const int clean = (hz <= 0) ? 0 : std::clamp(hz, 100, 3000);
    if ((m_heldDecoderTone || m_autoDecoderTone) && !clean) {
        // Choosing Auto while a tone is held keeps the marker there, as the
        // Hold button does, until another signal is confirmed.
        releaseDecoderToneHold(m_heldDecoderTone > 0);
        return;
    }
    if (m_decoderToneLock == clean)
        return;
    const bool changeTone = clean != decoderToneLock();
    m_heldDecoderTone = 0;
    m_autoDecoderTone = 0;
    m_decoderToneLock = clean;
    if (changeTone) {
        m_waterfallToken.clear();
        m_decoder.setTone(clean);
        m_decoder.reset();
    }
    save();
    emit decoderChanged();
}

bool CwController::toggleDecoderToneHold()
{
    if (m_heldDecoderTone) {
        releaseDecoderToneHold(true);
        return true;
    }
    if (!m_decoderOn || m_decoderToneLock) {
        emit message(tr("Enable the CW decoder and set Decoder tone to Auto first."), QStringLiteral("warning"));
        return false;
    }
    const int hz = m_decoder.toneForHold();
    if (!hz || hz != m_autoDecoderTone || !m_lastRxClock.isValid()
        || m_lastRxClock.elapsed() > kRxTimeoutMs) {
        emit message(tr("Wait for a stable CW signal before pressing Hold tone."), QStringLiteral("warning"));
        return false;
    }
    // Keep the analysis window, pending audio and partially decoded callsign.
    // Rebuilding the decoder here can lose the character being received.
    m_autoDecoderTone = 0;
    m_heldDecoderTone = hz;
    m_decoder.setTone(hz);
    emit decoderChanged();
    return true;
}

void CwController::releaseDecoderToneHold(bool keepMarker)
{
    if (!m_heldDecoderTone) {
        clearAutoDecoderTone();
        return;
    }
    // Only the second button press keeps the former tone as a reference.
    // Publish the new position and the return to Auto in a single update.
    m_autoDecoderTone = keepMarker ? m_heldDecoderTone : 0;
    m_autoToneDialHz = keepMarker && m_hooks.frequency ? m_hooks.frequency() : 0;
    m_heldDecoderTone = 0;
    m_decoder.setTone(0);
    m_lastRxClock.invalidate(); // Wait for a new Auto reading before centring.
    emit decoderChanged();
}

void CwController::clearAutoDecoderTone()
{
    if (!m_autoDecoderTone)
        return;
    m_autoDecoderTone = 0;
    m_decoder.invalidateToneReading();
    emit decoderChanged();
}

void CwController::setDecoderSpeedLock(int wpm)
{
    const int clean = (wpm <= 0) ? 0 : std::clamp(wpm, kMinWpm, kMaxWpm);
    if (m_decoderSpeedLock == clean)
        return;
    m_decoderSpeedLock = clean;
    m_decoder.setSpeed(clean);
    m_decoder.reset();
    save();
    emit decoderChanged();
}

void CwController::setTuningLowerSideband(bool lower)
{
    if (m_tuningLowerSideband == lower) return;
    m_tuningLowerSideband = lower;
    save();
    emit txChanged();
}

void CwController::dialFrequencyChanged(double hz)
{
    // Keep the visual reference during fine tuning. Compare with the last
    // measured dial, so repeated small steps cannot carry it across the band.
    if (!(m_autoToneDialHz > 0 && hz > 0 && std::abs(hz - m_autoToneDialHz) <= kAutoPitchSpanHz))
        clearAutoDecoderTone();
    resetTuningAnalysis();
}

void CwController::invalidateTuningSignal()
{
    clearAutoDecoderTone();
    resetTuningAnalysis();
}

void CwController::resetTuningAnalysis()
{
    // Even when the line stays put, Hold and Center require post-QSY audio.
    m_lastRxClock.invalidate();
    m_retuneClock.restart();
    m_waterfallToken.clear();
    emit decodedStationsCleared();
    m_decoder.reset();
    m_scope.clear();
    emit decoderScopeChanged();
}

bool CwController::tuneTo(double hz)
{
    if (m_sending || !std::isfinite(hz) || hz < 1000 || hz > 1e12
        || !m_hooks.tuneFrequency || !m_hooks.tuneFrequency(std::round(hz))) {
        emit message(tr("Cannot tune: check CAT connection and stop transmitting."), QStringLiteral("warning"));
        return false;
    }
    dialFrequencyChanged(std::round(hz));
    return true;
}

bool CwController::tuneBy(int hz)
{
    return m_hooks.frequency && hz >= -10000 && hz <= 10000
        && tuneTo(m_hooks.frequency() + hz);
}

bool CwController::centerSignal()
{
    // Use the measured pitch, never a fixed decoder filter or the previous station.
    const auto& scope = m_decoder.scope();
    if (!m_decoderOn || decoderToneLock() != 0 || !m_lastRxClock.isValid()
        || m_lastRxClock.elapsed() > kRxTimeoutMs || !scope.reading
        || !std::isfinite(scope.pitch) || scope.pitch < CwDecoder::kMinToneHz || scope.pitch > CwDecoder::kMaxToneHz
        || (m_retuneClock.isValid() && m_retuneClock.elapsed() < 1500)) {
        emit message(tr("Wait for a CW signal with Decoder tone set to Auto."), QStringLiteral("warning"));
        return false;
    }
    const int error = qRound(scope.pitch) - m_toneHz;
    if (std::abs(error) <= 5) {
        emit message(tr("CW is already centered."), QStringLiteral("info"));
        return true;
    }
    // CW polarity is radio-dependent: the operator selects CW-U / CW-L.
    if (!tuneBy(m_tuningLowerSideband ? -error : error)) return false;
    emit message(tr("CW centered at %1 Hz.").arg(m_toneHz), QStringLiteral("info"));
    return true;
}

void CwController::clearDecoder()
{
    m_waterfallToken.clear();
    emit decodedStationsCleared();
    m_decoderText.clear();
    m_decoderCalls.clear();
    m_decoder.reset();
    emit decoderChanged();
}

void CwController::clearTxTranscript()
{
    if (m_txText.isEmpty())
        return;
    setProgressPosition(-1);
    m_txBase += m_txText.size();
    m_txText.clear();
    emit txTranscriptChanged();
}

void CwController::feedRxAudio(const QVector<short>& samples, int sampleRate)
{
    if (!m_decoderOn || samples.isEmpty())
        return;
    m_decoderLogSamples += static_cast<quint64>(samples.size());
    if (m_decoder.sampleRate() != sampleRate) {
        m_decoder.setSampleRate(sampleRate);
        m_decoder.reset();
    }
    // Discard queued pre-QSY audio while the CAT/remote stream settles.
    if (m_retuneClock.isValid() && m_retuneClock.elapsed() < 1000) return;
    if (m_lastRxClock.isValid() && m_lastRxClock.elapsed() > kRxTimeoutMs)
        m_decoder.invalidateToneReading(); // A partial packet cannot revive a stopped stream.
    m_lastRxClock.restart();
    const QString text = m_decoder.feed(reinterpret_cast<const qint16*>(samples.constData()),
                                        static_cast<int>(samples.size()));
    m_lastRxClock.restart(); // The time spent decoding on a slow computer is not silence.
    if (const int hz = m_decoder.newMarkerTone(); hz > 0) {
        m_autoDecoderTone = hz;
        m_autoToneDialHz = m_hooks.frequency ? m_hooks.frequency() : 0;
    }
    if (!m_decoderLogClock.isValid() || m_decoderLogClock.elapsed() >= 2000) {
        m_decoderLogClock.restart();
        const auto& scope = m_decoder.scope();
        qInfo().noquote() << QStringLiteral("[CW-DECODER] samples=%1 tone_hz=%2 wpm=%3 cost=%4 reading=%5 text_chars=%6")
                             .arg(m_decoderLogSamples)
                             .arg(scope.pitch, 0, 'f', 1)
                             .arg(scope.speed, 0, 'f', 1)
                             .arg(scope.cost, 0, 'f', 4)
                             .arg(scope.reading ? 1 : 0)
                             .arg(text.size());
        m_decoderLogSamples = 0;
    }
    if (!text.isEmpty()) {
        for (const QChar ch : text.toUpper()) {
            if (ch.isLetterOrNumber() || ch == QLatin1Char('/')) {
                const int hz = qRound(m_decoder.scope().pitch);
                if (m_waterfallToken.isEmpty()) m_waterfallTokenHz = hz;
                if (std::abs(hz - m_waterfallTokenHz) > 25) {
                    m_waterfallToken.clear();
                    m_waterfallTokenHz = hz;
                }
                if (m_waterfallToken.size() < 24) m_waterfallToken += ch;
            } else {
                if (looksLikeCwCallsign(m_waterfallToken)
                    && m_waterfallTokenHz >= 100 && m_waterfallTokenHz <= 3000)
                    emit decodedStation(m_waterfallToken, m_waterfallTokenHz);
                m_waterfallToken.clear();
            }
        }
        m_decoderText += text;
        // Non si tiene una giornata di CW in memoria: gli ultimi 4000
        // caratteri bastano e avanzano.
        if (m_decoderText.size() > 4000)
            m_decoderText = m_decoderText.right(3000);
        rebuildDecoderCalls();
    }
    emit decoderChanged();
    publishScope();
}

void CwController::rebuildDecoderCalls()
{
    m_decoderCalls = callsFromCwText(m_decoderText);
}

void CwController::publishScope(bool force)
{
    // Il disegno non ha bisogno di tutti i fotogrammi: a 15 al secondo scorre
    // gia' liscio, e l'interfaccia non si carica per niente.
    if (!force && m_scopeClock.isValid() && m_scopeClock.elapsed() < 66)
        return;
    m_scopeClock.restart();

    const CwDecoder::Scope& scope = m_decoder.scope();
    // Una colonna per punto del grafico basta e avanza: si tiene il massimo di
    // ogni gruppo, cosi' anche il punto piu' corto resta visibile.
    constexpr int kPoints = 300;
    QVariantList signal;
    const qsizetype n = scope.signal.size();
    if (n > 0) {
        const int points = static_cast<int>(std::min<qsizetype>(n, kPoints));
        signal.reserve(points);
        for (int i = 0; i < points; ++i) {
            const qsizetype from = n * i / points;
            const qsizetype to = std::max(from + 1, n * (i + 1) / points);
            float peak = 0;
            for (qsizetype j = from; j < to; ++j)
                peak = std::max(peak, scope.signal.at(j));
            signal.append(peak);
        }
    }
    m_scope = QVariantMap{
        {QStringLiteral("signal"), signal},
        {QStringLiteral("level"), scope.level},
        {QStringLiteral("pitch"), scope.pitch},
        {QStringLiteral("wpm"), scope.speed},
        {QStringLiteral("cost"), scope.cost},
        {QStringLiteral("reading"), scope.reading},
    };
    emit decoderScopeChanged();
}

// ── trasmissione ───────────────────────────────────────────────────────────

void CwController::setTxBackend(const QString& backend)
{
    QString b = backend.toLower();
    if (b != QLatin1String("serial") && b != QLatin1String("winkeyer"))
        b = QStringLiteral("audio");
    if (m_backend == b)
        return;
    stop();
    m_backend = b;
    if (m_backend == QLatin1String("audio"))
        clearTxSetupError();
    applyBackend();
    save();
    emit txChanged();
}

void CwController::setKeyerPort(const QString& port)
{
    const QString clean = port.trimmed();
    if (rejectNetworkKeyerPort(clean, tr("serial keyer")))
        return;
    if (m_keyerPort == clean)
        return;
    m_keyerPort = clean;
    clearTxSetupError();
    applyBackend();
    save();
    emit txChanged();
}

void CwController::setKeyerLine(const QString& line)
{
    const QString l = line.toUpper() == QLatin1String("RTS") ? QStringLiteral("RTS") : QStringLiteral("DTR");
    if (m_keyerLine == l)
        return;
    m_keyerLine = l;
    applyBackend();
    save();
    emit txChanged();
}

void CwController::setWinKeyerPort(const QString& port)
{
    const QString clean = port.trimmed();
    if (rejectNetworkKeyerPort(clean, tr("WinKeyer")))
        return;
    if (m_winKeyerPort == clean)
        return;
    m_winKeyerPort = clean;
    clearTxSetupError();
    applyBackend();
    save();
    emit txChanged();
}

QString CwController::effectiveBackend() const
{
    if (!remoteRadio()) {
        if (m_backend == QLatin1String("audio")
            && m_hooks.rigKeyerAvailable && m_hooks.rigKeyerAvailable())
            return QStringLiteral("rigkey");
        return m_backend;
    }
    if (m_remoteKey && m_hooks.remoteKeySupported && m_hooks.remoteKeySupported())
        return QStringLiteral("remotekey");
    return QStringLiteral("audio");
}

void CwController::setRemoteKey(bool on)
{
    if (m_remoteKey == on)
        return;
    endStraightKey();
    m_remoteKey = on;
    save();
    emit txChanged();
}

void CwController::setToneHz(int hz)
{
    const int clean = std::clamp(hz, 400, 1000);
    if (m_toneHz == clean)
        return;
    m_toneHz = clean;
    save();
    emit txChanged();
}

void CwController::setWpm(int wpm)
{
    const int clean = std::clamp(wpm, kMinWpm, kMaxWpm);
    if (m_wpm == clean)
        return;
    m_wpm = clean;
    if (m_winKeyer.isOpen())
        m_winKeyer.setSpeed(clean);
    save();
    emit txChanged();
}

// Apre solo il manipolatore locale che verra' davvero usato: due strade aperte
// insieme vorrebbero dire due mani sullo stesso tasto.  In particolare non si
// deve lasciare una COM aperta quando il CAT nativo, una radio remota o l'audio
// hanno gia' scelto un'altra strada.
void CwController::applyBackend()
{
    endStraightKey();
    m_keyerRetryTimer.stop();
    m_keyer.close();
    m_winKeyer.close();

    const QString active = effectiveBackend();
    if (active != QLatin1String("serial") && active != QLatin1String("winkeyer")) {
        m_keyerRetryAttempts = 0;
        // The selected local keyer is not the active transmit path (for
        // example a supported CAT keyer took over).  Do not keep a stale
        // port-conflict warning in front of a now-working transmit path.
        clearTxSetupError();
        return;
    }
    if (active == QLatin1String("serial") && !m_keyerPort.isEmpty()) {
        if (rejectNetworkKeyerPort(m_keyerPort, tr("serial keyer")))
            return;
        if (rejectReservedKeyerPort(m_keyerPort, tr("serial keyer"))) {
            scheduleKeyerReopen(tr("waiting for the owning CAT/DecoPort component"));
            return;
        }
        if (!m_keyer.open(m_keyerPort, m_keyerLine)) {
            emit message(tr("The keyer port %1 did not open").arg(m_keyerPort), QStringLiteral("warning"));
            scheduleKeyerReopen(tr("serial keyer open failed"));
        } else {
            m_keyerRetryAttempts = 0;
            clearTxSetupError();
        }
    } else if (active == QLatin1String("winkeyer") && !m_winKeyerPort.isEmpty()) {
        if (rejectNetworkKeyerPort(m_winKeyerPort, tr("WinKeyer")))
            return;
        if (rejectReservedKeyerPort(m_winKeyerPort, tr("WinKeyer"))) {
            scheduleKeyerReopen(tr("waiting for the owning CAT/DecoPort component"));
            return;
        }
        if (!m_winKeyer.open(m_winKeyerPort)) {
            emit message(tr("The WinKeyer on %1 did not open").arg(m_winKeyerPort), QStringLiteral("warning"));
            scheduleKeyerReopen(tr("WinKeyer open failed"));
        } else {
            m_keyerRetryAttempts = 0;
            m_winKeyer.setSpeed(m_wpm);
            clearTxSetupError();
        }
    }
}

void CwController::scheduleKeyerReopen(const QString& reason)
{
    if (m_keyerRetryAttempts >= kKeyerRetryLimit || m_keyerRetryTimer.isActive())
        return;
    ++m_keyerRetryAttempts;
    qInfo().noquote() << "[CW] keyer reopen queued"
                      << "attempt=" << m_keyerRetryAttempts << "/" << kKeyerRetryLimit
                      << "reason=" << reason;
    m_keyerRetryTimer.start(kKeyerRetryIntervalMs);
}

bool CwController::rejectNetworkKeyerPort(const QString& port, const QString& keyerName)
{
    const QString endpoint = port.trimmed();
    if (!looksLikeTcpEndpoint(endpoint))
        return false;

    m_txSetupError = tr("%1 is a TCP CAT/rigctld address, not a local %2 port. "
                        "Configure it under CAT and select a real COM or tty device here.")
                         .arg(endpoint, keyerName);
    qWarning().noquote() << "[CW] rejected TCP endpoint for" << keyerName << ':' << endpoint;
    emit message(m_txSetupError, QStringLiteral("warning"));
    emit txChanged();
    return true;
}

bool CwController::rejectReservedKeyerPort(const QString& port, const QString& keyerName)
{
    if (!m_hooks.serialPortReservation)
        return false;

    const QString owner = m_hooks.serialPortReservation(port).trimmed();
    if (owner.isEmpty())
        return false;

    const QString error = tr("%1 cannot be used for the %2 because it is already reserved by %3. "
                             "A serial CW keyer needs a different local COM or tty port. "
                             "Select Audio tone, the radio CAT keyer, or a separate keyer port.")
                              .arg(port.trimmed(), keyerName, owner);
    if (m_txSetupError != error) {
        m_txSetupError = error;
        qWarning().noquote() << "[CW] rejected reserved serial port for" << keyerName << ':' << port
                             << "owner=" << owner;
        emit message(m_txSetupError, QStringLiteral("warning"));
        emit txChanged();
    }
    return true;
}

void CwController::clearTxSetupError()
{
    if (m_txSetupError.isEmpty())
        return;
    m_txSetupError.clear();
}

bool CwController::canSend() const
{
    if (straightKeyDown())
        return false;
    const QString backend = effectiveBackend();
    if (backend == QLatin1String("serial"))
        return m_keyer.isOpen();
    if (backend == QLatin1String("winkeyer"))
        return m_winKeyer.isOpen();
    if (backend == QLatin1String("remotekey"))
        return true;     // effectiveBackend() l'ha scelto perche' la strada c'e'
    if (backend == QLatin1String("rigkey"))
        return m_rigActive || !m_hooks.canTransmit || m_hooks.canTransmit();
    return m_hooks.sendAudio && (!m_hooks.canTransmit || m_hooks.canTransmit());
}

void CwController::refreshTransmitState()
{
    const QString active = effectiveBackend();
    if (straightKeyDown() && (active != m_straightBackend || !straightKeyAvailable()))
        endStraightKey();
    const bool wantsSerial = active == QLatin1String("serial");
    const bool wantsWinKeyer = active == QLatin1String("winkeyer");
    if ((wantsSerial != m_keyer.isOpen()) || (wantsWinKeyer != m_winKeyer.isOpen()))
        applyBackend();
    emit txChanged();
}

void CwController::refreshKeyerSetup()
{
    if (m_backend == QLatin1String("serial") || m_backend == QLatin1String("winkeyer"))
        applyBackend();
    emit txChanged();
}

QStringList CwController::availablePorts() const
{
    return CwKeyer::ports();
}

void CwController::testKeyer()
{
    sendText(QStringLiteral("V"), {});
}

QString CwController::errorShortcut() const
{
    return QKeySequence(kCwControl | Qt::Key_H).toString(QKeySequence::PortableText);
}

QString CwController::weatherShortcut() const
{
    return QKeySequence(kCwControl | Qt::Key_W).toString(QKeySequence::PortableText);
}

QString CwController::straightKeyShortcut() const
{
    return QKeySequence(kCwControl | Qt::Key_Space).toString(QKeySequence::PortableText);
}

bool CwController::isStraightKeyShortcut(int key, int modifiers) const
{
    return key == Qt::Key_Space && modifiers == int(kCwControl);
}

void CwController::setStraightKeyWindow(QObject* window)
{
    if (m_straightWindow == window)
        return;
    if (m_straightWindow)
        m_straightWindow->removeEventFilter(this);
    disconnect(m_straightWindowDestroyed);
    m_spaceCaptured = false;
    endStraightKey();
    m_straightWindow = window;
    if (window) {
        window->installEventFilter(this);
        m_straightWindowDestroyed = connect(window, &QObject::destroyed, this, [this] {
            m_spaceCaptured = false;
            endStraightKey();
        });
    }
}

// Watch only the CW window. QShortcut has no key-up notification, and the
// focused editor can change between the press and release of the chord.
bool CwController::eventFilter(QObject* watched, QEvent* event)
{
    if (watched != m_straightWindow)
        return false;
    const auto type = event->type();
    if (type == QEvent::WindowDeactivate || type == QEvent::FocusOut
        || type == QEvent::Hide || type == QEvent::Close) {
        m_spaceCaptured = false;
        endStraightKey();
        return false;
    }
    if (type != QEvent::KeyPress && type != QEvent::KeyRelease && type != QEvent::ShortcutOverride)
        return false;
    auto* key = static_cast<QKeyEvent*>(event);
    const bool space = key->key() == Qt::Key_Space;
    const bool chord = isStraightKeyShortcut(key->key(), int(key->modifiers()));
    const bool escape = key->key() == Qt::Key_Escape && straightKeyDown();
    if (type == QEvent::KeyRelease) {
        if (!m_spaceCaptured || key->isAutoRepeat())
            return m_spaceCaptured && space;
        if (space || key->key() == Qt::Key_Control || key->key() == Qt::Key_Meta) {
            // If Control came up first, swallow Space repeats until its real
            // release, including repeats arriving after a watchdog stop.
            if (space) m_spaceCaptured = false;
            emit straightKeyReleased();
            return space;
        }
        return false;
    }
    if (!chord && !(space && m_spaceCaptured) && !escape)
        return false;
    key->accept();
    if (type == QEvent::KeyPress && !key->isAutoRepeat()) {
        if (escape) {
            stop();
        } else if (!m_spaceCaptured) {
            m_spaceCaptured = true;
            emit straightKeyPressed();
        }
    }
    return true;
}

bool CwController::straightKeyAvailable() const
{
    if (remoteRadio() || (m_hooks.straightKeySupported && !m_hooks.straightKeySupported()))
        return false;
    const QString backend = effectiveBackend();
    if (backend == QLatin1String("serial"))
        return m_keyer.isOpen();
    if (backend == QLatin1String("winkeyer"))
        return m_winKeyer.isOpen() && m_winKeyer.version() > 0;
    return m_hooks.straightKeySupported && m_hooks.straightKey;
}

bool CwController::setStraightContact(const QString& backend, bool down)
{
    if (backend == QLatin1String("serial"))
        return m_keyer.setStraightKey(down);
    if (backend == QLatin1String("winkeyer"))
        return m_winKeyer.setStraightKey(down);
    return m_hooks.straightKey && m_hooks.straightKey(down);
}

bool CwController::beginStraightKey()
{
    if (m_sending || straightKeyDown())
        return false;
    if (!straightKeyAvailable()) {
        emit message(tr("Straight Key requires an available serial keyer (DTR/RTS) or WinKeyer."),
                     QStringLiteral("warning"));
        return false;
    }
    // Capture the owner before key-down. A disconnect or backend change
    // must release this exact device even if it is no longer selectable.
    m_straightBackend = effectiveBackend();
    if (!setStraightContact(m_straightBackend, true) || !straightKeyDown()) {
        endStraightKey();
        emit message(tr("Straight Key could not start."), QStringLiteral("warning"));
        return false;
    }
    m_straightTimeout.start();
    if (m_hooks.straightKeyMonitor)
        m_hooks.straightKeyMonitor(true, m_toneHz);
    setSending(true, -1);
    emit straightKeyChanged();
    emit txChanged();
    return straightKeyDown();
}

void CwController::endStraightKey()
{
    if (!straightKeyDown())
        return;
    m_straightTimeout.stop();
    const QString backend = std::exchange(m_straightBackend, QString());
    const bool released = setStraightContact(backend, false);
    if (m_hooks.straightKeyMonitor)
        m_hooks.straightKeyMonitor(false, m_toneHz);
    setSending(false, -1);
    emit straightKeyChanged();
    emit txChanged();
    if (!released)
        emit message(tr("Straight Key release failed. Check the keyer and transmitter."),
                     QStringLiteral("error"));
}

bool CwController::isCwActionKey(int key, int modifiers) const
{
    return cwActionKey(key) && modifiers == int(kCwControl);
}

bool CwController::errorProsignSupported() const
{
    return effectiveBackend() != QLatin1String("rigkey")
        || (m_hooks.usesIcomMorseJoins && m_hooks.usesIcomMorseJoins());
}

bool CwController::sendErrorProsign()
{
    if (!errorProsignSupported()) {
        emit message(tr("This CAT keyer cannot send the eight-dot error signal."), QStringLiteral("warning"));
        return false;
    }
    if (m_sending || !canSend())
        return false;
    setSending(true, -1);
    sendExpanded(QString(errorProsign), false);
    return m_sending;
}

bool CwController::sendWeather(const QVariantMap& context)
{
    // This is a one-shot action. Never append a second report to a busy keyer.
    if (m_sending || !canSend())
        return false;
    const Context fields = contextFrom(context);
    if (fields.wx.trimmed().isEmpty() || fields.temp.trimmed().isEmpty()) {
        emit message(tr("Enter both WX and Temp before sending."), QStringLiteral("warning"));
        return false;
    }
    // Validate the manual values before expansion so that braces cannot be
    // mistaken for additional macro placeholders or silently dropped.
    const QString input = (fields.wx + fields.temp).toUpper();
    for (QChar ch : input) {
        if (!ch.isSpace() && (ch == errorProsign || CwKeyer::morseOf(ch).isEmpty())) {
            emit message(tr("Unsupported CW character in WX or Temp. Use DEG C or DEG F for degrees."),
                         QStringLiteral("warning"));
            return false;
        }
    }
    const QString ready = expand(QStringLiteral("WX {WX} {WX} TEMP {TEMP} {TEMP}"), fields);
    // The audio waveform includes one trailing dit and a short shaping tail.
    const int tailMs = (1200 + m_wpm - 1) / m_wpm + 10;
    if (effectiveBackend() == QLatin1String("audio")
        && CwKeyer::millisFor(ready, m_wpm) + tailMs > maxCwAudioMs) {
        emit message(tr("Weather report exceeds the CW audio limit. Shorten it or increase WPM."),
                     QStringLiteral("warning"));
        return false;
    }
    setSending(true, -1);
    sendExpanded(ready);
    return m_sending;
}

Context CwController::contextFrom(const QVariantMap& map) const
{
    Context c;
    c.myCall = m_hooks.myCall ? m_hooks.myCall() : QString();
    c.call = map.contains(QStringLiteral("call")) ? map.value(QStringLiteral("call")).toString()
                                                  : (m_hooks.hisCall ? m_hooks.hisCall() : QString());
    c.rst = map.value(QStringLiteral("rst"), QStringLiteral("599")).toString();
    c.nr = map.value(QStringLiteral("nr")).toString();
    c.exch = map.value(QStringLiteral("exch")).toString();
    c.name = map.value(QStringLiteral("name")).toString();
    c.wx = map.value(QStringLiteral("wx")).toString();
    c.temp = map.value(QStringLiteral("temp")).toString();
    return c;
}

QString CwController::expandText(const QString& text, const QVariantMap& context) const
{
    return expand(text, contextFrom(context));
}

void CwController::sendMacro(int index, const QVariantMap& context)
{
    if (index < 0 || index >= m_macros.size())
        return;
    const Macro& macro = m_macros.at(index);
    const QString ready = expand(macro.text, contextFrom(context)).remove(errorProsign);
    qInfo().noquote() << "[CW-MACRO] index=" << index
                      << "label=" << macro.label
                      << "template_chars=" << macro.text.size()
                      << "expanded_chars=" << ready.size();
    if (ready.isEmpty()) {
        emit message(tr("CW macro is empty"), QStringLiteral("warning"));
        return;
    }
    if (!canSend()) {
        emit message(tr("CW transmit is not ready"), QStringLiteral("warning"));
        return;
    }
    setSending(true, index);
    sendExpanded(ready);
}

void CwController::sendText(const QString& text, const QVariantMap& context)
{
    const QString ready = expand(text, contextFrom(context)).remove(errorProsign);
    if (ready.isEmpty())
        return;
    if (!canSend()) {
        emit message(tr("CW transmit is not ready"), QStringLiteral("warning"));
        return;
    }
    setSending(true, -1);
    sendExpanded(ready);
}

bool CwController::sendTypedText(const QString& text)
{
    QString ready = text.toUpper();
    ready.remove(errorProsign);
    ready.replace(QRegularExpression(QStringLiteral("\\s")), QStringLiteral(" "));
    if (ready.trimmed().isEmpty() || !canSend() || m_sending)
        return false;
    setSending(true, -1);
    sendExpanded(ready, false);
    return m_sending;
}

void CwController::sendExpanded(const QString& ready, bool trackProgress)
{
    const QString backend = effectiveBackend();
    // Keep the expanded text, rather than the macro template, so the
    // operator can see exactly what was submitted to the active CW path.
    // This is intentionally an in-memory transcript: it is not persisted in
    // the settings file and is bounded just like the RX decoder text.
    const qint64 start = appendTxTranscript(ready);
    if (m_rigActive || backend == QLatin1String("rigkey")) {
        // A CAT chunk may span two macros with separate timestamps in the transcript.
        if (m_rigActive) {
            m_rigQueuedText += QLatin1Char(' ');
            m_rigQueuedPositions.append(-1);
        }
        m_rigQueuedText += ready;
        for (qsizetype i = 0; i < ready.size(); ++i)
            m_rigQueuedPositions.append(trackProgress ? start + i : -1);
        if (m_rigActive)
            return;
        m_rigStopArmed = true;
        // Keep the DecoDXLog behaviour for the application CAT path: the
        // radio's own CW keyer controls break-in and releases PTT between
        // characters/words.  The hook defaults to true for older embedding
        // code and tests that still own PTT explicitly.
        m_rigPttOwned = !m_hooks.rigCwRequiresExplicitPtt
            || m_hooks.rigCwRequiresExplicitPtt();
        m_rigActive = true;
        if (m_rigPttOwned && m_hooks.rigPtt) m_hooks.rigPtt(true);
        sendNextRigChunk();
        return;
    }
    if (backend == QLatin1String("serial")) {
        const quint64 job = m_keyer.send(ready, m_wpm);
        if (job && trackProgress)
            m_serialPositions.insert(job, start);
        return;
    }

    // Audio and remote keying submit a whole message. The WinKeyer buffers
    // successive sends, adding a word separator after each one.
    const bool winKeyer = backend == QLatin1String("winkeyer");
    if (!winKeyer)
        resetProgress();
    QVector<CharacterStart> starts;
    const int ms = CwKeyer::millisFor(ready, m_wpm, trackProgress ? &starts : nullptr);
    // The audio generator stops at the waveform limit, even for long pasted text.
    const int endMs = backend == QLatin1String("audio") ? qMin(ms, maxCwAudioMs) : ms;
    QList<TxMark> marks;
    for (const auto& ch : starts) {
        if (ch.atMs >= endMs)
            break;
        marks.append({ch.atMs, start + ch.index});
    }
    if (!marks.isEmpty())
        marks.append({endMs, -1});
    if (winKeyer) {
        if (!marks.isEmpty() && !ready.endsWith(QLatin1Char(' ')))
            marks.append({ms + (8400 + m_wpm / 2) / m_wpm, -1});
        queueProgress(marks);
        m_winKeyer.send(ready, m_wpm);
        if (m_winKeyer.busy())
            advanceProgress();
        return;
    }
    if (backend == QLatin1String("remotekey")) {
        queueProgress(marks);
        startRemoteKey(ready);
        return;
    }
    if (!m_hooks.sendAudio || !m_hooks.sendAudio(ready, m_wpm)) {
        setSending(false, -1);
        emit message(tr("The CW audio did not start"), QStringLiteral("warning"));
        return;
    }
    // Begin checking as soon as the Morse timeline has played. The audio
    // backend's PTT/audio tail is variable, so the timer callback waits on the
    // real canTransmit hook in short intervals instead of adding a fixed 800 ms
    // pause after every short typed chunk.
    m_audioDone.start(ms + 100);
    queueProgress(marks);
    advanceProgress();
}

// ── CW a tasto verso la radio remota ───────────────────────────────────────
//
// Si alza il PTT, si aspetta che arrivi, e poi la traccia del messaggio parte
// a pezzi. Il gateway mette in coda gli eventi e li suona al ritmo che portano:
// per questo ogni pezzo deve arrivare prima che finisca il precedente, e per
// questo si tiene davanti mezzo secondo di traccia gia' consegnata. Il prezzo
// e' che un Stop non ferma subito: smette di mandare e abbassa il tasto, ma
// quel mezzo secondo gia' in coda il gateway lo suona.

void CwController::sendNextRigChunk()
{
    const int limit = m_hooks.rigMorseTextLimit ? m_hooks.rigMorseTextLimit() : 0;
    const int count = m_hooks.usesIcomMorseJoins && m_hooks.usesIcomMorseJoins()
        ? icomMorseChunkLength(m_rigQueuedText)
        : limit > 0 ? qMin(limit, int(m_rigQueuedText.size())) : int(m_rigQueuedText.size());
    const QString chunk = m_rigQueuedText.left(count);
    m_rigQueuedText.remove(0, count);
    QVector<CharacterStart> starts;
    const int duration = CwKeyer::millisFor(chunk, m_wpm, &starts);
    QList<TxMark> marks;
    for (const auto& ch : starts) {
        const auto position = m_rigQueuedPositions.at(ch.index);
        if (position >= 0)
            marks.append({ch.atMs, position});
    }
    m_rigQueuedPositions.remove(0, count);
    if (!marks.isEmpty())
        marks.append({duration, -1});
    const int letterGap = (3600 + m_wpm / 2) / m_wpm;
    const int tail = qMax(100, letterGap);
    const bool icom = limit == icomTextLimit;
    // millisFor counts a word gap on either side of a split space, but
    // two separately timed chunks omit the gap between adjacent letters.
    const int boundaryGap = !m_rigQueuedText.isEmpty() && !chunk.endsWith(QLatin1Char(' '))
        && !m_rigQueuedText.startsWith(QLatin1Char(' ')) ? letterGap : 0;
    const bool joinedAtEnd = icom && !chunk.isEmpty()
        && !icomJoinedMorse(chunk.back()).isEmpty();
    const quint64 generation = ++m_rigGeneration;
    m_rigWaiting = true;
    m_audioDone.start(kRigDispatchWatchdogMs);
    QPointer<CwController> self(this);
    auto completed = [self, generation, duration, tail, icom, boundaryGap, joinedAtEnd, marks](const QString& error) {
        if (!self || !self->m_rigActive || generation != self->m_rigGeneration) return;
        self->m_rigWaiting = false;
        if (!error.isEmpty()) {
            self->finishRigKey(true);
            emit self->message(error, QStringLiteral("warning"));
            return;
        }
        const int remaining = icom ? qMax(0, int(self->m_icomDrain.remainingTime())) : 0;
        if (icom) {
            // CI-V accepts 30 characters at a time. Refill before the last
            // mark drains (#111), but never dump the whole macro into the
            // finite FIFO (#109). Carry the unplayed part across ACKs so
            // the lead does not accumulate and the final mark is protected.
            const int drain = remaining + duration + boundaryGap;
            self->m_icomDrain = QDeadlineTimer(drain, Qt::PreciseTimer);
            const int lead = qMin(kIcomRefillLeadMs, duration / 2);
            self->m_audioDone.start(self->m_rigQueuedText.isEmpty() ? drain + tail
                                    : joinedAtEnd ? drain : qMax(0, drain - lead));
        } else {
            self->m_audioDone.start(duration + tail);
        }
        self->queueProgress(marks, remaining);
        self->advanceProgress();
    };
    if (m_hooks.sendRigMorseAsync) {
        if (!m_hooks.sendRigMorseAsync(chunk, m_wpm, completed))
            completed(tr("The radio CAT keyer did not accept the CW text"));
    } else {
        const bool accepted = m_hooks.sendRigMorse && m_hooks.sendRigMorse(chunk, m_wpm);
        completed(accepted ? QString {} : tr("The radio CAT keyer did not accept the CW text"));
    }
}

void CwController::finishRigKey(bool disarm)
{
    ++m_rigGeneration; // invalidate acknowledgements from an earlier send
    m_rigActive = false;
    m_rigWaiting = false;
    m_icomDrain = QDeadlineTimer{};
    m_rigQueuedText.clear();
    m_rigQueuedPositions.clear();
    m_audioDone.stop();
    if (m_rigPttOwned && m_hooks.rigPtt) m_hooks.rigPtt(false);
    m_rigPttOwned = false;
    if (disarm) {
        // A failed command or a lost CAT acknowledgement is not normal
        // completion. Discard pending corrections before notifying the UI.
        m_rigStopArmed = false;
        emit stopRequested();
    }
    setSending(false, -1);
}

void CwController::startRemoteKey(const QString& text)
{
    m_keyQueue = timelineFor(text, m_wpm);
    if (m_keyQueue.isEmpty()) {
        setSending(false, -1);
        return;
    }
    m_keyActive = true;
    m_keyAllSent = false;
    m_keyPlayheadStarted = false;
    m_keySentMs = 0;
    if (m_hooks.remotePtt)
        m_hooks.remotePtt(true);
    // Il PTT viaggia come comando: gli si da' il tempo di arrivare.
    const int lead = m_hooks.remoteLeadMs ? m_hooks.remoteLeadMs() : 250;
    m_keyTimer.start(qMax(0, lead));
}

void CwController::pumpRemoteKey()
{
    if (!m_keyActive)
        return;
    if (!m_keyPlayheadStarted) {
        m_keyPlayheadStarted = true;
        m_keyClock.restart();
    }
    const int lead = m_hooks.remoteLeadMs ? m_hooks.remoteLeadMs() : 250;
    const int lookahead = qMax(500, lead * 2);
    const int elapsed = static_cast<int>(m_keyClock.elapsed());
    while (!m_keyQueue.isEmpty() && m_keySentMs - elapsed < lookahead) {
        const QVector<KeyEvent> piece = takeWindow(m_keyQueue, lookahead);
        if (piece.isEmpty() || !m_hooks.sendKey || !m_hooks.sendKey(piece, m_toneHz)) {
            emit stopRequested();
            emit message(tr("The CW key did not reach the remote radio"), QStringLiteral("warning"));
            finishRemoteKey(true);
            return;
        }
        m_keySentMs += totalMs(piece);
        if (!m_progressClock.isValid())
            advanceProgress();
    }
    if (m_keyQueue.isEmpty()) {
        // Tutto consegnato: si aspetta che il gateway finisca di suonarlo, piu'
        // una coda perche' l'ultimo "su" sia davvero arrivato prima del PTT.
        m_keyAllSent = true;
        m_keyTimer.start(qMax(0, m_keySentMs - elapsed) + 300);
    } else {
        m_keyTimer.start(qMax(10, m_keySentMs - elapsed - lookahead / 2));
    }
}

void CwController::finishRemoteKey(bool immediate)
{
    if (!m_keyActive)
        return;
    m_keyActive = false;
    m_keyAllSent = false;
    m_keyTimer.stop();
    if (immediate && m_hooks.sendKey)
        m_hooks.sendKey({{0, false}}, m_toneHz);        // il tasto su, per non lasciare la nota accesa
    m_keyQueue.clear();
    if (m_hooks.remotePtt)
        m_hooks.remotePtt(false);
    setSending(false, -1);
}

void CwController::stop()
{
    emit stopRequested();
    endStraightKey();
    // This button is an emergency release, not merely a UI-state transition.
    // Always send both stop_morse and PTT OFF: some radios keep draining an
    // internal CW memory after our duration estimate, while others do not
    // implement stop_morse at all.  In the latter case PTT OFF is the only
    // portable command that can force the transmitter back to RX.  The calls
    // are idempotent, so doing this while the controller already looks idle
    // is intentional and safe.
    if (m_hooks.stopRigMorse) m_hooks.stopRigMorse();
    if (m_hooks.rigPtt) m_hooks.rigPtt(false);
    m_rigPttOwned = false; // the unconditional release above already did it
    m_rigStopArmed = false;
    // Invalidate late CAT acknowledgements and discard every queued chunk,
    // even if a backend or mode change made m_rigActive false meanwhile.
    finishRigKey();
    finishRemoteKey(true);
    m_audioDone.stop();
    m_keyer.stop();
    m_winKeyer.stop();
    if (m_hooks.abortAudio)
        m_hooks.abortAudio();
    setSending(false, -1);
}

void CwController::suspend()
{
    // stop() releases every transmit path first (CAT PTT, remote keying,
    // sidetone and queued Morse).  Closing the local keyers afterwards makes
    // the CW -> digital/SSB transition a complete ownership hand-off instead
    // of leaving a serial worker and its native handle alive until process
    // destruction.
    stop();
    m_keyerRetryTimer.stop();
    m_keyer.close();
    m_winKeyer.close();
    m_started = false;
    releaseDecoderToneHold();
    m_decoder.reset();
    m_scope.clear();
    emit decoderScopeChanged();
    emit txChanged();
}

void CwController::setSending(bool on, int macroIndex)
{
    if (!on)
        resetProgress();
    if (m_sending == on && m_activeMacro == macroIndex)
        return;
    m_sending = on;
    m_activeMacro = on ? macroIndex : -1;
    emit sendingChanged();
}

void CwController::setShowProgress(bool show)
{
    if (m_showProgress == show)
        return;
    m_showProgress = show;
    save();
    emit showProgressChanged();
    emit txProgressIndexChanged();
}

int CwController::txProgressIndex() const
{
    const qint64 index = m_progressPosition - m_txBase;
    return m_showProgress && index >= 0 && index < m_txText.size() ? int(index) : -1;
}

void CwController::setProgressPosition(qint64 position)
{
    const int previous = txProgressIndex();
    m_progressPosition = position;
    if (txProgressIndex() != previous)
        emit txProgressIndexChanged();
}

void CwController::resetProgress()
{
    m_progressTimer.stop();
    m_progressClock.invalidate();
    m_progressMarks.clear();
    m_serialPositions.clear();
    setProgressPosition(-1);
}

void CwController::queueProgress(const QList<TxMark>& marks, int delayMs)
{
    // Keep an early CAT refill behind the text still playing in the radio.
    qint64 base = (m_progressClock.isValid() ? m_progressClock.elapsed() : 0) + delayMs;
    if (!m_progressMarks.isEmpty())
        base = qMax(base, m_progressMarks.last().atMs);
    for (const auto& mark : marks)
        m_progressMarks.append({base + mark.atMs, mark.position});
}

void CwController::advanceProgress()
{
    if (m_progressMarks.isEmpty())
        return;
    if (!m_progressClock.isValid())
        m_progressClock.start();
    // Absolute deadlines avoid accumulating timer jitter over long messages.
    const qint64 now = m_progressClock.elapsed();
    qint64 position = m_progressPosition;
    while (!m_progressMarks.isEmpty() && m_progressMarks.first().atMs <= now)
        position = m_progressMarks.takeFirst().position;
    if (!m_progressMarks.isEmpty())
        m_progressTimer.start(int(m_progressMarks.first().atMs - now));
    setProgressPosition(position);
}

qint64 CwController::appendTxTranscript(const QString& text)
{
    QString clean = text;
    clean.replace(errorProsign, QStringLiteral("<HH>"));
    clean.replace(QRegularExpression(QStringLiteral("[\\r\\n]+")), QStringLiteral(" "));
    clean = clean.trimmed();
    if (clean.isEmpty())
        return -1;

    const int previous = txProgressIndex();
    const QString line = QStringLiteral("[%1] %2")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")), clean);
    if (!m_txText.isEmpty())
        m_txText += QLatin1Char('\n');
    m_txText += line;
    if (m_txText.size() > 4000) {
        m_txBase += m_txText.size() - 3000;
        m_txText = m_txText.right(3000);
    }
    const qint64 start = m_txBase + m_txText.size() - clean.size();
    emit txTranscriptChanged();
    if (txProgressIndex() != previous)
        emit txProgressIndexChanged();
    return start;
}

// ── macro ──────────────────────────────────────────────────────────────────

QVariantList CwController::macros() const
{
    QVariantList out;
    for (const Macro& m : m_macros)
        out << QVariantMap{{QStringLiteral("label"), m.label},
                           {QStringLiteral("text"), m.text},
                           {QStringLiteral("shortcut"), m.shortcut}};
    return out;
}

void CwController::setMacro(int index, const QString& label, const QString& text)
{
    if (index < 0 || index >= m_macros.size())
        return;
    m_macros[index].label = label;
    m_macros[index].text = text;
    save();
    emit macrosChanged();
}

bool CwController::setMacroShortcut(int index, const QString& shortcut)
{
    if (index < 0 || index >= m_macros.size())
        return false;
    const QString normalized = shortcut.trimmed();
    const auto reserved = reservedActionShortcut(normalized);
    if (reserved != Qt::Key_unknown) {
        emit message(reserved == Qt::Key_Space ? tr("Ctrl+Space is reserved for Straight Key.")
                     : reserved == Qt::Key_W ? tr("Ctrl+W is reserved for Send WX.")
                                           : tr("Ctrl+H is reserved for the CW error signal."),
                     QStringLiteral("warning"));
        return false;
    }
    if (m_macros[index].shortcut == normalized)
        return true;
    m_macros[index].shortcut = normalized;
    save();
    emit macrosChanged();
    return true;
}

int CwController::macroForKey(int key, int modifiers) const
{
    const int mask = Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;
    const QKeySequence pressed(key | (modifiers & mask));
    for (int i = 0; i < m_macros.size(); ++i) {
        const QKeySequence binding = QKeySequence::fromString(m_macros[i].shortcut, QKeySequence::PortableText);
        if (!binding.isEmpty() && binding.count() == 1 && binding == pressed)
            return i;
    }
    return -1;
}

void CwController::addMacro()
{
    if (m_macros.size() >= kMaxMacros)
        return;
    const QString key = QStringLiteral("F%1").arg(m_macros.size() + 1);
    m_macros.append({key, QString(), key});
    save();
    emit macrosChanged();
}

void CwController::removeMacro(int index)
{
    // Almeno un tasto resta sempre: una tastiera senza tasti non si puo'
    // nemmeno riempire di nuovo.
    if (index < 0 || index >= m_macros.size() || m_macros.size() <= 1)
        return;
    m_macros.removeAt(index);
    save();
    emit macrosChanged();
}

void CwController::resetMacros()
{
    m_macros = defaultMacros();
    save();
    emit macrosChanged();
}

}  // namespace decodium::cw
