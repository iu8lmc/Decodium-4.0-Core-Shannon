#include "DecodiumBridge.h"
#include "DecodiumBridgeTxFormat.h"
#if defined(Q_OS_MACOS)
#include "Audio/soundout.h"
#include "DecodiumLegacyBackend.h"
#include "LegacyAudioWindow.h"
#include <QElapsedTimer>
void decodiumBridgeTxPrepareTimelineLog(const QString&);
#endif
#include <QCoreApplication>
#include <QTimer>

QAudioDevice decodiumBridgeFindTxOutputDevice(const QString&, const QString&, const QList<QAudioDevice>&, const QAudioDevice&, bool*, QString*);
QString decodiumBridgeAudioDeviceIdSettingForLog(QString);
QString decodiumBridgeAudioDeviceIdForSettings(const QAudioDevice&);
void decodiumBridgeTxPrecomputeLog(const QString&);

QAudioDevice DecodiumBridge::resolveTxOutputDevice(bool* requestedDeviceFound)
{
    if (!m_audioDeviceCacheValid || m_audioDeviceCacheDirty) {
        m_cachedTxOutputDeviceValid = false;
        refreshAudioDeviceCache(QStringLiteral("resolveTxOutputDevice route refresh"), false, true);
    }

    if (m_cachedTxOutputDeviceValid
        && m_cachedTxOutputDeviceName == m_audioOutputDevice
        && m_cachedTxOutputDeviceId == m_audioOutputDeviceId) {
        if (requestedDeviceFound) {
            *requestedDeviceFound = m_cachedTxOutputDeviceFound;
        }
        return m_cachedTxOutputDevice;
    }

    bool found = false;
    QString matchReason;
    QAudioDevice device = decodiumBridgeFindTxOutputDevice(m_audioOutputDevice,
                                           m_audioOutputDeviceId,
                                           cachedAudioOutputs(QStringLiteral("resolveTxOutputDevice"), false),
                                           cachedDefaultAudioOutput(QStringLiteral("resolveTxOutputDevice"), false),
                                           &found,
                                           &matchReason);
    decodiumBridgeTxPrecomputeLog(QStringLiteral("resolveTxOutputDevice: saved=[%1] saved_id=%2 match=%3 found=%4 selected=[%5] selected_id=%6")
                  .arg(m_audioOutputDevice,
                       decodiumBridgeAudioDeviceIdSettingForLog(m_audioOutputDeviceId),
                       matchReason,
                       found ? QStringLiteral("1") : QStringLiteral("0"),
                       device.description(),
                       decodiumBridgeAudioDeviceIdSettingForLog(decodiumBridgeAudioDeviceIdForSettings(device))));
    if (found) {
        rememberAudioOutputDeviceIdentity(device,
                                          QStringLiteral("resolveTxOutputDevice %1").arg(matchReason),
                                          !m_audioOutputDevice.trimmed().isEmpty());
    }
    m_cachedTxOutputDeviceName = m_audioOutputDevice;
    m_cachedTxOutputDeviceId = m_audioOutputDeviceId;
    m_cachedTxOutputDeviceFound = found;
    m_cachedTxOutputDevice = device;
    m_cachedTxOutputDeviceValid = true;
    if (requestedDeviceFound) {
        *requestedDeviceFound = found;
    }
    return device;
}

void DecodiumBridge::scheduleTxAudioPrecompute(int delayMs)
{
    if (m_shuttingDown || QCoreApplication::closingDown()) return;

    // A long wait for a quiet RX interval must not mask a new TX selection.
    // Always read the current message at expiry, never a captured selection.
    if (!m_txAudioPrecomputeTimer) {
        m_txAudioPrecomputeTimer = new QTimer(this);
        m_txAudioPrecomputeTimer->setSingleShot(true);
        connect(m_txAudioPrecomputeTimer, &QTimer::timeout, this, [this]() {
            precomputeTxAudioForCurrentMessage(QStringLiteral("scheduled"));
        });
    }
    int const delay = qMax(0, delayMs);
    if (!m_txAudioPrecomputeTimer->isActive() || m_txAudioPrecomputeTimer->remainingTime() > delay) {
        m_txAudioPrecomputeTimer->start(delay);
    }
}

void DecodiumBridge::precomputeTxAudioForCurrentMessage(const QString& reason)
{
    if (m_shuttingDown || QCoreApplication::closingDown() || m_transmitting || m_tuning
        || m_txRequested || m_pttPending || m_pttConfirmed || m_txAudioRestartPending
        || (!m_txEnabled && !m_autoCqRepeat && !m_deferredManualSyncTx)) {
        return;
    }
    bool busy = m_decoding;
#if defined(Q_OS_MACOS)
    bool const localFtx = m_legacyBackend && !m_decoPortUseRemote
        && (m_mode == QStringLiteral("FT8") || m_mode == QStringLiteral("FT4")
            || m_mode == QStringLiteral("FT2"))
        && shouldUseBridgeAudioForLegacyDigitalTx();
    if (localFtx) {
        if (m_cwTxActive || m_telemetryTxActive || m_ft2LinkTxActive || multiStreamActive()
            || legacyBridgeAudioTxInFlight() || m_foxElasticTxNow) return;
        // The dashboard DEC indicator stays on throughout legacy monitoring.
        // Only a real decode pass should defer preparation.
        busy = m_legacyBackend->decoderBusy();
    }
#endif
    if (busy || !m_decodeStartMsBySerial.isEmpty() || m_asyncDecodePending) {
        scheduleTxAudioPrecompute(250);
        return;
    }
    int const slotDelayMs = txAudioPrecomputeRetryDelayMs(m_mode, m_monitoring);
    if (slotDelayMs > 0) {
        scheduleTxAudioPrecompute(slotDelayMs);
        return;
    }

    QString const msg = buildCurrentTxMessage();
    if (msg.trimmed().isEmpty()) {
        return;
    }

    // Con la radio remota in uso il PCM per la scheda locale non serve: l'audio
    // esce dalla forma d'onda verso la rete. Costruirlo comunque vuol dire
    // pretendere un dispositivo di uscita che su quel computer puo' benissimo
    // non esserci — e fallire li', prima ancora di provare a trasmettere.
    bool needPcm = !usingTciAudioInput() && !m_decoPortUseRemote;
#if defined(Q_OS_MAC)
    needPcm = shouldUseBridgeAudioForLegacyDigitalTx() && !m_decoPortUseRemote;
#endif

    QVector<float> wave;
    QByteArray pcm;
    QAudioFormat format;
    QAudioDevice device;
    QString error;
    if (ensureTxAudioPrepared(msg, effectiveTxAudioFrequencyHz(), needPcm,
                              &wave, &pcm, &format, &device, &error)) {
#if defined(Q_OS_MACOS)
        if (localFtx && needPcm && m_txEnabled && m_monitoring && m_soundOutput
            && !m_txRequested && !m_transmitting && !m_tuning && !device.isNull()
            && (m_cachedTxOutputDeviceFound || (m_audioOutputDevice.trimmed().isEmpty()
                                               && m_audioOutputDeviceId.isEmpty()))
            && format.isValid() && !pcm.isEmpty()) {
            // Exercise the same timing policy before the first PTT edge. The
            // actual request always computes a fresh window with its own UTC.
            auto const window = decodium::tx::legacyAudioWindow(
                m_mode, correctedUtcEpochMs(), effectivePeriodMsForMode(m_mode),
                m_monitoring, shouldAlignTxAudioToCurrentSyncSlot(), m_asyncTxEnabled,
                m_ft2ConservativeTiming, m_foxElasticTxNow, m_ftxImmediateClickTx, !multiStreamActive());
            if (window.periodMs && !txAudioPrecomputeRetryDelayMs(m_mode, true)) {
                QElapsedTimer timer;
                timer.start();
                bool const ready = m_soundOutput->prepareSilentOutput(
                    device, static_cast<unsigned>(qMax(1, format.channelCount())), 16384);
                decodiumBridgeTxPrepareTimelineLog(
                    QStringLiteral("[TX-TL] legacy_tx_prewarm mode=%1 ready=%2 open_ms=%3 pcm_bytes=%4")
                        .arg(m_mode).arg(int(ready)).arg(timer.elapsed()).arg(pcm.size()));
            }
        }
#endif
        QString const pcmInfo = needPcm
            ? QString::number(pcm.size())
            : QStringLiteral("not-required");
        decodiumBridgeTxPrecomputeLog(QStringLiteral("TX audio precomputed (%1): mode=%2 msg=[%3] samples=%4 pcm=%5")
                      .arg(reason, m_mode, msg.trimmed())
                      .arg(wave.size())
                      .arg(pcmInfo));
    } else if (!error.isEmpty()) {
        decodiumBridgeTxPrecomputeLog(QStringLiteral("TX audio precompute skipped (%1): %2").arg(reason, error));
    }
}

