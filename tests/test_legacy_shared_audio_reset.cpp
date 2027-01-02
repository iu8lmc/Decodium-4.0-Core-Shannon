#include "Detector/LegacyDspIoHelpers.hpp"
#include "Detector/LegacyAudioTail.hpp"
#include "src/core/commons.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <thread>

namespace {
using decodium::legacy::LegacyAudioTail;
constexpr int slotStart = 3456;

bool compareSequence()
{
    auto base = std::make_unique<dec_data_t>();
    auto tracked = std::make_unique<dec_data_t>();
    LegacyAudioTail tail(*tracked);
    auto put = [&](int start, int end) {
        auto const write = tail.writingThrough(end);
        for (int i = start; i < end; ++i)
            tracked->d2[i] = base->d2[i] = short(1 + i % 30001);
    };
    auto compare = [&](int start, int expectedEnd) {
        std::fill(base->d2 + start, base->d2 + LegacyAudioTail::capacity, 0);
        int const cleared = tail.clearFrom(*tracked, start);
        return cleared == expectedEnd - start
            && std::memcmp(base->d2, tracked->d2, sizeof(base->d2)) == 0;
    };
    // Unknown initial extent. Preserve the prefix and clear even the far end.
    constexpr int last = LegacyAudioTail::capacity - 1;
    base->d2[last] = tracked->d2[last] = 123;
    put(0, slotStart);
    if (!compare(slotStart, LegacyAudioTail::capacity)) return false;
    for (int seconds : {15, 15, 60, 300, 1800, 15}) {
        int const end = seconds * RX_SAMPLE_RATE;
        put(slotStart, end);
        // The producer has wrapped before the spectrum thread processed the
        // remainder. A lower write cursor must not hide the old high water.
        put(0, slotStart);
        if (!compare(slotStart, end)) return false;
    }
    // A reference-filter output may extend past the last delivered frame.
    tracked->d2[8540] = base->d2[8540] = 456;
    tail.noteSpectrumWrite(8541);
    if (!compare(2048, 8541)) return false;
    // Never use a tracker's watermark for a different object.
    base->d2[last] = 321;
    if (tail.clearFrom(*base, slotStart) != LegacyAudioTail::capacity - slotStart
        || base->d2[last] != 0) return false;
    if (!compare(slotStart, slotStart)) return false;
    // A write can start and finish either side of the reset. A second reset
    // must clear it in both cases, even if the first one was concurrent.
    std::atomic<bool> start {false};
    std::thread producer([&] {
        while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
        for (int i = 0; i < 5000; ++i) {
            int const end = 8192 + (i * 193) % 210000;
            auto const write = tail.writingThrough(end);
            tracked->d2[end - 1] = 111;
        }
    });
    start.store(true, std::memory_order_release);
    for (int i = 0; i < 500; ++i) tail.clearFrom(*tracked, slotStart);
    producer.join();
    tail.clearFrom(*tracked, slotStart);
    return std::memcmp(base->d2, tracked->d2, sizeof(base->d2)) == 0;
}
}

int main()
{
    auto data = std::make_unique<dec_data_t>();
    std::array<float, NSMAX> spectrum {};
    float level = 0, binWidth = 0, peak = 0;
    int halfSymbols = 0, points = 0;
    auto update = [&](int k, LegacyAudioTail* tail = nullptr) {
        decodium::legacy::symspec_update(data.get(), k, 6912, 0, false, 0,
                                          &level, spectrum.data(), &binWidth,
                                          &halfSymbols, &points, &peak, tail);
    };
    // A long recording or another producer can leave data beyond the last
    // spectrum position. A later live reset must remove that data too.
    update(6912);
    constexpr int distant = NTMAX * RX_SAMPLE_RATE - 17;
    data->d2[100] = 123;
    data->d2[3456] = 456;
    data->d2[distant] = 789;
    update(3456);
    if (data->d2[100] != 123 || data->d2[3456] != 0 || data->d2[distant] != 0) {
        std::fprintf(stderr, "live reset did not preserve the exact zeroing boundary\n");
        return 1;
    }
    update(6912);
    data->params.ndiskdat = true;
    data->d2[3456] = 456;
    data->d2[distant] = 789;
    update(3456);
    if (data->d2[3456] != 456 || data->d2[distant] != 789) {
        std::fprintf(stderr, "disk data was cleared during reset\n");
        return 2;
    }
    // A disk recording can populate the distant tail. Switching back to live
    // must clear it on the next new sequence, even if the previous live
    // sequence used only a short window.
    update(6912);
    data->params.ndiskdat = false;
    data->d2[3456] = 234;
    data->d2[distant] = 567;
    update(3456);
    if (data->d2[3456] != 0 || data->d2[distant] != 0) {
        std::fprintf(stderr, "disk-to-live reset left stale samples\n");
        return 3;
    }
    LegacyAudioTail tail(*data);
    update(6912, &tail);
    update(3456, &tail);
    {
        auto const write = tail.writingThrough(180000);
        std::fill_n(data->d2, 180000, 321);
    }
    update(6912, &tail);
    update(3456, &tail);
    if (data->d2[3455] != 321 || data->d2[3456] || data->d2[179999]) return 4;
    // Even a short disk update without a spectrum wrap invalidates the tail.
    data->params.ndiskdat = true;
    data->d2[distant] = 987;
    update(1000, &tail);
    if (data->d2[distant] != 987) return 5;
    data->params.ndiskdat = false;
    update(6912, &tail);
    update(3456, &tail);
    if (data->d2[distant] != 0) return 6;
    if (!compareSequence()) return 7;
    std::puts("live, disk, delayed, long-mode and concurrent resets match full clearing");
}
