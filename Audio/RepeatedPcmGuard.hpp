#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace decodium::audio {

// 12 kHz mono. A stalled USB input can keep delivering the same 250 ms of
// broadband audio with fresh quantisation noise and changing input gain.
class RepeatedPcmGuard
{
public:
    void reset() noexcept
    {
        position_ = matches_ = 0;
        energy_ = previousEnergy_ = dot_ = 0;
    }

    bool repeating() const noexcept { return matches_ == requiredMatches; }

    // Signal only the transition into a confirmed loop, regardless of how
    // the capture callbacks split the stream. Fresh audio rearms the guard.
    bool feed(const std::int16_t *samples, std::size_t count) noexcept
    {
        bool detected = false;
        for (std::size_t i = 0; i < count; ++i) {
            const double x = samples[i];
            energy_ += x * x;
            dot_ += x * block_[position_];
            block_[position_++] = samples[i];
            if (position_ != block_.size())
                continue;

            // Normalised correlation tolerates a gain change between blocks.
            constexpr double minEnergy = blockSize * 64.0 * 64.0;
            if (previousEnergy_ < minEnergy || energy_ < minEnergy || dot_ <= 0 ||
                dot_ * dot_ < 0.999999 * energy_ * previousEnergy_) {
                matches_ = 0;
            } else if (!repeating() && ++matches_ == requiredMatches) {
                if (broadband())
                    detected = true;
                else
                    matches_ = 0;
            }
            position_ = 0;
            previousEnergy_ = energy_;
            energy_ = dot_ = 0;
        }
        return detected;
    }

private:
    // CW and carriers can also repeat at exactly 250 ms. Reject blocks
    // with strong short-lag correlation, including DC and clipped tones.
    bool broadband() const noexcept
    {
        for (std::size_t lag = 1; lag <= 16; ++lag) {
            double sum = 0;
            for (std::size_t i = lag; i < blockSize; ++i)
                sum += double(block_[i]) * block_[i - lag];
            if (std::abs(sum) >= 0.5 * energy_)
                return false;
        }
        return true;
    }

    static constexpr std::size_t blockSize = 12000 / 4;
    static constexpr std::size_t requiredMatches = 11; // 12 blocks = 3 seconds
    std::array<std::int16_t, blockSize> block_ {};
    std::size_t position_ = 0, matches_ = 0;
    double energy_ = 0, previousEnergy_ = 0, dot_ = 0;
};

} // namespace decodium::audio
