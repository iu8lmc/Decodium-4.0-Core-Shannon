#include "DecodiumBridge.h"
#include "DecodiumLegacyBackend.h"
#include "src/rtl/RtlSdrInput.h"
#include "Audio/soundin.h"
#include "Audio/soundout.h"
#include <QAudioSink>
#include <QDateTime>
#include <QtMath>

void decodiumBridgeAudioLevelLog(const QString&);
qreal decodiumBridgeTxAttenuationFromSlider(double);
float decodiumBridgeRxInputGainFromLevel(double);
qreal decodiumBridgeTxGainFromSlider(double);
int decodiumBridgeLegacyTxAttenuationFromLevel(double);

double DecodiumBridge::audioLevel() const { return m_audioLevel; }
double DecodiumBridge::sMeter() const { return m_sMeter; }

QVariantMap DecodiumBridge::audioInputDiagnostics() const
{
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const bool legacySource = usingLegacyBackendForRx() && m_monitorRequested;
    const bool captureActive = m_soundInput
        || m_tciAudioCaptureActive
        || (m_rtlSdrInput && m_rtlSdrInput->isRunning())
        || legacySource
        || (m_decoPortUseRemote && m_monitorRequested);

    qint64 startedMs = qMax(m_rxAudioStartupStartMs, m_lastAudioCaptureStartMs);
    if (m_monitoringSince.isValid()) {
        startedMs = qMax(startedMs, m_monitoringSince.toMSecsSinceEpoch());
    }

    qint64 lastSampleMs = qMax(m_lastAudioHealthMs, m_lastLegacyPcmSampleMs);
    // Ignore a sample from the previous capture after a source or mode change.
    if (startedMs > 0 && lastSampleMs < startedMs) {
        lastSampleMs = 0;
    }

    const bool metricsAvailable = m_lastAudioHealthMs > 0
        && (startedMs <= 0 || m_lastAudioHealthMs >= startedMs)
        && nowMs - m_lastAudioHealthMs <= 3000;
    const bool samplesFresh = lastSampleMs > 0 && nowMs - lastSampleMs <= 5000;

    QString source = QStringLiteral("local");
    if (m_decoPortUseRemote) {
        source = QStringLiteral("remote");
    } else if (rtlSdrEnabled()) {
        source = QStringLiteral("rtl-sdr");
    } else if (m_tciAudioCaptureActive) {
        source = QStringLiteral("tci");
    } else if (legacySource) {
        source = QStringLiteral("legacy");
    }

    QVariantMap result;
    result.insert(QStringLiteral("monitoring"), m_monitoring);
    result.insert(QStringLiteral("paused"), m_transmitting || m_tuning || m_rxAudioSuspendedForTx);
    result.insert(QStringLiteral("captureActive"), captureActive);
    result.insert(QStringLiteral("samplesFresh"), samplesFresh);
    result.insert(QStringLiteral("metricsAvailable"), metricsAvailable);
    result.insert(QStringLiteral("legacySource"), legacySource);
    result.insert(QStringLiteral("source"), source);
    result.insert(QStringLiteral("device"), m_activeRxInputDeviceName);
    result.insert(QStringLiteral("sampleAgeMs"), lastSampleMs > 0 ? nowMs - lastSampleMs : -1);
    result.insert(QStringLiteral("captureAgeMs"), startedMs > 0 ? nowMs - startedMs : -1);
    result.insert(QStringLiteral("rms"), m_lastAudioHealthRms);
    result.insert(QStringLiteral("peak"), m_lastAudioHealthPeak);
    result.insert(QStringLiteral("clippedSamples"), m_lastAudioHealthClippedSamples);
    result.insert(QStringLiteral("samples"), m_lastAudioHealthSamples);
    result.insert(QStringLiteral("legacyLevel"), m_audioLevel);
    return result;
}

void DecodiumBridge::setRxInputLevel(double v)
{
    applyRxInputLevel(v, false);
}

void DecodiumBridge::setAutoRxInputLevel(bool enabled)
{
    if (m_autoRxInputLevel == enabled) {
        return;
    }

    m_autoRxInputLevel = enabled;
    m_autoRxLevelLowStartMs = 0;
    m_autoRxLevelLastAdjustMs = 0;
    m_autoRxLevelManualHoldUntilMs = 0;
    decodiumBridgeAudioLevelLog(QStringLiteral("Auto RX Input Level %1").arg(enabled ? QStringLiteral("enabled")
                                                                  : QStringLiteral("disabled")));
    emit autoRxInputLevelChanged();
}

void DecodiumBridge::applyRxInputLevel(double level, bool automatic)
{
    double const bounded = qBound(0.0, level, 100.0);
    if (qFuzzyCompare(m_rxInputLevel + 1.0, bounded + 1.0)) {
        return;
    }

    if (!automatic && m_autoRxInputLevel) {
        m_autoRxInputLevel = false;
        m_autoRxLevelLowStartMs = 0;
        m_autoRxLevelLastAdjustMs = 0;
        m_autoRxLevelManualHoldUntilMs = 0;
        decodiumBridgeAudioLevelLog(QStringLiteral("Auto RX Input Level disabled by manual RX level change"));
        emit autoRxInputLevelChanged();
    }

    decodiumBridgeAudioLevelLog(QStringLiteral("%1RxInputLevel: requested=%2 previous=%3 legacy=%4")
                  .arg(automatic ? QStringLiteral("auto") : QStringLiteral("set"),
                       QString::number(bounded, 'f', 1),
                       QString::number(m_rxInputLevel, 'f', 1),
                       usingLegacyBackendForTx() ? QStringLiteral("1") : QStringLiteral("0")));
    m_rxInputLevel = bounded;
    if (usingLegacyBackendForTx()) {
        m_legacyBackend->setRxInputLevel(qRound(m_rxInputLevel));
    }
    if (m_soundInput) m_soundInput->setInputGain(decodiumBridgeRxInputGainFromLevel(m_rxInputLevel));
    emit rxInputLevelChanged();
}

void DecodiumBridge::setTxOutputLevel(double v)
{
    double const bounded = qBound(0.0, v, 450.0);
    if (qFuzzyCompare(m_txOutputLevel + 1.0, bounded + 1.0)) {
        return;
    }

    m_txOutputLevel = bounded;

    if (usingLegacyBackendForTx()) {
        m_legacyBackend->setTxOutputAttenuation(decodiumBridgeLegacyTxAttenuationFromLevel(m_txOutputLevel));
    }

    qreal const attenuationDb = decodiumBridgeTxAttenuationFromSlider(m_txOutputLevel);
    if (m_soundOutput) {
        m_soundOutput->setAttenuation(attenuationDb);
    }
    if (m_txAudioSink) {
        m_txAudioSink->setVolume(static_cast<float>(decodiumBridgeTxGainFromSlider(m_txOutputLevel)));
    }

    emit txOutputLevelChanged();
}

