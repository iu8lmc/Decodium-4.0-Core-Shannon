// Independent FT8 vector, fractional sample timing and carrier drift.
// The specified symbols are from WSJT-X ft8sim ("IZ8AAA EA3ABC R-14").
#include "Detector/FtxFt8Coherent.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <random>
#include <vector>
#include <fftw3.h>

extern "C" {
void ftx_ft8_downsample_c (float const*, int*, float, fftwf_complex*);
void encode174_91_nocrc_ (signed char*, signed char*);
int ftx_encode174_91_message77_c (signed char const*, signed char*);
}

namespace
{
using namespace decodium::ft8_coherent;
using Baseband = std::array<std::complex<float>, 3200>;
using Tones = std::array<int, 79>;
using Word = std::array<signed char, 174>;
constexpr char symbols[] = "3140652523136572544605143727461330343140652201213310321452664032664110343140652";
static_assert (sizeof symbols == 80);
constexpr int gray[8] = {0, 1, 3, 2, 5, 6, 4, 7};
constexpr int data (int i) { return i < 29 ? i+7 : i+14; }
constexpr int n = 180000;
constexpr int rate = 12000;
constexpr int nsps = 1920;
constexpr int complex_count = n / 60;

void require (bool condition, char const* what)
{
  if (condition) return;
  std::fprintf (stderr, "FT8 coherent decoder failed: %s\n", what);
  std::exit (EXIT_FAILURE);
}

Tones tones ()
{
  Tones out {};
  for (int i = 0; i < 79; ++i) out[i] = symbols[i] - '0';
  return out;
}

Word word ()
{
  Word bits {};
  for (int i = 0; i < 58; ++i)
    {
      int const v = static_cast<int> (std::find (gray, gray + 8, symbols[data (i)] - '0') - gray);
      for (int b = 0; b < 3; ++b) bits[3*i+b] = (v >> (2-b)) & 1;
    }
  return bits;
}

// Encode a valid LDPC word with a deliberately incorrect 14-bit CRC.
Tones wrong_crc ()
{
  auto bits = word ();
  bits[79] ^= 1;
  Word other {};
  encode174_91_nocrc_ (bits.data (), other.data ());
  auto out = tones ();
  for (int i = 0; i < 58; ++i)
    out[data (i)] = gray[4*other[3*i] + 2*other[3*i+1] + other[3*i+2]];
  return out;
}

std::vector<float> make_audio (Tones const& tx, int start, double frequency, double drift)
{
  std::vector<float> audio (n);
  std::mt19937 rng (13432);
  for (auto& sample : audio)
    {
      // Twelve centred uniform deviates, same bits on all standard libraries.
      for (int j = 0; j < 12; ++j) sample += float (rng () >> 8) / 16777216.0f - 0.5f;
      sample *= 6.0f;
    }
  double phase = 1.31;
  for (int i = 0; i < 79*nsps; ++i)
    {
      int const t = tx[i / nsps];
      double const f = frequency + drift * ((i + 0.5) / (79 * nsps) - 0.5);
      if (t >= 0) audio[start + i] += static_cast<float> (std::sin (phase));
      phase += (f + 6.25 * std::max (0, t)) * (6.283185307179586 / rate);
    }
  return audio;
}

Baseband mix (std::vector<float> const& audio, float frequency)
{
  Baseband samples {};
  int fresh = 1;
  ftx_ft8_downsample_c (audio.data (), &fresh, frequency,
                        reinterpret_cast<fftwf_complex*> (samples.data ()));
  return samples;
}

bool cancel () { return true; }

void check_carrier (int start, float frequency, float drift)
{
  auto const audio = make_audio (tones (), start, frequency, drift);
  float const time = float (start) / rate;
  auto const found = search (audio.data (), n, 200, 3200, nullptr);
  require (!found.empty () && found.size () <= 48, "empty or unbounded search");
  auto const& peak = found.front ();
  require (std::abs (peak.frequency - frequency) < 0.65f
           && std::abs (peak.start - time) < 0.019f, "Costas peak");
  auto const samples = mix (audio, peak.frequency);
  Decode result;
  require (decode (samples.data (), complex_count, peak, result, nullptr), "failed to demodulate");
  require (result.word == word (), "decoded codeword");
  require (std::abs (result.frequency - frequency) < 0.05f
           && std::abs (result.start - time) < 0.003f, "frequency or time estimate");
  require (!contradicted (samples.data (), complex_count, peak, tones (), nullptr), "correct word disputed");
  require (contradicted (samples.data (), complex_count, peak, wrong_crc (), nullptr), "wrong word not disputed");
  require (!decode (samples.data (), complex_count, peak, result, cancel), "decode cancellation");
  require (!decode (samples.data (), 79*32-1, peak, result, nullptr), "short baseband");
  require (!decode (nullptr, complex_count, peak, result, nullptr), "null baseband");
  require (search (audio.data (), n, 200, 3200, cancel).empty (), "search cancellation");
}

Spectra observation (Tones const& tx, float gain, unsigned seed)
{
  Spectra raw {};
  std::mt19937 rng (seed);
  auto noise = [&] { return float (rng () >> 8) / 16777216.0f - 0.5f; };
  for (auto& z : raw) z = {noise (), noise ()};
  for (int k = 0; k < 79; ++k)
    if (tx[k] >= 0) raw[8*k+tx[k]] += gain;
  return raw;
}

void check_pairs ()
{
  Decode hit;
  auto a = observation (tones (), 2.f, 18);
  auto b = observation (tones (), -3.f, 37);
  auto curved = a;
  for (int s = 0; s < 79; ++s)
    for (int t = 0; t < 8; ++t)
      curved[8*s+t] *= std::polar (1.f, 0.002f*(s-39)*(s-39));
  require (decodeAdaptive (curved, hit) && hit.word == word (), "adaptive quadratic phase");
  require (!decodeAdaptive ({}, hit), "adaptive silence");
  require (!decodeAdaptive (observation (wrong_crc (), 2.f, 61), hit), "adaptive CRC");
  hit = {};
  require (decodePair (a, b, hit) && hit.word == word (), "opposite phases");
  require (!decodePair (a, a, hit), "same spectrum used twice");
  require (!decodePair (a, {}, hit), "silent second slot");
  auto no_data = b;
  for (int i = 0; i < 29; ++i)
    std::fill_n (no_data.begin () + 8*data (i), 8, 0.f);
  require (!decodePair (a, no_data, hit), "missing second-slot payload block");
  require (!decodePair (observation (wrong_crc (), 2.f, 61),
                        observation (wrong_crc (), -2.f, 62), hit), "repeated bad CRC");
  auto bits = word ();
  bits[68] ^= 1;
  Word changed {};
  require (ftx_encode174_91_message77_c (bits.data (), changed.data ()), "encode changed report");
  auto other = tones ();
  for (int i = 0; i < 58; ++i)
    other[data (i)] = gray[4*changed[3*i]+2*changed[3*i+1]+changed[3*i+2]];
  require (!decodePair (a, observation (other, -3.f, 37), hit), "changed report");
  auto c=observation(tones(),2.f,81);
  auto changedSlot=observation(other,-3.f,93);
  require(decodeTriple(a,b,c,hit) && hit.word==word(),"three independent slots");
  require(!decodeTriple(a,b,a,hit),"repeated recording");
  require(!decodeTriple(a,b,{},hit),"silent current");
  require(!decodeTriple(a,no_data,c,hit),"missing block");
  require(!decodeTriple(a,b,changedSlot,hit),"changed current");
  require(!decodeTriple(a,changedSlot,c,hit),"changed middle");
  require(!decodeTriple(changedSlot,b,c,hit),"changed first");
  require(!decodeTriple(observation(wrong_crc(),2.f,61),observation(wrong_crc(),2.f,62),
                        observation(wrong_crc(),2.f,63),hit),"triple CRC");
  // Disjoint payload fragments, with all Costas groups preserved.
  auto x=a,y=b,z=c;
  for (int i=0;i<58;++i) {
    if (i%3!=0) std::fill_n(x.begin()+8*data(i),8,0.f);
    if (i%3!=1) std::fill_n(y.begin()+8*data(i),8,0.f);
    if (i%3!=2) std::fill_n(z.begin()+8*data(i),8,0.f);
  }
  require(decodeTriple(x,y,z,hit) && hit.word==word(),"three complementary fragments");
  // Leave alternating symbols in the two slots, with both data blocks represented.
  for (int i = 0; i < 58; ++i)
    std::fill_n ((i % 2 ? a : b).begin () + 8*data (i), 8, 0.f);
  require (decodePair (a, b, hit) && hit.word == word (), "complementary erasures");
  a[33] = {std::numeric_limits<float>::quiet_NaN (), 0.f};
  require (!decodePair (a, b, hit), "non-finite sample");
}

void check_rejections ()
{
  Decode result;
  std::vector<float> zeros (n);
  require (search (zeros.data (), n, 200, 3200, nullptr).empty (), "silence");
  require (search (nullptr, n, 200, 3200, nullptr).empty (), "null audio");
  require (search (zeros.data (), std::numeric_limits<int>::min (), 0, 3200, nullptr).empty (), "short audio");
  require (search (zeros.data (), n, 3000, 200, nullptr).empty (), "invalid band");
  for (int test = 0; test < 5; ++test)
    {
      auto tx = test == 0 ? wrong_crc () : tones ();
      if (test == 1) tx.fill (-1);
      if (test == 2 || test == 3) std::fill_n (tx.begin () + 7, 29, -1);
      if (test == 2 || test == 4) std::fill_n (tx.begin () + 43, 29, -1);
      auto const samples = mix (make_audio (tx, 6000, 1500, 0), 1500);
      require (!decode (samples.data (), complex_count, {1500, 0.5f, 0}, result, nullptr),
               "bad CRC, noise, pilots alone or a single payload accepted");
    }
}
}

int main ()
{
  check_carrier (5151, 1496.6f, 0.34f);
  check_carrier (6007, 2501.2f, -0.37f);
  check_carrier (25109, 411.7f, 0.0f);
  check_rejections ();
  check_pairs ();
  return EXIT_SUCCESS;
}
