#include "DecodiumBridge.h"
#include "Audio/soundout.h"
#include "Modulator/Modulator.hpp"
#include <QBuffer>
#include <QDateTime>
#include <QDebug>
#include <QElapsedTimer>
#include <QTimer>

#if defined(Q_OS_MACOS)
#include <AudioToolbox/AudioToolbox.h>
#include <QElapsedTimer>
#include <QThreadPool>
#include <mutex>

namespace {
void warmUpCoreAudioRegistry()
{
    // The first HAL lookup can wait for macOS to scan audio components.
    // Do it off the TX path, without creating an audio unit or opening a device.
    static std::once_flag scheduled;
    std::call_once(scheduled, [] {
        QThreadPool::globalInstance()->start([] {
            QElapsedTimer timer;
            timer.start();
            AudioComponentDescription const halOutput {
                kAudioUnitType_Output, kAudioUnitSubType_HALOutput,
                kAudioUnitManufacturer_Apple, 0, 0
            };
            bool const found = AudioComponentFindNext(nullptr, &halOutput) != nullptr;
            qInfo().noquote() << "[TX-TL] coreaudio_registry_warmup elapsed_ms=" << timer.elapsed()
                              << "hal_output_found=" << int(found);
        });
    });
}
} // namespace
#endif

void decodiumBridgeDecodeFlowLog(const QString&);
QAudioFormat decodiumBridgeTxPrepareChooseFormat(const QAudioDevice&);
#define bridgeLog decodiumBridgeDecodeFlowLog

void DecodiumBridge::initialiseTxAudioOutput()
{
#if defined(Q_OS_MACOS)
    warmUpCoreAudioRegistry();
#endif
    // TX audio: Modulator (QIODevice pull) + SoundOutput (QAudioSink Qt6)
    m_modulator  = new Modulator(48000, 15.0, this);
    m_soundOutput = new SoundOutput();

#if defined(Q_OS_MACOS)
    // The embedded sequencer can arm or edit a reply without calling
    // setTxEnabled(). Coalesce its signals with the normal preparation timer.
    auto const prepareReply = [this] {
        if (m_txEnabled && !m_txRequested && !m_transmitting && !m_tuning
            && (m_mode == QStringLiteral("FT8") || m_mode == QStringLiteral("FT4")
                || m_mode == QStringLiteral("FT2"))) {
            scheduleTxAudioPrecompute(25);
        }
    };
    auto const resetOutput = [this, prepareReply] {
        if (m_soundOutput && !m_txRequested && !m_transmitting && !m_tuning)
            m_soundOutput->releaseSilentOutput();
        prepareReply();
    };
    connect(this, &DecodiumBridge::txEnabledChanged, this, [this, prepareReply] {
        if (!m_txEnabled) {
            if (m_txAudioPrecomputeTimer) m_txAudioPrecomputeTimer->stop();
            if (m_soundOutput) m_soundOutput->releaseSilentOutput();
        } else {
            prepareReply();
        }
    });
    connect(this, &DecodiumBridge::currentTxMessageChanged, this, [this, prepareReply] {
        if (m_operatorFt8LateSlot >= 0 && !isOperatorFt8LateCurrentRequest())
            consumeOperatorFt8LateRequest();
        prepareReply();
    });
    connect(this, &DecodiumBridge::audioOutputChannelChanged, this, prepareReply);
    connect(this, &DecodiumBridge::audioOutputDeviceChanged, this, resetOutput);
    connect(this, &DecodiumBridge::modeChanged, this, resetOutput);
    connect(this, &DecodiumBridge::monitoringChanged, this, resetOutput);
#endif

    // PTT giu' automatico quando il Modulator si ferma (fine TX/Tune).
    // Il device audio puo' consumare il QIODevice prima che il buffer hardware
    // sia realmente uscito: non abbassare PTT prima della durata della waveform.
    connect(m_modulator, &Modulator::stateChanged, this, [this](Modulator::ModulatorState st) {
        if (st == Modulator::Idle) {
            qint64 const nowMs = QDateTime::currentMSecsSinceEpoch();
            if (!m_tuning && m_transmitting && m_txPlaybackHoldUntilMs > nowMs) {
                qint64 const delayMs = qMax<qint64>(1, m_txPlaybackHoldUntilMs - nowMs);
                if (!m_txPlaybackReleasePending) {
                    m_txPlaybackReleasePending = true;
                    bridgeLog(QStringLiteral("modulator idle early: holding PTT for %1 ms").arg(delayMs));
                    QTimer::singleShot(delayMs, this, [this]() {
                        if (m_modulator && m_modulator->isActive()) {
                            m_txPlaybackReleasePending = false;
                            return;
                        }
                        finishModulatorIdlePlayback(QStringLiteral("held-idle"));
                    });
                }
                return;
            }
            finishModulatorIdlePlayback(QStringLiteral("idle"));
        }
    });
    connect(m_soundOutput, &SoundOutput::error, this, [this](const QString& msg) {
        QString text = msg.trimmed();
        if (!text.startsWith(QStringLiteral("Audio "), Qt::CaseInsensitive)) {
            text = QStringLiteral("Audio TX: ") + text;
        }
        bridgeLog("SoundOutput error: " + text);
        const QString device = m_audioOutputDevice.trimmed().isEmpty()
            ? tr("default output device") : m_audioOutputDevice.trimmed();
        emit warningRaised(tr("Transmission audio error"),
                           tr("The transmission audio output reported an error. Device: %1.\n\n%2\n\nCheck that the selected output device is connected and available in Settings > Audio.")
                               .arg(device, text),
                           QString());
        if ((m_bridgeAudioLegacyTxActive || m_ft2LinkTxActive) && m_transmitting) {
            m_txPlaybackHoldUntilMs = 0;
            m_txPlaybackHardDeadlineMs = 0;
            m_txPlaybackReleasePending = false;
            if (m_txPcmBuffer && m_txPcmBuffer->isOpen()) {
                m_txPcmBuffer->seek(m_txPcmBuffer->size());
            }
            QTimer::singleShot(0, this, [this]() {
                if ((m_bridgeAudioLegacyTxActive || m_ft2LinkTxActive) && m_transmitting) {
                    if (m_ft2LinkTxActive && !m_bridgeAudioLegacyTxActive && m_soundOutput) {
                        finishModulatorIdlePlayback(QStringLiteral("sound-output-error"));
                    } else {
                        completeTxPlayback(QStringLiteral("sound-output-error"), true);
                    }
                }
            });
        }
    });
    connect(m_soundOutput, &SoundOutput::status, this, [](const QString& msg) {
        bridgeLog("SoundOutput: " + msg);
    });

}

#if defined(Q_OS_MACOS)
void DecodiumBridge::prewarmTxAudioOutputForStartup()
{
    if (!m_soundOutput || m_txRequested || m_transmitting || m_tuning || m_shuttingDown) {
        return;
    }

    bool requestedDeviceFound = false;
    QAudioDevice const device = resolveTxOutputDevice(&requestedDeviceFound);
    bool const implicitDefault = m_audioOutputDevice.trimmed().isEmpty()
        && m_audioOutputDeviceId.isEmpty();
    if (device.isNull() || (!requestedDeviceFound && !implicitDefault)) {
        qInfo().noquote() << "[TX-TL] startup_output_prewarm skipped: requested TX output is unavailable";
        return;
    }

    QAudioFormat const format = decodiumBridgeTxPrepareChooseFormat(device);
    if (!format.isValid()) {
        qInfo().noquote() << "[TX-TL] startup_output_prewarm skipped: invalid TX format"
                          << "device=" << device.description();
        return;
    }

    QElapsedTimer timer;
    timer.start();
    bool const ready = m_soundOutput->prepareSilentOutput(
        device, static_cast<unsigned>(qMax(1, format.channelCount())), 16384);
    qInfo().noquote() << "[TX-TL] startup_output_prewarm"
                      << "ready=" << int(ready)
                      << "elapsed_ms=" << timer.elapsed()
                      << "device=" << device.description();
}
#endif
