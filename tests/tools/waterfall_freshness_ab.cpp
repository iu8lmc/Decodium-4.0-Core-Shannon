// Reproduce a live 12 kHz PCM tap, an RX gap, and RX resumption.
// This test uses the production ring and freshness functions without audio devices.
#include "src/bridge/WaterfallRingPosition.hpp"
#include <array>
#include <cassert>
#include <cstdint>
#include <iostream>

int main()
{
    constexpr int capacity = 16384;
    std::array<short, capacity> ring {};
    int position = 0;
    unsigned long long received = 0, published = 0;
    int oldFrames = 0, newFrames = 0, staleOld = 0, staleNew = 0;
    int resumed = 0, value = 0;
    bool firstAfterGap = false;
    for (int ms = 0; ms <= 13000; ++ms) {
        bool const inputActive = ms < 2000 || ms >= 11000;
        if (inputActive && ms % 20 == 0) {
            std::array<short, 240> batch {};
            // Include true silence and repeated values: freshness comes from
            // audio arriving, not from its amplitude or ring contents.
            if (ms < 1000 || ms >= 11000)
                for (auto& sample : batch) sample = static_cast<short>((++value % 4000) - 2000);
            decodium::appendWaterfallRing(ring.data(), capacity, position, batch.data(), batch.size());
            ++received;
        }
        if (ms % 33 != 0 || position < 512) continue;
        ++oldFrames;
        if (received == published) ++staleOld;
        if (!decodium::hasNewLegacyWaterfallPcm(received, published)) {
            continue;
        }
        published = received;
        ++newFrames;
        if (!inputActive) ++staleNew;
        if (ms >= 11000) { ++resumed; firstAfterGap = true; }
    }
    // Counters survive repeated wrap-around and elapsed time without input.
    assert(position >= capacity && position < 2 * capacity);
    assert(staleOld > 250 && staleNew == 0 && firstAfterGap && resumed > 50);
    assert(newFrames > 90 && oldFrames > newFrames);
    assert(newFrames == oldFrames - staleOld);
    // Ring may wrap to the exact same position while serial indicates new data.
    assert(decodium::hasNewLegacyWaterfallPcm(1001, 1000));
    assert(!decodium::hasNewLegacyWaterfallPcm(1001, 1001));
    std::cout << "PASS old_frames=" << oldFrames << " old_stale=" << staleOld
              << " new_frames=" << newFrames << " new_stale=" << staleNew
              << " resumed_frames=" << resumed << '\n';
}
