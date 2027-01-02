#include "src/bridge/StreamingAudioHistory.h"
#include <QVector>
#include <QtGlobal>
#include <algorithm>
#include <cstdio>

// Model the producer and the waterfall's actual newest-WF_RING_SIZE policy.
// A delayed tick cannot display older data in either implementation.
int main()
{
    constexpr int ringSize = 16384;
    constexpr int total = 12000 * 3600;
    QVector<short> baseline, candidate;
    int oldPosition = 0, newPosition = 0;
    quint32 random = 0x7f4a7c15u;
    int produced = 0, ticks = 0, maxContinuousSize = 0;
    int slottedSamples = 0, checkedTransitions = 0;
    bool previousContinuous = true;
    while (produced < total) {
        random = random * 1664525u + 1013904223u;
        int const n = qMin(1 + int(random % 2048), total - produced);
        QVector<short> block(n);
        for (int i = 0; i < n; ++i)
            block[i] = short((quint32(produced + i) * 40503u + 19u) & 0xffffu);
        baseline += block;
        candidate += block;
        // Several realistic transitions into and out of a slotted mode.
        bool const continuous = (produced / (12000 * 90)) % 5 != 3;
        if (continuous && !previousContinuous) {
            if (candidate.size() < slottedSamples || baseline.size() < slottedSamples
                || !std::equal(baseline.cend() - n - slottedSamples, baseline.cend() - n,
                               candidate.cend() - n - slottedSamples)) {
                std::fprintf(stderr, "slotted samples changed across transition\n");
                return 2;
            }
            ++checkedTransitions;
            slottedSamples = 0;
        }
        if (!continuous) slottedSamples += n;
        previousContinuous = continuous;
        trimDirectStreamingHistory(candidate, newPosition, continuous);
        if (continuous) maxContinuousSize = qMax(maxContinuousSize, int(candidate.size()));
        produced += n;
        // Alternating normal ticks with long periods hidden or stalled.
        bool const hidden = (produced / (12000 * 47)) % 3 == 1;
        if (!hidden && random % 7 == 0) {
            int const oldCount = qMin(int(baseline.size()) - oldPosition, ringSize);
            int const newCount = qMin(int(candidate.size()) - newPosition, ringSize);
            if (oldCount != newCount || !std::equal(baseline.cend() - oldCount,
                                                     baseline.cend(), candidate.cend() - newCount)) {
                std::fprintf(stderr, "mismatch at %d: %d != %d\n", produced, oldCount, newCount);
                return 1;
            }
            oldPosition = baseline.size();
            newPosition = candidate.size();
            ++ticks;
        }
    }
    if (checkedTransitions == 0) return 3;
    std::printf("samples=%d ticks=%d transitions=%d max_continuous=%d candidate_final=%lld baseline_final=%lld\n",
                produced, ticks, checkedTransitions, maxContinuousSize, (long long)candidate.size(), (long long)baseline.size());
}
