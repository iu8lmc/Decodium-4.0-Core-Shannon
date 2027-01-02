#pragma once

#include "Ft8AutoTxDecodeGate.h"
#include "Detector/Ft8LiveBudget.hpp"

namespace decodium::ft8 {

// All times refer to corrected UTC. Only a recording from the immediately
// preceding RX period can be analysed while sending a message.
struct RxDuringTx
{
    static constexpr int periodMs = Ft8AutoTxDecodeGate::periodMs;
    static constexpr int maxOverrunMs = 6800;
    static constexpr int dispatchMarginMs = LiveBudget::dispatchMarginMs;
    static constexpr int minThreads = 3;

    static constexpr bool previousSlot(std::int64_t slot, std::int64_t nowMs)
    {
        return slot >= 0 && nowMs / periodMs == slot + 1;
    }

    static constexpr bool canSaveWindow(std::int64_t slot, std::int64_t nowMs,
                                        int samples, int minimum)
    {
        return previousSlot(slot, nowMs) && nowMs % periodMs <= Ft8AutoTxDecodeGate::audioDeadlineMs
            && minimum > 0 && samples >= minimum;
    }

    static constexpr bool allowDeep(bool enabled, bool tuning, bool listOnly,
                                    bool subpass, int symbols, int budgetMs,
                                    std::int64_t slot, std::int64_t nowMs)
    {
        return enabled && !tuning && listOnly && !subpass && symbols == 50
            && previousSlot(slot, nowMs) && budgetMs > 0
            && nowMs % periodMs < maxOverrunMs - dispatchMarginMs;
    }
};

} // namespace decodium::ft8
