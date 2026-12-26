#pragma once

#include <array>
#include <complex>

namespace decodium::prime8 {

// Independent 200 Hz basebands for the no-subtraction retry. The correlation
// uses 2812 samples, later verification needs the rest of the 3200-point FFT.
struct Baseband {
  std::array<std::complex<float>, 3200> samples;
  int start;       // Input centre, then best sample of each timing search.
  float offset;    // Hz correction picked in the initial frequency search.
  float score;     // Refined sync, using the corrected baseband.
};

struct Batch {
  int width;
  void (*search)(Baseband* group, bool refine);
  const char* name;
};

// A null search selects the existing single-candidate path.
Batch syncBatch();

} // namespace decodium::prime8
