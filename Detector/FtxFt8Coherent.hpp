#ifndef DECODIUM_FTX_FT8_COHERENT_HPP
#define DECODIUM_FTX_FT8_COHERENT_HPP

#include <array>
#include <complex>
#include <vector>

namespace decodium::ft8_coherent
{
inline constexpr std::array<int, 7> costas {3, 1, 4, 0, 6, 5, 2};

struct Peak
{
  float frequency;   // audio Hz at the middle of the frame
  float start;       // seconds from sample 0 (normal FT8 start = 0.5)
  float score;
};

struct Decode
{
  bool lens79_retry {};
  bool coolerRecovered {};
  std::array<signed char, 174> word {};
  std::array<float, 79 * 8> magnitudes {};
  float frequency {};
  float start {};
  float distance {};
  int hard_errors {};
  int sync_hits {};
};

using Cancel = bool (*) ();

// Blind search, no calls, slot history or AP bits. Input is 12 kHz mono.
std::vector<Peak> search (float const* audio, int count, int low, int high, Cancel cancel);

// 200 Hz complex baseband, mixed at the peak frequency rounded to 1/16 Hz.
bool decode (std::complex<float> const* baseband, int count, Peak const& peak,
             Decode& result, Cancel cancel);

using Spectra = std::array<std::complex<float>, 79 * 8>;
bool decodeAdaptive (Spectra const& current, Decode& result);
bool decodeTriple (Spectra const&, Spectra const&, Spectra const&, Decode&);
bool decodePair (Spectra const& previous, Spectra const& current, Decode& result);

// Check marginal legacy decodes before subtracting them from the audio.
// The competing word must be decoded without any hints from the candidate.
bool contradicted (std::complex<float> const* baseband, int count, Peak const& peak,
                   std::array<int, 79> const& tones, Cancel cancel);
}

#endif
