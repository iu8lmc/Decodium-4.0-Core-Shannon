#include "DecodiumBridge.h"
#include "BridgeConfigConstants.h"
#include "DecodiumLegacyBackend.h"
#include "Network/UdpClientId.hpp"
#include "PttTransitionPolicy.h"
#include "LegacyAudioWindow.h"
#if defined(Q_OS_MACOS)
#include "Audio/RepeatedPcmGuard.hpp"
#endif
#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QMutexLocker>
#include <QScopeGuard>
#include <QTimer>

bool decodiumBridgeEmbeddedLegacyRigEnabled(const QString&, bool);
bool decodiumBridgeSharedCatCanPtt(QObject const*, DecodiumTransceiverManager*, const QString&, DecodiumOmniRigManager*, DecodiumLegacyBackend*);
bool decodiumBridgeSharedCatUsesVox(QObject const*, DecodiumTransceiverManager*, const QString&, DecodiumOmniRigManager*);
void decodiumBridgeSharedCatSetTxPtt(QObject const*, DecodiumTransceiverManager*, const QString&, bool, double, DecodiumOmniRigManager*, DecodiumLegacyBackend*);
bool decodiumBridgeSharedCatSetTxPttAsync(QObject const*, DecodiumTransceiverManager*, const QString&, bool, double, DecodiumOmniRigManager*, DecodiumLegacyBackend*);
bool decodiumBridgeSharedCatSetTxPttAsyncWithDeadline(QObject const*, DecodiumTransceiverManager*, const QString&, bool, double, DecodiumOmniRigManager*, DecodiumLegacyBackend*, int, int);
bool decodiumBridgeSharedCatSupportsPttDeadline(DecodiumTransceiverManager*, const QString&, DecodiumLegacyBackend*);
bool decodiumBridgeCatSuppressedForTx();
void decodiumBridgeTxPrepareTimelineLog(const QString&);
void decodiumBridgeAudioLevelLog(const QString&);
#define embeddedLegacyRigControlEnabledForBackend decodiumBridgeEmbeddedLegacyRigEnabled
#define activeCatCanPtt decodiumBridgeSharedCatCanPtt
#define activeCatUsesVoxPtt decodiumBridgeSharedCatUsesVox
#define activeCatSetTxPtt decodiumBridgeSharedCatSetTxPtt
#define activeCatSetTxPttAsync decodiumBridgeSharedCatSetTxPttAsync
#define catSuppressedByEnvironment decodiumBridgeCatSuppressedForTx
#define txTimelineLog decodiumBridgeTxPrepareTimelineLog
#define bridgeLog decodiumBridgeAudioLevelLog

bool DecodiumBridge::ensureLegacyBackendAvailable()
{
    if (legacyBackendAvailable()) {
        return true;
    }

    bool const createdNow = (m_legacyBackend == nullptr);
    if (!m_legacyBackend) {
        if (auto * app = QCoreApplication::instance()) {
            app->setProperty("decodiumEmbeddedLegacyRigControlEnabled",
                             embeddedLegacyRigControlEnabledForBackend(m_catBackend,
                                                                       legacyTxBackendRequested()));
        }
        QStringList const udpClientIds {
            decodium::network::normalizedUdpClientId(getSetting(QStringLiteral("UDPClientId"), QStringLiteral("Decodium")).toString()),
            decodium::network::normalizedUdpClientId(getSetting(QStringLiteral("UDPSecondaryClientId"), QStringLiteral("Decodium")).toString()),
            decodium::network::normalizedUdpClientId(getSetting(QStringLiteral("UDPTertiaryClientId"), QStringLiteral("Decodium")).toString())};
        m_legacyBackend = new DecodiumLegacyBackend(this, udpClientIds);
    }

    if (!legacyBackendAvailable()) {
        bridgeLog("Legacy backend unavailable: " + (m_legacyBackend ? m_legacyBackend->failureReason()
                                                                    : QStringLiteral("unknown error")));
        return false;
    }

    applyAutoCqBurstCadenceToLegacyBackend();

    if (createdNow) {
        connect(m_legacyBackend, &DecodiumLegacyBackend::waterfallRowReady,
                this, &DecodiumBridge::onLegacyWaterfallRow);
        connect(m_legacyBackend, &DecodiumLegacyBackend::audioSamplesReady,
                this, &DecodiumBridge::onLegacyAudioSamples);
        connect(m_legacyBackend, &DecodiumLegacyBackend::primeRecovery,
                this, &DecodiumBridge::primeRecovery);
        connect(m_legacyBackend, &DecodiumLegacyBackend::primeLateRecovery,
                this, &DecodiumBridge::onPrimeLateRecovery);
        connect(m_legacyBackend, &DecodiumLegacyBackend::primePass,
                this, &DecodiumBridge::primePass);
#if defined(Q_OS_MACOS)
        // Core Audio can replay the same 250 ms with normal levels and callback
        // cadence. Report it once per incident without interrupting RX or PTT.
        connect(m_legacyBackend, &DecodiumLegacyBackend::audioSamplesReady, this,
                [this, guard = decodium::audio::RepeatedPcmGuard{}](const QByteArray& pcm) mutable {
            if (m_shuttingDown || !m_monitoring || m_transmitting || m_tuning
                || m_decoPortUseRemote || m_tciAudioCaptureActive
                || m_mode != QStringLiteral("FT8")) {
                guard.reset();
                return;
            }
            if (guard.feed(reinterpret_cast<const qint16*>(pcm.constData()), pcm.size() / sizeof(qint16))) {
                qWarning() << "[RXAUDIO] Repeated 250 ms audio blocks for 3 s, input" << m_audioInputDevice;
                emit statusMessage(tr("FT8 audio is repeating. Check the audio input and USB connection."));
            }
        });
#endif
        // Consume live Hound decodes once, before the display filters and
        // independently of the ordinary FT8 Auto Seq toggle.
        connect(m_legacyBackend, &DecodiumLegacyBackend::houndDecode,
                this, [this](QStringList const& fields) {
            if (!m_shuttingDown && m_mode == QStringLiteral("FT8") && m_houndMode
                && usingLegacyBackendForRx()) {
                autoSequenceStep(fields);
            }
        });
        connect(m_legacyBackend, &DecodiumLegacyBackend::adifLogged,
                this, &DecodiumBridge::mirrorLegacyLoggedAdif);
        connect(m_legacyBackend, &DecodiumLegacyBackend::warningRaised,
                this, [this](QString const& title, QString const& summary, QString const& details) {
            emit warningRaised(title, summary, details);
        });
        connect(m_legacyBackend, &DecodiumLegacyBackend::rigErrorRaised,
                this, [this](QString const& title, QString const& summary, QString const& details) {
            emit rigErrorRaised(title, summary, details);
        });
        connect(m_legacyBackend, &DecodiumLegacyBackend::preferencesRequested,
                this, [this]() {
                    emit setupSettingsRequested(0);
                });
        connect(m_legacyBackend, &DecodiumLegacyBackend::quitRequested,
                this, [this]() {
                    emit quitRequested();
                });
        connect(m_legacyBackend, &DecodiumLegacyBackend::rigPttRequested,
                this, [this](bool enabled) {
#if defined(Q_OS_MAC)
                    // Pin the original slot before any logging, routing or signal
                    // delivery. A stalled start must never turn into a late click.
                    QElapsedTimer entry;
                    entry.start();
                    qint64 const rawRequestedAt = enabled ? QDateTime::currentMSecsSinceEpoch() : 0;
                    qint64 const requestedAt = enabled ? correctedUtcEpochMs() : 0;
                    qint64 const clockUs = entry.nsecsElapsed() / 1000;
                    bool const bridgeManagedAudio = shouldUseBridgeAudioForLegacyDigitalTx();
                    qint64 const routeUs = entry.nsecsElapsed() / 1000;
                    if (!enabled || !bridgeManagedAudio)
#endif
                    {
                        bridgeLog(QStringLiteral("legacyPttRequested: on=%1 backend=%2 catConnected=%3")
                                      .arg(enabled ? 1 : 0)
                                      .arg(m_catBackend)
                                      .arg(m_catConnected ? 1 : 0));
                    }
#if defined(Q_OS_MAC)
                    if (bridgeManagedAudio) {
                        if (!enabled) {
                            cancelPendingLegacyBridgeAudioStart(QStringLiteral("legacy-ptt-off"));
                            if (m_bridgeAudioLegacyTxActive) {
                                qint64 const nowMs = QDateTime::currentMSecsSinceEpoch();
                                if (m_txPlaybackHoldUntilMs > nowMs || m_txAudioRestartPending) {
                                    bridgeLog(QStringLiteral("legacyPttRequested: ignored early legacy PTT off while bridge audio is playing hold_ms=%1 restart_pending=%2")
                                                  .arg(qMax<qint64>(0, m_txPlaybackHoldUntilMs - nowMs))
                                                  .arg(m_txAudioRestartPending ? 1 : 0));
                                    return;
                                }
                            }
                            requestLegacyPttOffOnce(QStringLiteral("legacy-ptt-off"));
                            if (m_bridgeAudioLegacyTxActive) {
                                stopBridgeAudioForLegacyDigitalTx(QStringLiteral("legacy-ptt-off"));
                            }
                            clearLegacyPttTransition(QStringLiteral("legacy-ptt-off"));
                            if (usingLegacyBackendForTx() && !useModernSpectrumFeedWithLegacy()) {
                                QTimer::singleShot(0, this, [this]() {
                                    resumeRxAudioAfterTx(QStringLiteral("legacy-ptt-off"));
                                    scheduleLegacyPcmSpectrumRearm(QStringLiteral("legacy-ptt-off"));
                                });
                            }
                            return;
                        }

                        if (m_txRequested || m_pttPending || m_pttConfirmed
                            || m_pttOnDispatched || m_pttConfirmedAction) {
                            clearLegacyPttTransition(QStringLiteral("new-legacy-ptt-on"));
                        }
                        qint64 const clearUs = entry.nsecsElapsed() / 1000;
                        auto const mode = m_mode;
                        bool const boundaryRetry = m_legacyBackend
                            && m_legacyBackend->isBoundaryRetryCurrentSlot();
                        bool const wantsLateOperator = isOperatorFt8LateCurrentRequest();
                        bool const lateOperator = wantsLateOperator
                            && decodiumBridgeSharedCatSupportsPttDeadline(m_hamlibCat, m_catBackend, m_legacyBackend)
                            && !activeCatUsesVoxPtt(this, m_hamlibCat, m_catBackend, m_omniRigCat)
                            && !catSuppressedByEnvironment();
                        if (wantsLateOperator && !lateOperator)
                            consumeOperatorFt8LateRequest();
                        auto const window = decodium::tx::legacyAudioWindow(
                            mode, requestedAt, effectivePeriodMsForMode(mode),
                            m_monitoring && !m_ft2LinkTxActive, shouldAlignTxAudioToCurrentSyncSlot(), m_asyncTxEnabled,
                            m_ft2ConservativeTiming, m_foxElasticTxNow,
                            m_ftxImmediateClickTx && !boundaryRetry, lateOperator);
                        qint64 const windowUs = entry.nsecsElapsed() / 1000;
                        if (window.periodMs && m_legacyBackend) {
                            auto const boundary = decodium::tx::legacyClockBoundary(
                                rawRequestedAt, requestedAt, window.periodMs);
                            if (boundary != decodium::tx::LegacyClockBoundary::SameSlot) {
                                // This signal is synchronous. Stop the embedded edge
                                // before it touches the rig, waveform or RX. Retry only
                                // while corrected UTC catches the current slot.
                                m_legacyBackend->rejectPendingPttRequest(
                                    boundary == decodium::tx::LegacyClockBoundary::Retry);
                                if (boundary != decodium::tx::LegacyClockBoundary::Retry)
                                    consumeOperatorFt8LateRequest();
                                return;
                            }
                        }
                        bool const passed = preflightLegacyBridgeTxBeforePtt(QStringLiteral("legacy-ptt-on"));
                        qint64 const checkedUs = entry.nsecsElapsed() / 1000;
                        // Keep formatting and journal checks off the path to CAT.
                        auto const report = qScopeGuard([&] {
                            txTimelineLog(QStringLiteral("[TX-TL] legacy_ptt_entry mode=%1 request_utc_ms=%2 clock_us=%3 route_us=%4 clear_us=%5 window_us=%6 preflight_us=%7 passed=%8 backend=%9 connected=%10")
                                .arg(mode).arg(requestedAt).arg(clockUs).arg(routeUs - clockUs)
                                .arg(clearUs - routeUs).arg(windowUs - clearUs)
                                .arg(checkedUs - windowUs).arg(int(passed)).arg(m_catBackend).arg(int(m_catConnected)));
                        });
                        if (!passed) {
                            consumeOperatorFt8LateRequest();
                            abortLegacyBridgeTxRequest(QStringLiteral("legacy-ptt-on-preflight"));
                            return;
                        }

                        if (mode != m_mode || !window.allows(correctedUtcEpochMs())) {
                            consumeOperatorFt8LateRequest();
                            txTimelineLog(QStringLiteral("[TX-TL] late_preflight mode=%1 latest_ms=%2")
                                          .arg(mode).arg(window.deadlineMs));
                            abortLegacyBridgeTxRequest(QStringLiteral("late-preflight"));
                            emit statusMessage(tr("TX skipped because the frame no longer fits this slot."));
                            return;
                        }

                        QString const selectedMessage = buildCurrentTxMessage().trimmed();
                        QString const selectedPartner = m_dxCall;
                        int const selectedTx = m_currentTx;
                        int const selectedFrequency = m_txFrequency;
                        auto startConfirmedBridgeAudio = [this, window, mode, selectedMessage,
                                                          selectedPartner, selectedTx, selectedFrequency]() -> bool {
                            syncLegacyBackendState();
                            if (window.alignedFt8 && (selectedMessage != buildCurrentTxMessage().trimmed()
                                || selectedPartner != m_dxCall || selectedTx != m_currentTx
                                || selectedFrequency != m_txFrequency)) {
                                failLegacyPttTransition(tr("TX selection changed while awaiting PTT."), false);
                                return true;
                            }
                            if (mode != m_mode || !window.allows(correctedUtcEpochMs())) {
                                failLegacyPttTransition(tr("PTT arrived too late for this slot."), false);
                                return true; // failure handled here, no automatic retry
                            }
                            bool const started = startBridgeAudioForLegacyDigitalTx(
                                QStringLiteral("legacy-ptt-confirmed"), window);
                            if (!started) {
                                bridgeLog(QStringLiteral("legacyPttRequested: bridge TX audio failed after PTT confirmation"));
                            }
                            return started;
                        };

                        bool const canPtt = activeCatCanPtt(
                            this, m_hamlibCat, m_catBackend,
                            m_omniRigCat, m_legacyBackend);
                        bool const voxPtt = activeCatUsesVoxPtt(
                            this, m_hamlibCat, m_catBackend, m_omniRigCat);
                        bool const audioOnly = voxPtt || catSuppressedByEnvironment();
                        decodium::tx::PttConfirmationMode const confirmationMode = audioOnly
                            ? decodium::tx::PttConfirmationMode::AudioActivity
                            : decodium::tx::pttConfirmationMode(activePttMethod(), canPtt);
                        int feedbackTimeoutMs = -1;
                        if (window.alignedFt8 && window.periodMs > 0) {
                            qint64 const remaining = window.slotStartMs + window.deadlineMs - correctedUtcEpochMs();
                            if (remaining <= 0) {
                                consumeOperatorFt8LateRequest();
                                abortLegacyBridgeTxRequest(QStringLiteral("late-ptt-start"));
                                emit statusMessage(tr("TX skipped because the frame no longer fits this slot."));
                                return;
                            }
                            feedbackTimeoutMs = static_cast<int>(qMin<qint64>(remaining, window.periodMs));
                        }
                        consumeOperatorFt8LateRequest();
                        beginLegacyPttTransition(QStringLiteral("legacy-ptt-on"),
                                                 confirmationMode,
                                                 startConfirmedBridgeAudio,
                                                 feedbackTimeoutMs);

                        auto dispatchPttOn = [this, window, mode, confirmationMode]() {
                            QElapsedTimer pttTimer;
                            pttTimer.start();
                            QElapsedTimer syncTimer;
                            syncTimer.start();
                            syncActiveCatTxSplitFrequency(QStringLiteral("legacy-ptt-on"));
                            qint64 const syncMs = syncTimer.elapsed();
                            double const txDialHz = catSplitTxPttDialFrequencyHz();
                            if (!m_txRequested || !m_pttPending) return;
                            if (mode != m_mode || !window.allows(correctedUtcEpochMs())) {
                                failLegacyPttTransition(tr("PTT arrived too late for this slot."), false);
                                return;
                            }
                            QElapsedTimer catTimer;
                            catTimer.start();
                            m_pttOnDispatched = true;
                            qint64 const catNow = correctedUtcEpochMs();
                            int const onRemaining = window.alignedFt8 && window.periodMs > 0
                                ? static_cast<int>(qBound(qint64{0}, window.slotStartMs + window.deadlineMs - catNow, qint64{window.periodMs})) : -1;
                            qint64 const watchdogOffsetMs = qMin<qint64>(window.periodMs,
                                txSyncLeadInMsForMode(mode) + estimatedSyncPayloadMs(mode) + 350);
                            int const offRemaining = onRemaining >= 0
                                ? static_cast<int>(qBound(qint64{0}, window.slotStartMs + watchdogOffsetMs - catNow, qint64{window.periodMs})) : -1;
                            if (onRemaining == 0) {
                                m_pttOnDispatched = false;
                                failLegacyPttTransition(tr("PTT arrived too late for this slot."), false);
                                return;
                            }
                            if (onRemaining >= 0
                                && (activeCatUsesVoxPtt(this, m_hamlibCat, m_catBackend, m_omniRigCat)
                                    || catSuppressedByEnvironment())) {
                                m_pttOnDispatched = false;
                                failLegacyPttTransition(tr("Late TX requires a supported CAT backend."), false);
                                return;
                            }
                            bool const asyncPtt = onRemaining >= 0
                                ? decodiumBridgeSharedCatSetTxPttAsyncWithDeadline(
                                      this, m_hamlibCat, m_catBackend, true, txDialHz,
                                      m_omniRigCat, m_legacyBackend, onRemaining, offRemaining)
                                : activeCatSetTxPttAsync(this, m_hamlibCat, m_catBackend,
                                                         true, txDialHz, m_omniRigCat, m_legacyBackend);
                            if (!asyncPtt && onRemaining >= 0) {
                                m_pttOnDispatched = false;
                                failLegacyPttTransition(tr("Late TX requires a supported CAT backend."), false);
                                return;
                            }
                            if (!asyncPtt) {
                                activeCatSetTxPtt(this, m_hamlibCat, m_catBackend,
                                                  true, txDialHz,
                                                  m_omniRigCat, m_legacyBackend);
                            } else if (window.periodMs
                                       && confirmationMode == decodium::tx::PttConfirmationMode::RigFeedback) {
                                // A last-second reply may have missed the RX preparation
                                // interval. Use CAT wait time only for the payload. Never
                                // start CoreAudio or pump PCM from this callback.
                                auto const serial = m_pttTransitionSerial;
                                QTimer::singleShot(0, this, [this, serial, mode, window] {
                                    if (serial != m_pttTransitionSerial || !m_pttPending || !m_txRequested
                                        || m_pttConfirmed || !m_pttOnDispatched || m_shuttingDown
                                        || m_mode != mode || !window.allows(correctedUtcEpochMs() + 100)
                                        || !m_txEnabled || m_transmitting || m_tuning || m_decoPortUseRemote
                                        || m_telemetryTxActive || m_cwTxActive || m_ft2LinkTxActive
                                        || multiStreamActive() || !shouldUseBridgeAudioForLegacyDigitalTx()
                                        || m_legacyBackend->decoderBusy() || !m_decodeStartMsBySerial.isEmpty()
                                        || m_asyncDecodePending || !m_audioDeviceCacheValid || m_audioDeviceCacheDirty)
                                        return;
                                    QString const msg = buildCurrentTxMessage().trimmed();
                                    if (msg.isEmpty()) return;
                                    int const hz = effectiveTxAudioFrequencyHz();
                                    if (!m_txAudioCache.pcm.isEmpty() && m_txAudioCache.mode == mode
                                        && m_txAudioCache.message == msg && m_txAudioCache.txAudioFrequency == hz
                                        && m_txAudioCache.outputChannel == m_audioOutputChannel
                                        && m_cachedTxOutputDeviceValid) return;
                                    bool const prepared = ensureTxAudioPrepared(
                                        msg, hz, true, nullptr, nullptr, nullptr, nullptr, nullptr);
                                    txTimelineLog(QStringLiteral("[TX-TL] legacy_pending_pcm serial=%1 ready=%2")
                                                      .arg(serial).arg(int(prepared)));
                                });
                            }
                            txTimelineLog(QStringLiteral("[TX-TL] legacy_ptt_dispatch on=1 total_ms=%1 sync_ms=%2 cat_ms=%3 backend=%4 method=%5 txDialHz=%6 async=%7")
                                              .arg(pttTimer.elapsed())
                                              .arg(syncMs)
                                              .arg(catTimer.elapsed())
                                              .arg(m_catBackend, activePttMethod())
                                              .arg(txDialHz, 0, 'f', 0)
                                              .arg(asyncPtt ? 1 : 0));
                        };

                        if (audioOnly) {
                            bridgeLog(voxPtt
                                ? QStringLiteral("legacyPttRequested: VOX path, confirmation follows audio dispatch")
                                : QStringLiteral("legacyPttRequested: CAT disabled, bridge audio-only TX"));
                            return;
                        }
                        if (canPtt) {
                            dispatchPttOn();
                            return;
                        }

                        // Do not reconnect a serial/CAT backend from the TX
                        // path. The feedback timer will cancel this attempt.
                        // Normal CAT recovery remains
                        // independent and cannot stall the scene graph.
                        bridgeLog(QStringLiteral("legacyPttRequested: CAT PTT unavailable; waiting for asynchronous timeout"));
                        return;
                    }

                    if (!enabled) {
                        cancelPendingLegacyBridgeAudioStart(QStringLiteral("legacy-ptt-off"));
                    }
                    if (!enabled && m_bridgeAudioLegacyTxActive) {
                        qint64 const nowMs = QDateTime::currentMSecsSinceEpoch();
                        if (m_txPlaybackHoldUntilMs > nowMs || m_txAudioRestartPending) {
                            bridgeLog(QStringLiteral("legacyPttRequested: ignored early legacy PTT off while bridge audio is playing hold_ms=%1 restart_pending=%2")
                                          .arg(qMax<qint64>(0, m_txPlaybackHoldUntilMs - nowMs))
                                          .arg(m_txAudioRestartPending ? 1 : 0));
                            return;
                        }
                        stopBridgeAudioForLegacyDigitalTx(QStringLiteral("legacy-ptt-off"));
                    }
                    if (enabled && shouldUseBridgeAudioForLegacyDigitalTx()
                        && !preflightLegacyBridgeTxBeforePtt(QStringLiteral("legacy-ptt-on"))) {
                        abortLegacyBridgeTxRequest(QStringLiteral("legacy-ptt-on-preflight"));
                        return;
                    }
#endif
                    if (activeCatCanPtt(this, m_hamlibCat, m_catBackend, m_omniRigCat, m_legacyBackend)) {
                        QElapsedTimer pttTimer;
                        pttTimer.start();
                        double txDialHz = 0.0;
                        qint64 syncMs = 0;
                        if (enabled) {
                            QElapsedTimer syncTimer;
                            syncTimer.start();
                            syncActiveCatTxSplitFrequency(QStringLiteral("legacy-ptt-on"));
                            syncMs = syncTimer.elapsed();
                            txDialHz = catSplitTxPttDialFrequencyHz();
                        }
                        QElapsedTimer catTimer;
                        catTimer.start();
                        bool const useAsyncPtt =
                            enabled && shouldUseBridgeAudioForLegacyDigitalTx();
                        bool const asyncPtt = useAsyncPtt
                            && activeCatSetTxPttAsync(this, m_hamlibCat, m_catBackend,
                                                      enabled, txDialHz, m_omniRigCat, m_legacyBackend);
                        if (!asyncPtt) {
                            activeCatSetTxPtt(this, m_hamlibCat, m_catBackend,
                                              enabled, txDialHz, m_omniRigCat, m_legacyBackend);
                        }
                        qint64 const catMs = catTimer.elapsed();
                        int const audioDelayMs = asyncPtt ? kLegacyBridgeAudioAfterAsyncPttDelayMs : 0;
                        txTimelineLog(QStringLiteral("[TX-TL] legacy_ptt reason=legacy-ptt-on on=%1 total_ms=%2 sync_ms=%3 cat_ms=%4 backend=%5 txDialHz=%6 async=%7 audio_delay_ms=%8")
                                      .arg(enabled ? 1 : 0)
                                      .arg(pttTimer.elapsed())
                                      .arg(syncMs)
                                      .arg(catMs)
                                      .arg(m_catBackend)
                                      .arg(txDialHz, 0, 'f', 0)
                                      .arg(asyncPtt ? 1 : 0)
                                      .arg(audioDelayMs));
#if defined(Q_OS_MAC)
                        if (enabled && shouldUseBridgeAudioForLegacyDigitalTx()) {
                            quint64 const audioStartSerial =
                                armPendingLegacyBridgeAudioStart(QStringLiteral("legacy-ptt-on"));
                            QTimer::singleShot(audioDelayMs, this, [this, audioStartSerial]() {
                                if (!consumePendingLegacyBridgeAudioStart(audioStartSerial,
                                                                          QStringLiteral("legacy-ptt-on"))) {
                                    return;
                                }
                                syncLegacyBackendState();
                                if (!startBridgeAudioForLegacyDigitalTx(QStringLiteral("legacy-ptt-on"))) {
                                    bridgeLog(QStringLiteral("legacyPttRequested: bridge TX audio failed, stopping legacy TX"));
                                    abortLegacyBridgeTxRequest(QStringLiteral("legacy-ptt-on-audio-failed"));
                                }
                            });
                        }
#endif
                    } else {
#if defined(Q_OS_MAC)
                        if (enabled
                            && shouldUseBridgeAudioForLegacyDigitalTx()
                            && catSuppressedByEnvironment()) {
                            bridgeLog(QStringLiteral("legacyPttRequested: CAT disabled, starting bridge audio without CAT PTT"));
                            if (!preflightLegacyBridgeTxBeforePtt(QStringLiteral("legacy-ptt-audio-only"))) {
                                abortLegacyBridgeTxRequest(QStringLiteral("legacy-ptt-audio-only-preflight"));
                                return;
                            }
                            quint64 const audioStartSerial =
                                armPendingLegacyBridgeAudioStart(QStringLiteral("legacy-ptt-audio-only"));
                            QTimer::singleShot(0, this, [this, audioStartSerial]() {
                                if (!consumePendingLegacyBridgeAudioStart(audioStartSerial,
                                                                          QStringLiteral("legacy-ptt-audio-only"))) {
                                    return;
                                }
                                syncLegacyBackendState();
                                if (!startBridgeAudioForLegacyDigitalTx(QStringLiteral("legacy-ptt-audio-only"))) {
                                    bridgeLog(QStringLiteral("legacyPttRequested: audio-only bridge TX failed, stopping legacy TX"));
                                    abortLegacyBridgeTxRequest(QStringLiteral("legacy-ptt-audio-only-failed"));
                                }
                            });
                            return;
                        }
#endif
                        bridgeLog(QStringLiteral("legacyPttRequested: active CAT unavailable, retrying connection"));
#if defined(Q_OS_MAC)
                        // Never reconnect CAT from the TX callback on macOS.
                        // The reconnect can serialize with the audio/render
                        // path and freeze the panadapter after the PTT
                        // confirmation timeout.  CAT recovery is already
                        // handled by the backend's normal reconnect path.
                        bridgeLog(QStringLiteral("legacyPttRequested: CAT unavailable; macOS TX path will not reconnect"));
                        return;
#else
                        if (enabled) {
                            retryRigConnection();
                            QTimer::singleShot(700, this, [this]() {
                                if (m_shuttingDown || !m_legacyBackend || !m_legacyBackend->transmitting()) {
                                    return;
                                }
                                if (activeCatCanPtt(this, m_hamlibCat, m_catBackend, m_omniRigCat, m_legacyBackend)) {
                                    bridgeLog(QStringLiteral("legacyPttRequested: applying delayed PTT after CAT reconnect"));
#if defined(Q_OS_MAC)
                                    if (shouldUseBridgeAudioForLegacyDigitalTx()
                                        && !preflightLegacyBridgeTxBeforePtt(QStringLiteral("legacy-ptt-delayed"))) {
                                        abortLegacyBridgeTxRequest(QStringLiteral("legacy-ptt-delayed-preflight"));
                                        return;
                                    }
#endif
                                    QElapsedTimer pttTimer;
                                    pttTimer.start();
                                    QElapsedTimer syncTimer;
                                    syncTimer.start();
                                    syncActiveCatTxSplitFrequency(QStringLiteral("legacy-ptt-delayed"));
                                    qint64 const syncMs = syncTimer.elapsed();
                                    double const txDialHz = catSplitTxPttDialFrequencyHz();
                                    QElapsedTimer catTimer;
                                    catTimer.start();
                                    bool const useAsyncPtt = shouldUseBridgeAudioForLegacyDigitalTx();
                                    bool const asyncPtt = useAsyncPtt
                                        && activeCatSetTxPttAsync(this, m_hamlibCat, m_catBackend,
                                                                  true, txDialHz,
                                                                  m_omniRigCat, m_legacyBackend);
                                    if (!asyncPtt) {
                                        activeCatSetTxPtt(this, m_hamlibCat, m_catBackend,
                                                          true, txDialHz,
                                                          m_omniRigCat, m_legacyBackend);
                                    }
                                    qint64 const catMs = catTimer.elapsed();
                                    int const audioDelayMs = asyncPtt ? kLegacyBridgeAudioAfterAsyncPttDelayMs : 0;
                                    txTimelineLog(QStringLiteral("[TX-TL] legacy_ptt reason=legacy-ptt-delayed on=1 total_ms=%1 sync_ms=%2 cat_ms=%3 backend=%4 txDialHz=%5 async=%6 audio_delay_ms=%7")
                                                  .arg(pttTimer.elapsed())
                                                  .arg(syncMs)
                                                  .arg(catMs)
                                                  .arg(m_catBackend)
                                                  .arg(txDialHz, 0, 'f', 0)
                                                  .arg(asyncPtt ? 1 : 0)
                                                  .arg(audioDelayMs));
#if defined(Q_OS_MAC)
                                    if (shouldUseBridgeAudioForLegacyDigitalTx()) {
                                        quint64 const audioStartSerial =
                                            armPendingLegacyBridgeAudioStart(QStringLiteral("legacy-ptt-delayed"));
                                        QTimer::singleShot(audioDelayMs, this, [this, audioStartSerial]() {
                                            if (!consumePendingLegacyBridgeAudioStart(audioStartSerial,
                                                                                      QStringLiteral("legacy-ptt-delayed"))) {
                                                return;
                                            }
                                            syncLegacyBackendState();
                                            if (!startBridgeAudioForLegacyDigitalTx(QStringLiteral("legacy-ptt-delayed"))) {
                                                bridgeLog(QStringLiteral("legacyPttRequested: delayed bridge TX audio failed, stopping legacy TX"));
                                                abortLegacyBridgeTxRequest(QStringLiteral("legacy-ptt-delayed-audio-failed"));
                                            }
                                        });
                                    }
#endif
                                } else {
                                    bridgeLog(QStringLiteral("legacyPttRequested ignored: no active CAT PTT backend after retry"));
                                }
                            });
                        }
#endif
                    }
                    if (!enabled && usingLegacyBackendForTx() && !useModernSpectrumFeedWithLegacy()) {
                        QTimer::singleShot(0, this, [this]() {
                            resumeRxAudioAfterTx(QStringLiteral("legacy-ptt-off"));
                            scheduleLegacyPcmSpectrumRearm(QStringLiteral("legacy-ptt-off"));
                        });
                    }
                });

        bridgeLog(legacyTxBackendRequested()
                      ? QStringLiteral("Legacy backend enabled for TX/Tune and special operation control")
                      : QStringLiteral("Legacy backend enabled for shared Setup/Time Sync UI"));

        m_legacyBackend->setRigControlEnabled(
            embeddedLegacyRigControlEnabledForBackend(m_catBackend, legacyTxBackendRequested()));
        if (QObject* cat = catManagerObj()) {
            syncCatSplitModeToLegacy(cat->property("splitMode").toString(),
                                     QStringLiteral("legacy-backend-init"));
        }

        // All'avvio manteniamo il device/channel audio salvato nel bridge, invece di
        // lasciare che il backend legacy riparta dal default di sistema.
        if (!m_audioInputDevice.isEmpty()) {
            m_legacyBackend->setAudioInputDeviceName(m_audioInputDevice);
        }
        if (!m_audioOutputDevice.isEmpty()) {
            m_legacyBackend->setAudioOutputDeviceName(m_audioOutputDevice);
        }
        m_legacyBackend->setAudioInputChannel(qBound(0, m_audioInputChannel, 3));
        m_legacyBackend->setAudioOutputChannel(qBound(0, m_audioOutputChannel, 3));
        m_legacyBackend->setDecodeDepthBits(legacyCompatibleDecodeDepthBits());
        m_legacyBackend->setCqOnly(false);
        bridgeLog(QStringLiteral("Legacy backend audio restored: inDev=%1 inChan=%2 outDev=%3 outChan=%4")
                      .arg(m_audioInputDevice,
                           QString::number(m_audioInputChannel),
                           m_audioOutputDevice,
                           QString::number(m_audioOutputChannel)));

        m_legacyBackend->setFt2DecodeEnabled(m_mode == QStringLiteral("FT2"));
        syncLegacyBackendDialogState();

        // Decodium3 espone un sender WSJT-X UDP quando e' il backend TX attivo.
        // Se il bridge moderno resta responsabile del QSO, il suo MessageClient
        // deve restare vivo per inoltrare LoggedADIF/QSOLogged ai log esterni.
        initUdpMessageClient();

        if (usingLegacyBackendForRx() && m_monitoring && !m_transmitting && !m_tuning) {
            migrateActiveMonitoringToLegacyBackend();
        }
    }

    m_legacyBackend->setRigControlEnabled(
        embeddedLegacyRigControlEnabledForBackend(m_catBackend, legacyTxBackendRequested()));
    {
        QMutexLocker locker(&m_ft8MicroStallGuardMutex);
        m_legacyBackend->setFt8DeepThreadPenalty(m_ft8MicroStallGuard.active());
    }
    scheduleLegacyStateRefreshBurst();
#if DECODIUM_HAS_SSTV
    refreshSstvProducerTaps();
#endif

    return true;
}

#undef embeddedLegacyRigControlEnabledForBackend
#undef activeCatCanPtt
#undef activeCatUsesVoxPtt
#undef activeCatSetTxPtt
#undef activeCatSetTxPttAsync
#undef catSuppressedByEnvironment
#undef txTimelineLog
#undef bridgeLog

#define bridgeLog decodiumBridgeAudioLevelLog
void DecodiumBridge::initialiseMacLegacyStartup()
{
#if defined(Q_OS_MAC)
    auto const envFlagEnabled = [](const char* name) {
        if (!qEnvironmentVariableIsSet(name)) {
            return false;
        }
        QByteArray const value = qgetenv(name).trimmed().toLower();
        return value.isEmpty()
            || value == "1"
            || value == "true"
            || value == "yes"
            || value == "on";
    };
    bool const legacyTxOverride = envFlagEnabled("DECODIUM_MAC_LEGACY_TX_BACKEND");
    bool const forceStandaloneUdp = envFlagEnabled("DECODIUM_FORCE_STANDALONE_UDP");

    if (forceStandaloneUdp) {
        m_useLegacyTxBackend = false;
        bridgeLog(QStringLiteral("Legacy TX backend disabled by DECODIUM_FORCE_STANDALONE_UDP"));
    } else {
        m_useLegacyTxBackend = true;
        bridgeLog(legacyTxOverride
                  ? QStringLiteral("Legacy TX backend enabled by DECODIUM_MAC_LEGACY_TX_BACKEND")
                  : QStringLiteral("Legacy TX backend enabled by macOS default"));
        // The timer starts during construction, before the QML event loop.
        // If startup itself takes longer than three seconds, its callback can
        // otherwise construct the legacy window ahead of the main QML window.
        const auto initializeLegacy = [this]() {
            if (m_shuttingDown || !m_useLegacyTxBackend) {
                return;
            }
            if (!ensureLegacyBackendAvailable()) {
                m_useLegacyTxBackend = false;
                bridgeLog(QStringLiteral("Legacy RX backend unavailable: enabling the modern decoder fallback"));
                if (m_mainQmlReady || m_startupServicesStarted) {
                    ensureDecodeWorkerForMode(m_mode);
                }
            }
        };
        QTimer::singleShot(3000, this, [this, initializeLegacy]() {
            if (m_shuttingDown) {
                return;
            }
            if (m_mainQmlReady) {
                initializeLegacy();
                return;
            }
            connect(this, &DecodiumBridge::mainQmlReadyForNativeWindowing, this,
                    [this, initializeLegacy]() {
                        QTimer::singleShot(500, this, initializeLegacy);
                    }, Qt::SingleShotConnection);
        });
    }
#endif
    // Su Windows/Linux NON creare il legacy backend all'avvio — viene creato lazy
    // quando l'utente apre Settings/Setup (ensureLegacyBackendAvailable)

}
#undef bridgeLog
