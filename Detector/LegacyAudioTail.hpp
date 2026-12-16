#pragma once

#include "commons.h"

#include <algorithm>
#include <mutex>

namespace decodium::legacy
{
// The shared C/Fortran layout cannot store bookkeeping. This companion belongs
// to one buffer for its entire lifetime. It is independent of kin, which can
// wrap or be reset before queued spectrum callbacks see the last write.
class LegacyAudioTail
{
public:
  static constexpr int capacity = NTMAX * RX_SAMPLE_RATE;

  explicit LegacyAudioTail (dec_data_t& data) : data_ {data} {}

  // Keep the guard until the samples are committed, but never across signals.
  // Mark the whole buffer for a write of unknown extent (e.g. WAV conversion).
  [[nodiscard]] std::unique_lock<std::mutex> writingThrough (int end = capacity)
  {
    std::unique_lock<std::mutex> lock {mutex_};
    dirtyEnd_ = end < 0 || end > capacity ? capacity : std::max (dirtyEnd_, end);
    return lock;
  }

  // The spectrum thread also runs the in-place reference filter. Its writes
  // cannot overlap the reset on that same thread. Do not lock during file I/O
  // or FFT planning just to record the final extent.
  void noteSpectrumWrite (int end = capacity)
  {
    auto const guard = writingThrough (end);
  }

  // [dirtyEnd_, capacity) is known zero. First use and disk-to-live changes
  // start with no known zeroes. Always retain the prefix, even if k increased.
  int clearFrom (dec_data_t& data, int k)
  {
    std::lock_guard<std::mutex> lock {mutex_};
    int const end = &data == &data_ ? std::max (dirtyEnd_, k) : capacity;
    std::fill (data.d2 + k, data.d2 + end, 0);
    if (&data == &data_) dirtyEnd_ = k;
    return end - k;
  }

private:
  dec_data_t& data_;
  std::mutex mutex_;
  int dirtyEnd_ {capacity};
};

// Only MainWindow's global dec_data opts in. Every producer that writes its
// d2 array must record the furthest sample, including non-capture writes.
extern LegacyAudioTail mainAudioTail;
}
