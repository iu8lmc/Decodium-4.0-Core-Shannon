#include "Audio/RepeatedPcmGuard.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <random>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); return 1; \
} } while (false)

int main()
{
    using Block = std::array<std::int16_t, 3000>;
    decodium::audio::RepeatedPcmGuard guard;
    std::minstd_rand generator(23);
    auto noise = [&] { return static_cast<int>(generator() % 24001) - 12000; };
    Block block {};
    for (int n = 0; n < 24; ++n)
        CHECK(!guard.feed(block.data(), block.size()));
    block.fill(1000);
    for (int n = 0; n < 24; ++n)
        CHECK(!guard.feed(block.data(), block.size()));

    // Exactly periodic CW, a high carrier and a clipped square wave.
    for (int hz : {700, 3000, 1000}) {
        for (std::size_t i = 0; i < block.size(); ++i) {
            double y = std::sin(6.283185307179586 * hz * i / 12000);
            block[i] = hz == 1000 ? (y >= 0 ? 32767 : -32768) : int(12000 * y);
        }
        for (int n = 0; n < 24; ++n)
            CHECK(!guard.feed(block.data(), block.size()));
    }

    for (int n = 0; n < 60; ++n) {
        std::generate(block.begin(), block.end(), noise);
        CHECK(!guard.feed(block.data(), block.size()));
    }

    // Replayed broadband noise with independent dither and gain changes.
    // 240 frames per callback splits every other 250 ms boundary.
    guard.reset();
    Block original = block;
    std::array<std::int16_t, 240> chunk;
    for (int n = 0; n < 300; ++n) {
        for (std::size_t i = 0; i < chunk.size(); ++i) {
            auto offset = n * chunk.size() + i;
            chunk[i] = original[offset % block.size()] / (1 + int((offset / block.size()) % 3))
                       + int(generator() % 3) - 1;
        }
        CHECK(guard.feed(chunk.data(), chunk.size()) == (n == 149));
        CHECK(guard.repeating() == (n >= 149));
    }

    std::generate(block.begin(), block.end(), noise);
    CHECK(!guard.feed(block.data(), block.size()));
    CHECK(!guard.repeating());
    for (int n = 1; n <= 11; ++n)
        CHECK(guard.feed(block.data(), block.size()) == (n == 11));
    guard.reset();
    CHECK(!guard.repeating());
    for (int n = 0; n < 11; ++n)
        CHECK(!guard.feed(block.data(), block.size()));
    guard.reset();
    CHECK(!guard.feed(block.data(), block.size()));
    return 0;
}
