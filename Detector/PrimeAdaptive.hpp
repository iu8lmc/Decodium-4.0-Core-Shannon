#include "PrimeProfile.hpp"
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

namespace prime_adaptive {
inline bool enabled ()
{
  auto flag = prime_profile::option("DECODIUM_PRIME_V25");
  return flag && flag[0] == '1' && !flag[1];
}

// Remove the strongest tone before estimating interference. Normalize
// against the median symbol and never increase confidence on quiet bins.
template<int N, int T, class Power>
std::array<float,N> weights (Power power)
{
  std::array<float,N> noise {};
  for (int s = 0; s < N; ++s)
    {
      float sum = 0, peak = 0;
      for (int t = 0; t < T; ++t)
        {
          float p = power (s*T+t);
          sum += p;
          peak = std::max (peak, p);
        }
      if (!std::isfinite (sum)) return {};
      noise[s] = sum - peak;
    }
  auto sorted = noise;
  std::nth_element (sorted.begin (), sorted.begin () + N/2, sorted.end ());
  float threshold = std::max (1.e-12f, 1.5f * sorted[N/2]);
  for (float& n : noise) n = std::max (0.25f, threshold / std::max (threshold, n));
  return noise;
}
}
