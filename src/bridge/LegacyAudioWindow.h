#pragma once

#include "DecodiumBridgeTxPolicy.h"
#include "PttTransitionPolicy.h"

bool decodiumBridgeTruthyEnvironmentFlag(const char*);

namespace decodium::tx {

enum class LegacyClockBoundary { SameSlot, Retry, Skip };

// The embedded scheduler uses system UTC while the bridge applies the NTP
// offset. Never dispatch into different slots. Wait for corrected UTC to
// enter the scheduler's slot when it is still in the preceding one.
inline LegacyClockBoundary legacyClockBoundary(qint64 rawMs, qint64 correctedMs, int period)
{
    if (period <= 0 || rawMs < 0 || correctedMs < 0) return LegacyClockBoundary::Skip;
    qint64 const rawSlot = rawMs - rawMs % period;
    qint64 const correctedSlot = correctedMs - correctedMs % period;
    if (rawSlot == correctedSlot) return LegacyClockBoundary::SameSlot;
    if (correctedSlot + period == rawSlot && correctedMs < rawSlot)
        return LegacyClockBoundary::Retry;
    return LegacyClockBoundary::Skip;
}

inline LegacyFrameWindow legacyAudioWindow(const QString& mode, qint64 nowMs, int period,
                                           bool monitoring, bool sync, bool asyncEnabled,
                                           bool conservative, bool elastic, bool immediate,
                                           bool singleStream = true)
{
    if (!monitoring || elastic || decodiumBridgeTruthyEnvironmentFlag("DECODIUM_LAB_FORCE_TX_IMMEDIATE"))
        return {};
    bool const ft2 = mode == QStringLiteral("FT2");
    bool const asyncFt2 = ft2 && asyncEnabled && conservative;
    if (!asyncFt2 && (!sync || (!ft2 && mode != QStringLiteral("FT8") && mode != QStringLiteral("FT4"))))
        return {};
    // The sequencer has already selected the TX period. A delayed PTT or
    // device open must resume at the same sample as a timely FT8 start.
    // Keep the original slot even when confirmation crosses its boundary.
    if (mode == QStringLiteral("FT8") && period == 15000 && singleStream)
        return LegacyFrameWindow::forAlignedFrame(nowMs, period,
            decodiumBridgeTxSyncLeadInMsForMode(mode), estimatedSyncPayloadMs(mode));
    // Paths that require a whole frame still need room for the audio tail.
    int const normal = latestD3CompatibleSyncTxStartMs(mode, period, false);
    bool const lateClick = immediate && period > 0 && nowMs % period >= normal;
    int const deadline = asyncFt2 ? latestFt2AsyncTxStartMs(period, true)
                                  : latestD3CompatibleSyncTxStartMs(mode, period, lateClick);
    return LegacyFrameWindow::forRequest(nowMs, period, deadline, estimatedSyncPayloadMs(mode));
}

} // namespace decodium::tx
