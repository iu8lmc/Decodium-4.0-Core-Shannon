// -*- Mode: C++ -*-
#ifndef FTX_KNOWN_MESSAGES_HPP
#define FTX_KNOWN_MESSAGES_HPP

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <initializer_list>
#include <mutex>
#include <string>
#include <vector>

namespace decodium
{
namespace ftx
{

// MESSAGES HEARD BEFORE AND SENT AGAIN (FT4, FT8).
//
// On a busy band more than half of the messages are sent again, the same to the last bit, in a
// later turn of the same station. When one of them comes back too weak for the error corrector
// it does not have to be decoded, only recognised where it was heard: every tone is known.
struct KnownMessage
{
  long long ms;   // when its slot began
  float hz;
  float dt;
  std::array<signed char, 77> bits;
  std::string text;
};

class KnownMessages
{
public:
  // `turn`: from one transmission of a station to its next one. `memory`: how far back to look.
  KnownMessages (long long turn, long long memory) : m_turn {turn}, m_memory {memory} {}

  void add (KnownMessage message);
  // What may be on the air in the slot that begins at `now`: messages of the same turns, each
  // where it was last heard, of stations that this slot has not given yet.
  std::vector<KnownMessage> expected (long long now);
  // All that is remembered, latest first.
  std::vector<KnownMessage> recent (long long now);
  void clear ();

private:
  void forget_before (long long now);

  long long const m_turn;
  long long const m_memory;
  std::mutex m_mutex;
  std::vector<KnownMessage> m_messages;   // oldest first
};

// How much the audio looks like one message, in standard deviations above chance.
struct Likeness
{
  float whole {-99.f};   // all the data symbols
  float check {-99.f};   // those made only of check bits
  float hz {0.f};        // place of the best match, from where it was looked for
  int samples {0};
};

// The places to try: `hz_steps` and `sample_steps` on each side.
struct Around
{
  int hz_steps;
  float hz_step;
  int sample_steps;
  int sample_step;
};

// The tones are one symbol rate apart. Once time and frequency are right, the amplitudes of the
// tones of a message therefore add up in phase for as long as the path holds still: adding a few
// symbols before taking the power finds a message well below the level at which it can be
// decoded, and no phase has to be known. The same sums with every tone moved by the same step
// hold no message. They give the level and the spread that the score is measured in, so that a
// carrier, another station or fading raise the bar together with the score.
//
// Tones: 8 in FT8, 4 in FT4. The data symbols come in Runs runs of 29. The audio is complex,
// 32 samples per symbol, with tone 0 at zero frequency.
template <int Tones, int Runs>
class Listener
{
public:
  explicit Listener (std::array<int, Runs> const& first) : m_first (first) {}

  // `tones`: the whole message, sync included. `start`: the sample where it should begin.
  // `spans`: how many symbols to add in phase; the best one tells how still the path is.
  Likeness find (std::complex<float> const* audio, int count, float rate, int start,
                 int const* tones, std::initializer_list<int> spans, Around const& around)
  {
    Likeness best;
    for (int df = -around.hz_steps; df <= around.hz_steps; ++df)
      for (int shift = -around.sample_steps; shift <= around.sample_steps; ++shift)
        {
          float const hz = static_cast<float> (df) * around.hz_step;
          int const samples = shift * around.sample_step;
          split (audio, count, start + samples, hz / rate);
          for (int const span : spans)
            {
              Likeness now = compare (tones, span);
              if (now.whole <= best.whole) continue;
              now.hz = hz;
              now.samples = samples;
              best = now;
            }
        }
    return best;
  }

private:
  static constexpr int kRun = 29;
  static constexpr size_t kSymbols = static_cast<size_t> (kRun * Runs);
  static constexpr int kSamples = 32;
  static constexpr int kBits = Tones == 8 ? 3 : 2;
  static constexpr int kFirstCheck = (77 + kBits - 1) / kBits;
  static constexpr float kTurn = 6.28318530717958647692f;

  struct Wheel
  {
    float re[kSamples][Tones];
    float im[kSamples][Tones];
    Wheel ()
    {
      for (int i = 0; i < kSamples; ++i)
        for (int tone = 0; tone < Tones; ++tone)
          {
            float const angle = -kTurn * static_cast<float> (i * tone % kSamples) / kSamples;
            re[i][tone] = std::cos (angle);
            im[i][tone] = std::sin (angle);
          }
    }
  };

  // The amplitude of every tone in every data symbol.
  void split (std::complex<float> const* audio, int count, int start, float cycles)
  {
    static Wheel const wheel;
    std::complex<float> const step = std::polar (1.f, -kTurn * cycles);
    for (size_t k = 0; k < kSymbols; ++k)
      {
        float re[Tones] {}, im[Tones] {};
        int const at = start + kSamples * (m_first[k / kRun] + static_cast<int> (k % kRun));
        if (at >= 0 && at + kSamples <= count)
          {
            std::complex<float> turn = std::polar (1.f, -kTurn * std::fmod (cycles * static_cast<float> (at), 1.f));
            for (int i = 0; i < kSamples; ++i, turn *= step)
              {
                std::complex<float> const x = audio[at + i] * turn;
                float const xr = x.real (), xi = x.imag ();
                for (int tone = 0; tone < Tones; ++tone)
                  {
                    re[tone] += xr * wheel.re[i][tone] - xi * wheel.im[i][tone];
                    im[tone] += xr * wheel.im[i][tone] + xi * wheel.re[i][tone];
                  }
              }
          }
        for (size_t tone = 0; tone < Tones; ++tone) m_tone[k][tone] = {re[tone], im[tone]};
      }
  }

  Likeness compare (int const* tones, int span) const
  {
    std::array<std::array<float, Tones>, kSymbols> power;   // of each block, for each step of the tones
    std::array<float, kSymbols> level;
    std::array<bool, kSymbols> check;
    size_t blocks = 0;
    for (int run = 0; run < Runs; ++run)
      for (int from = 0; from < kRun; from += span, ++blocks)
        {
          int const to = std::min (kRun, from + span);
          level[blocks] = 0.f;
          check[blocks] = run * kRun + from >= kFirstCheck;
          for (int step = 0; step < Tones; ++step)
            {
              std::complex<float> sum {};
              for (int k = from; k < to; ++k)
                sum += m_tone[static_cast<size_t> (run * kRun + k)]
                             [static_cast<size_t> ((tones[m_first[static_cast<size_t> (run)] + k] + step) & (Tones - 1))];
              power[blocks][static_cast<size_t> (step)] = std::norm (sum) / static_cast<float> (to - from);
              level[blocks] += power[blocks][static_cast<size_t> (step)] / Tones;
            }
        }

    // Each power is taken against the level around it, and none counts more than all the energy
    // of its block: a burst cannot decide alone.
    size_t const reach = static_cast<size_t> (std::max (1, (Tones == 8 ? 2 : 4) / span));
    double sum = 0., checks = 0., others = 0., squares = 0.;
    int used = 0, usedChecks = 0;
    for (size_t b = 0; b < blocks; ++b)
      {
        size_t const low = b > reach ? b - reach : 0, high = std::min (blocks - 1, b + reach);
        float nearby = 0.f;
        for (size_t k = low; k <= high; ++k) nearby += level[k] / static_cast<float> (high - low + 1);
        if (!(nearby > 0.f)) continue;
        auto const share = [&] (size_t step) { return std::min (power[b][step] / nearby, 8.f) - 1.f; };
        ++used;
        sum += share (0);
        if (check[b])
          {
            ++usedChecks;
            checks += share (0);
          }
        for (size_t step = 1; step < Tones; ++step)
          {
            others += share (step);
            squares += share (step) * share (step);
          }
      }
    Likeness result;
    if (usedChecks < 5) return result;
    double const controls = used * (Tones - 1);
    double const spread = std::sqrt (std::max (1., squares / controls - others * others / (controls * controls)));
    result.whole = static_cast<float> (sum / std::sqrt (static_cast<double> (used)) / spread);
    result.check = static_cast<float> (checks / std::sqrt (static_cast<double> (usedChecks)) / spread);
    return result;
  }

  std::array<int, Runs> const m_first;   // symbol where each run of data begins
  std::array<std::array<std::complex<float>, Tones>, kSymbols> m_tone {};
};

}
}

#endif
