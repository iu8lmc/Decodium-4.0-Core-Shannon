#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace decodium::ftx
{
// Both FT2 and FT4 use four FFT bins per tone spacing. savg[0] is bin 1.
template <std::size_t N>
int four_tone_centre (float f0)
{
  constexpr float df = 12000.0f / (2 * N);
  return static_cast<int> (std::lround ((f0 + 6 * df) / df)) - 1;
}

// Match the 15-bin moving average used by getcandidates2/4.
template <std::size_t N>
float four_tone_power (std::array<float, N> const& savg, int c)
{
  float sum = 0.0f;
  for (int j = c - 7; j <= c + 7; ++j) sum += savg[j];
  return sum / 15.0f;
}

template <std::size_t N>
float four_tone_ratio (std::array<float, N> const& savg, std::array<float, N> const& sbase,
                       float f0)
{
  int const c = four_tone_centre<N> (f0);
  if (c < 7 || c + 7 >= static_cast<int> (N) || !(sbase[c] > 0.0f)) return 1.0f;
  return std::max (1.0f, four_tone_power (savg, c) / sbase[c]);
}

// Reporting only, after successful decoding. Forced/grid candidates have
// unit strength (zero excess), so measure them at the refined frequency.
template <std::size_t N>
float four_tone_report_excess (std::array<float, N> const& savg, std::array<float, N> const& sbase,
                               float f0, float excess)
{
  int const c = four_tone_centre<N> (f0);
  if (c >= 40 && c + 40 < static_cast<int> (N))
    {
      // The fitted floor can follow the signal in a narrow search. Leave
      // a guard band on either side and reject asymmetric noise estimates
      // (e.g. another station or the edge of a receiver filter).
      auto median = [&] (int side) {
        std::array<float, 25> bins;
        for (int i = 0; i < 25; ++i) bins[i] = savg[c + side * (16 + i)];
        auto const mid = bins.begin () + bins.size () / 2;
        std::nth_element (bins.begin (), mid, bins.end ());
        return *mid;
      };
      float const left = median (-1), right = median (1);
      float const noise = (left + right) * 0.5f;
      if (std::max (left, right) < 2 * std::min (left, right)
          && (sbase[c] <= 0.0f || sbase[c] > noise))
        return std::max (0.0f, four_tone_power (savg, c) / noise - 1.0f);
    }
  return excess > 0.0f ? excess : four_tone_ratio (savg, sbase, f0) - 1.0f;
}
}
