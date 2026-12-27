#pragma once
#include <atomic>
#include <cstdlib>
#include <string>

namespace prime_profile {
// Keep command-line experiments intact until the operator selects a profile.
// DSP threads never have to mutate the process environment.
enum Mode : int { External, Standard, Advanced };
inline std::atomic<int> mode {External};
inline std::string lensLog, sicLog; // initialized before the bridge starts

inline const char* option(const char* key, const char* advanced = "1")
{
    switch (mode.load()) {
    case Advanced: return advanced && *advanced ? advanced : nullptr;
    case Standard: return nullptr;
    default: return std::getenv(key);
    }
}
inline bool flag(const char* key)
{
    auto value = option(key);
    return value && value[0] == '1' && !value[1];
}
}
