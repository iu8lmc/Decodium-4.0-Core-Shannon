#include "DecodiumBridge.h"
#include <QTimer>

void decodiumBridgePeriodTimerLog(const QString& message);
bool decodiumBridgeOwnsLegacyJtRxWhenCatSuppressed(QString const& mode);
bool decodiumBridgeOwnsFst4Audio(QString const& mode);

void DecodiumBridge::armPeriodTimerForCurrentMode(quint64 sessionId, const QString& reason,
                                                   bool dispatchAutoTxAtFirstBoundary)
{
    if (!m_periodTimer) {
        return;
    }

    m_periodTimer->stop();

    QString const modeSnapshot = m_mode;
    int const periodMs = effectivePeriodMsForMode(modeSnapshot);
    qint64 const msNow = correctedUtcMsecsSinceStartOfDay();
    int const msInPeriod = (periodMs > 0) ? static_cast<int>(msNow % static_cast<qint64>(periodMs)) : 0;
    int msToNext = (periodMs > 0) ? (periodMs - msInPeriod) : TIMER_MS;
    if (msToNext < TIMER_MS) {
        msToNext += periodMs;
    }

    decodiumBridgePeriodTimerLog(reason + ": UTC sync wait=" + QString::number(msToNext) +
              "ms (period=" + QString::number(periodMs) +
              "ms mode=" + modeSnapshot +
              " ntp=" + QString::number((m_ntpEnabled && m_ntpSynced) ? m_ntpOffsetMs : 0.0, 'f', 1) +
              " session=" + QString::number(sessionId) + ")");

    if (modeSnapshot == QStringLiteral("WSPR")
        || decodiumBridgeOwnsLegacyJtRxWhenCatSuppressed(modeSnapshot)
        || decodiumBridgeOwnsFst4Audio(modeSnapshot)) {
        resetRxPeriodAccumulation(true);
        m_periodTicks = 0;
        m_lastPeriodSlot = -1;
        m_bridgeOwnedJtFallbackLastSlot = -1;
        m_bridgeOwnedJtFallbackLastDispatchMs = 0;
        m_bridgeOwnedJtFallbackLastMode.clear();
        m_periodTimer->start();
        decodiumBridgePeriodTimerLog(QStringLiteral("%1: %2 period timer started immediately; next UTC boundary in %3ms (session=%4)")
                      .arg(reason)
                      .arg(modeSnapshot)
                      .arg(msToNext)
                      .arg(sessionId));
        return;
    }

    QTimer::singleShot(msToNext, this, [this, sessionId, modeSnapshot,
                                        dispatchAutoTxAtFirstBoundary]() {
        if (!m_monitoring) {
            return;
        }
        if (sessionId != m_periodTimerSessionId || m_mode != modeSnapshot) {
            decodiumBridgePeriodTimerLog("period timer start skipped: stale session/mode (wanted mode=" +
                      modeSnapshot + " session=" + QString::number(sessionId) +
                      ", current mode=" + m_mode +
                      " session=" + QString::number(m_periodTimerSessionId) + ")");
            return;
        }

        resetRxPeriodAccumulation(true);
        m_periodTimer->start();
        decodiumBridgePeriodTimerLog("period timer started at UTC boundary (mode=" + modeSnapshot +
                  " session=" + QString::number(sessionId) + ")");
        // AutoCQ can start while legacy RX owns the period timer. The aligned
        // boundary starts RX accumulation, but its first QTimer tick only
        // seeds m_lastPeriodSlot, so it cannot also dispatch the first TX.
        // Route this one opt-in startup dispatch through the normal decode
        // grace/deadline logic; all later slots remain driven by onPeriodTimer.
        if (dispatchAutoTxAtFirstBoundary && m_autoCqRepeat) {
            if (shouldDeferAutoTxUntilTimeSyncDecode(modeSnapshot)) {
                decodiumBridgePeriodTimerLog(QStringLiteral("AutoCQ first-boundary dispatch: applying time-sync decode grace (mode=%1 session=%2)")
                                                  .arg(modeSnapshot)
                                                  .arg(sessionId));
                scheduleDeferredAutoTxAfterTimeSyncDecode(modeSnapshot, sessionId);
            } else {
                // In the macOS MAM path the embedded backend may still be
                // selected for ordinary TX even though MAM owns this waveform.
                // In that case the regular period tick skips the decode grace
                // and calls the common TX dispatcher directly.
                decodiumBridgePeriodTimerLog(QStringLiteral("AutoCQ first-boundary dispatch: using regular TX scheduler (mode=%1 session=%2)")
                                                  .arg(modeSnapshot)
                                                  .arg(sessionId));
                checkAndStartPeriodicTx();
            }
        }
    });
}

