#pragma once

#include <cstdint>
#include <cstdlib>

namespace decodium::ft8 {

struct LiveBudget
{
    static constexpr int dispatchMarginMs = 250;
    static constexpr int embeddedDeepMinimumMs = 2400;

    static int deepMinimumMs()
    {
        static int const minimum = [] {
            char const* raw = std::getenv("DECODIUM_FT8_DEEP_MIN_BUDGET");
            int const value = raw ? std::atoi(raw) : 0;
            return (value > 0 && value <= 20000) ? value : 2500;
        }();
        return minimum;
    }

    // Both passes share the same deadline. Leave time to return the first
    // results to the UI and dispatch the second pass. Zero keeps the normal
    // first pass if there isn't enough time for two useful passes.
    static constexpr int fastLimitMs(int availableMs, int deepMinimum)
    {
        constexpr int minFastMs = 2400;
        int const limit = availableMs - deepMinimum - dispatchMarginMs;
        return limit >= minFastMs ? limit : 0;
    }

    // The last full block can arrive just before the UTC boundary. Anchor
    // the deadline to the recording even if delivery spans midnight or a
    // queued callback returns a whole period late.
    static constexpr int embeddedRemainingMs(std::int64_t slot, std::int64_t nowMs)
    {
        constexpr int periodMs = 15000;
        constexpr int overrunMs = 6000;
        if (slot < 0 || slot > nowMs / periodMs) return 0;
        auto const elapsed = nowMs - (slot + 1) * periodMs;
        if (elapsed < -1500 || elapsed >= overrunMs - dispatchMarginMs) return 0;
        return overrunMs - dispatchMarginMs - static_cast<int>(elapsed);
    }
};

} // namespace decodium::ft8
