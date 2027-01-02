#pragma once
#include <cstdint>

namespace decodium::ft2 {
// Allow an identical retry after two 3750 ms slots, with timing margin.
constexpr int dedupeSeconds = 5;

constexpr int searchRadiusHz(int pass)
{
    return pass % 4 == 0 ? 0 : (pass % 4 == 2 ? 350 : 150);
}

constexpr bool withinWindow(std::int64_t nowMs, std::int64_t lastMs, int intervalMs)
{
    // A backwards UTC correction invalidates the previous dispatch timestamp.
    return intervalMs > 0 && lastMs > 0 && nowMs >= lastMs
        && nowMs - lastMs < intervalMs;
}
}
