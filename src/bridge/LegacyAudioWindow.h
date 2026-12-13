#pragma once

#include "DecodiumBridgeTxPolicy.h"
#include "PttTransitionPolicy.h"

bool decodiumBridgeTruthyEnvironmentFlag(const char*);

namespace decodium::tx {

inline LegacyFrameWindow legacyAudioWindow(const QString& mode, qint64 nowMs, int period,
                                           bool monitoring, bool sync, bool asyncEnabled,
                                           bool conservative, bool elastic, bool immediate)
{
    if (!monitoring || elastic || decodiumBridgeTruthyEnvironmentFlag("DECODIUM_LAB_FORCE_TX_IMMEDIATE"))
        return {};
    bool const ft2 = mode == QStringLiteral("FT2");
    bool const asyncFt2 = ft2 && asyncEnabled && conservative;
    if (!asyncFt2 && (!sync || (!ft2 && mode != QStringLiteral("FT8") && mode != QStringLiteral("FT4"))))
        return {};
    // A relaxed manual click can arrive late. It must not extend the
    // deadline of a normally timed request if CAT subsequently stalls.
    int const normal = latestD3CompatibleSyncTxStartMs(mode, period, false);
    bool const lateClick = immediate && period > 0 && nowMs % period >= normal;
    int const deadline = asyncFt2 ? latestFt2AsyncTxStartMs(period, true)
                                  : latestD3CompatibleSyncTxStartMs(mode, period, lateClick);
    return LegacyFrameWindow::forRequest(nowMs, period, deadline, estimatedSyncPayloadMs(mode));
}

} // namespace decodium::tx
