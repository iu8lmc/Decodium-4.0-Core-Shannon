// -*- Mode: C++ -*-
#ifndef FTX_IN_PHASE_HPP
#define FTX_IN_PHASE_HPP

#include "Detector/FftCompat.hpp"
#include "Detector/FtxStationBook.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

// The tones of a message whose text is known, added in phase: what FtxStationBook.cpp and
// FtxDialogue.cpp share. Not an interface for the rest of the program.

namespace decodium
{
namespace ftx
{
namespace in_phase
{

using Complex = std::complex<float>;

constexpr float kNone = -1e9f;            // log likelihood of what cannot be
constexpr float kTurn = 6.28318530717958647692f;
constexpr int kRun = 29;                  // data symbols in a row
constexpr int kFine = 8;                  // steps per symbol and per tone, when looking for a place
constexpr int kSamples = 32;              // per symbol, once at a place
constexpr int kMostTones = 8;
constexpr int kWordBits = 28;             // of a callsign, or of "CQ"
constexpr int kMessageBits = 77;          // the check bits come after

// Log likelihood of a sum of `n` symbols, given its power over the noise: a signal of about
// this strength, fading, against noise. In both cases the block may be spoiled by something
// else: without this a crash or the leftover of a strong station would decide alone.
class Likelihood
{
public:
  static constexpr int kLevels = 6;
  static constexpr int kLongest = 12;

  Likelihood ()
  {
    constexpr double kSpoiled = .004, kSpoiler = 30.;
    for (int level = 0; level < kLevels; ++level)
      for (int n = 1; n <= kLongest; ++n)
        for (int i = 0; i < kSize; ++i)
          {
            double const power = static_cast<double> (i) / kScale;
            double signal = 0.;
            for (auto const& fade : {std::pair<double, double> {.25, .3}, {.5, 1.}, {.25, 2.5}})
              {
                double const mean = n * static_cast<double> (strength (level)) * fade.second;
                signal += fade.first * std::exp (log_bessel (2. * std::sqrt (mean * power)) - mean - power);
              }
            double const spoiled = kSpoiled / kSpoiler * std::exp (-power / kSpoiler);
            double const value = std::log ((1. - kSpoiled) * signal + spoiled) - std::log ((1. - kSpoiled) * std::exp (-power) + spoiled);
            m_log[level][n - 1][i] = static_cast<float> (value);
            m_ratio[level][n - 1][i] = static_cast<float> (std::exp (std::min (value, 70.)));
          }
  }

  // Power of the signal in one symbol, over the noise.
  static float strength (int level)
  {
    constexpr float kStrength[kLevels] = {.7f, 1.1f, 1.7f, 2.7f, 5.f, 12.f};
    return kStrength[level];
  }
  float operator() (int level, int n, float power) const { return m_log[level][n - 1][index (power)]; }
  float ratio (int level, int n, float power) const { return m_ratio[level][n - 1][index (power)]; }

private:
  static constexpr int kScale = 32;
  static constexpr int kSize = 130 * kScale;

  static int index (float power) { return static_cast<int> (std::min (power, 129.f) * kScale + .5f); }

  // Log of the modified Bessel function of order 0.
  static double log_bessel (double x)
  {
    if (x > 30.) return x - .5 * std::log (6.283185307179586 * x) + std::log1p (1. / (8. * x));
    double term = 1., sum = 1.;
    for (int k = 1; k < 200 && term > sum * 1e-12; ++k) sum += term *= x * x / (4. * k * k);
    return std::log (sum);
  }

  float m_log[kLevels][kLongest][kSize];
  float m_ratio[kLevels][kLongest][kSize];
};

inline Likelihood const& likelihood ()
{
  static Likelihood const table;
  return table;
}

struct Block
{
  int first;   // data symbol
  int count;
};

// The symbols from `from` to `to`, in blocks that do not cross a run of data symbols.
inline std::vector<Block> blocks_of (int from, int to, int span)
{
  std::vector<Block> result;
  for (int k = from; k < to; k += result.back ().count) result.push_back ({k, std::min ({to, (k / kRun + 1) * kRun, k + span}) - k});
  return result;
}

inline int bits_of (SignalShape const& shape) { return shape.tones == 8 ? 3 : 2; }
inline int symbols_of (SignalShape const& shape) { return kRun * static_cast<int> (shape.data.size ()); }
inline int length_of (SignalShape const& shape) { return shape.sync.back ().first + static_cast<int> (shape.sync.back ().tones.size ()); }
inline int symbol_of (SignalShape const& shape, int data) { return shape.data[static_cast<size_t> (data / kRun)] + data % kRun; }

inline int gray (int bits, int tones)
{
  constexpr int k8[8] = {0, 1, 3, 2, 5, 6, 4, 7}, k4[4] = {0, 1, 3, 2};
  return tones == 8 ? k8[bits] : k4[bits];
}

// The bits of every data symbol of a message.
inline std::vector<int> data_of (SignalShape const& shape, std::vector<int> const& tones)
{
  std::array<int, kMostTones> back {};
  for (int k = 0; k < shape.tones; ++k) back[static_cast<size_t> (gray (k, shape.tones))] = k;
  std::vector<int> data (static_cast<size_t> (symbols_of (shape)));
  for (size_t k = 0; k < data.size (); ++k)
    data[k] = back[static_cast<size_t> (tones[static_cast<size_t> (symbol_of (shape, static_cast<int> (k)))])];
  return data;
}

inline int nice_size (int n)
{
  for (;; ++n)
    {
      int rest = n;
      for (int prime : {2, 3, 5}) while (rest % prime == 0) rest /= prime;
      if (rest == 1) return n;
    }
}

inline float median (std::vector<float>& values)
{
  auto const middle = values.begin () + static_cast<std::ptrdiff_t> (values.size () / 2);
  std::nth_element (values.begin (), middle, values.end ());
  return *middle;
}

struct Free { void operator() (void* memory) const { fftwf_free (memory); } };
template <typename T> using Buffer = std::unique_ptr<T[], Free>;
inline Buffer<float> reals (int n) { return Buffer<float> {fftwf_alloc_real (static_cast<size_t> (n))}; }
inline Buffer<fftwf_complex> complexes (int n) { return Buffer<fftwf_complex> {fftwf_alloc_complex (static_cast<size_t> (n))}; }

struct Plan
{
  fftwf_plan const plan;
  explicit Plan (fftwf_plan p) : plan {p} {}
  ~Plan () { fft_compat::destroy_plan (plan); }
  Plan (Plan const&) = delete;
  Plan& operator= (Plan const&) = delete;
};

// Data symbols cut in parts of `together` symbols to be added in phase, and the parts in blocks of
// `times`: each block gives one power.
struct Cuts
{
  int together;
  int times;
  std::vector<Block> parts;
  std::vector<int> blocks;     // first part of each block, and the end
};

using Spans = std::vector<std::pair<int, int>>;

// One for each span, of the data symbols in `ranges`: a block does not go from one range to the next.
inline std::vector<Cuts> cuts_of (Spans const& spans, std::vector<std::pair<int, int>> const& ranges)
{
  std::vector<Cuts> result;
  for (auto const& span : spans)
    {
      Cuts now {span.first, span.second, {}, {}};
      for (auto const& range : ranges)
        for (Block const& block : blocks_of (range.first, range.second, span.first * span.second))
          {
            now.blocks.push_back (static_cast<int> (now.parts.size ()));
            for (int k = 0; k < block.count; k += span.first) now.parts.push_back ({block.first + k, std::min (span.first, block.count - k)});
          }
      now.blocks.push_back (static_cast<int> (now.parts.size ()));
      result.push_back (std::move (now));
    }
  return result;
}

// The bits of every part of a message.
inline void pack (SignalShape const& shape, Cuts const& cuts, std::vector<int> const& data, std::vector<std::uint16_t>& values)
{
  for (Block const& part : cuts.parts)
    {
      int value = 0;
      for (int k = 0; k < part.count; ++k) value = value << bits_of (shape) | data[static_cast<size_t> (part.first + k)];
      values.push_back (static_cast<std::uint16_t> (value));
    }
}

// The data symbols of a message by what they carry: the first word, the callsign of the sender and
// nothing else, the end, the check bits. For each span, the cuts of the callsign and of the others.
struct Fields
{
  int sender {0}, end {0}, check {0};          // first data symbol of each
  std::vector<Cuts> open, call;

  Fields () = default;
  Fields (SignalShape const& shape, Spans const& spans)
    : sender {(kWordBits + bits_of (shape)) / bits_of (shape)}
    , end {2 * (kWordBits + 1) / bits_of (shape)}
    , check {(kMessageBits + bits_of (shape) - 1) / bits_of (shape)}
    , open {cuts_of (spans, {{0, sender}, {end, check}, {check, symbols_of (shape)}})}
    , call {cuts_of (spans, {{sender, end}})}
  {
  }
};

// A run of symbols whose tones are known, to be added in phase.
using Run = std::vector<std::pair<int, int>>;   // symbol, tone

inline void cut (SignalShape const& shape, Run const& run, std::vector<Run>& runs)
{
  int longest = 1;
  for (auto const& span : shape.spans) longest = std::max (longest, span.first * span.second);
  int const n = static_cast<int> (run.size ()), pieces = (n + longest) / (longest + 1);
  for (int p = 0; p < pieces; ++p) runs.emplace_back (run.begin () + n * p / pieces, run.begin () + n * (p + 1) / pieces);
}

// The synchronisation, one run for each group.
inline std::vector<Run> sync_of (SignalShape const& shape)
{
  std::vector<Run> result;
  for (auto const& array : shape.sync)
    {
      result.emplace_back ();
      for (size_t k = 0; k < array.tones.size (); ++k) result.back ().emplace_back (array.first + static_cast<int> (k), array.tones[k]);
    }
  return result;
}

// dB in 2500 Hz, from the power of a signal in one symbol over the noise.
inline float snr_of (SignalShape const& shape, float power)
{
  return 10.f * std::log10 (std::max (power, .01f) * 12000.f / static_cast<float> (shape.samples) / 2500.f);
}

// Spectra of one symbol, a fraction of a symbol and of a tone apart, over the noise of their own
// frequency.
class Spectra
{
public:
  Spectra (SignalShape const& shape, float const* audio, int count, BookSearch const& search)
    : m_hop {shape.samples / kFine}
    , m_step {12000.f / static_cast<float> (shape.samples * kFine)}
  {
    int const fft = shape.samples * kFine;
    m_low = std::max (1, static_cast<int> (search.low / m_step));
    m_carriers = std::max (0, std::min (fft / 2 - kFine * shape.tones - 1, static_cast<int> (search.high / m_step)) - m_low);
    m_wide = m_carriers + kFine * shape.tones;
    m_moments = std::max (0, (count - shape.samples) / m_hop + 1);
    m_first = std::max (0, static_cast<int> (std::ceil (search.first_start * 12000.f / static_cast<float> (m_hop))));
    m_last = std::min (m_moments, static_cast<int> (search.last_start * 12000.f) / m_hop + 1);
    for (int k = 0; k < kFine; ++k) m_turns[static_cast<size_t> (k)] = std::polar (1.f, -kTurn * static_cast<float> (k) / kFine);
    if (empty ()) return;

    int const threads = std::max (1, search.threads);
    m_values.resize (static_cast<size_t> (m_moments) * static_cast<size_t> (m_wide));
    auto const some = reals (fft);
    auto const spectrum = complexes (fft / 2 + 1);
    Plan const plan {fft_compat::plan_dft_r2c_1d (fft, some.get (), spectrum.get (), FFTW_ESTIMATE)};
#pragma omp parallel num_threads (threads)
    {
      auto const in = reals (fft);
      auto const out = complexes (fft / 2 + 1);
#pragma omp for schedule (static)
      for (int moment = 0; moment < m_moments; ++moment)
        {
          std::fill_n (in.get (), fft, 0.f);
          std::copy_n (audio + moment * m_hop, shape.samples, in.get ());
          fftwf_execute_dft_r2c (plan.plan, in.get (), out.get ());
          std::memcpy (static_cast<void*> (&at (moment, 0)), out.get () + m_low, sizeof (Complex) * static_cast<size_t> (m_wide));
        }
    }

    std::vector<float> noise (static_cast<size_t> (m_wide)), scale (static_cast<size_t> (m_wide));
#pragma omp parallel for schedule (static) num_threads (threads)
    for (int bin = 0; bin < m_wide; ++bin)
      {
        std::vector<float> powers;
        for (int moment = 0; moment < m_moments; moment += kFine / 2) powers.push_back (std::norm (at (moment, bin)));
        noise[static_cast<size_t> (bin)] = median (powers) / .6931f;
      }
    constexpr int kAround = 20;
    for (int bin = 0; bin < m_wide; ++bin)
      {
        std::vector<float> powers (noise.begin () + std::max (0, bin - kAround), noise.begin () + std::min (m_wide, bin + kAround + 1));
        float const typical = median (powers);
        scale[static_cast<size_t> (bin)] = typical > 0.f ? 1.f / std::sqrt (typical) : 0.f;
      }
#pragma omp parallel for schedule (static) num_threads (threads)
    for (int moment = 0; moment < m_moments; ++moment)
      for (int bin = 0; bin < m_wide; ++bin) at (moment, bin) *= scale[static_cast<size_t> (bin)];
  }

  bool empty () const { return m_carriers <= 0 || m_last <= m_first; }
  int carriers () const { return m_carriers; }
  int first () const { return m_first; }          // starts
  int last () const { return m_last; }
  float hz (int carrier) const { return static_cast<float> (m_low + carrier) * m_step; }
  float tones (int carrier) const { return static_cast<float> (m_low + carrier) / kFine; }
  float seconds (int start) const { return static_cast<float> (start * m_hop) / 12000.f; }
  int carrier (float hz) const { return static_cast<int> (std::lround (hz / m_step)) - m_low; }
  int start (float seconds) const { return static_cast<int> (std::lround (seconds * 12000.f / static_cast<float> (m_hop))); }

  // Adds the likelihood of some runs of known tones, for the starts from `first` to `last`.
  void add (std::vector<Run> const& runs, int carrier, int first, int last, float* sums) const
  {
    constexpr int kTypical = 2;   // the strength assumed when looking for a place
    Likelihood const& odds = likelihood ();
    for (Run const& run : runs)
      {
        std::array<Complex, 32> phase;
        for (size_t k = 0; k < run.size (); ++k) phase[k] = m_turns[static_cast<size_t> ((m_low + carrier) * run[k].first & (kFine - 1))];
        for (int start = first; start < last; ++start)
          {
            Complex sum {};
            int used = 0;
            for (size_t k = 0; k < run.size (); ++k)
              {
                int const moment = start + kFine * run[k].first;
                if (moment >= m_moments) break;
                sum += at (moment, carrier + kFine * run[k].second) * phase[k];
                ++used;
              }
            if (used) sums[start - first] += odds (kTypical, used, std::norm (sum) / static_cast<float> (used));
          }
      }
  }

private:
  Complex& at (int moment, int bin) { return m_values[static_cast<size_t> (moment) * static_cast<size_t> (m_wide) + static_cast<size_t> (bin)]; }
  Complex const& at (int moment, int bin) const { return m_values[static_cast<size_t> (moment) * static_cast<size_t> (m_wide) + static_cast<size_t> (bin)]; }

  int const m_hop;
  float const m_step;
  int m_low, m_carriers, m_wide, m_moments, m_first, m_last;
  std::array<Complex, kFine> m_turns;
  std::vector<Complex> m_values;
};

struct Place
{
  float score;
  int carrier, start;
  size_t first;                // of the known words
};

// The best place for some known tones within a few steps of where they are expected.
inline Place place_near (Spectra const& spectra, std::vector<Run> const& sync, std::vector<Run> const& runs, float hz, float seconds)
{
  Place best {kNone, 0, 0, 0};
  int const carrier = spectra.carrier (hz), start = spectra.start (seconds);
  int const first = std::max (spectra.first (), start - 4), last = std::min (spectra.last (), start + 5);
  for (int c = std::max (0, carrier - 3); first < last && c <= std::min (spectra.carriers () - 1, carrier + 3); ++c)
    {
      std::array<float, 9> sums {};
      spectra.add (sync, c, first, last, sums.data ());
      spectra.add (runs, c, first, last, sums.data ());
      for (int s = first; s < last; ++s)
        if (sums[static_cast<size_t> (s - first)] > best.score) best = {sums[static_cast<size_t> (s - first)], c, s, 0};
    }
  return best;
}

// The whole audio, from which to take what is around one carrier.
class Slot
{
public:
  Slot (SignalShape const& shape, float const* audio, int count)
    : m_tones {shape.tones}
    , m_symbols {nice_size (count / shape.samples + 2)}
    , m_half {m_symbols * shape.samples / 2}
    , m_spectrum (static_cast<size_t> (m_half + 1))
    , m_scratch {complexes (size ())}
    , m_back {fft_compat::plan_dft_1d (size (), m_scratch.get (), m_scratch.get (), FFTW_BACKWARD, FFTW_ESTIMATE | FFTW_UNALIGNED)}
  {
    int const fft = m_symbols * shape.samples;
    auto const in = reals (fft);
    Plan const plan {fft_compat::plan_dft_r2c_1d (fft, in.get (), reinterpret_cast<fftwf_complex*> (m_spectrum.data ()), FFTW_ESTIMATE | FFTW_UNALIGNED)};
    std::fill_n (in.get (), fft, 0.f);
    std::copy_n (audio, count, in.get ());
    fftwf_execute (plan.plan);
  }

  int size () const { return m_symbols * kSamples; }

  // The signal whose tone 0 is at `carrier` (in tones), kSamples per symbol, with that tone at
  // zero frequency but for the fraction of a tone that is returned.
  float around (float carrier, std::vector<Complex>& base) const
  {
    int const centre = static_cast<int> (std::lround (carrier * static_cast<float> (m_symbols)));
    base.assign (static_cast<size_t> (size ()), Complex {});
    for (int k = -3 * m_symbols / 2; k < (2 * m_tones + 3) * m_symbols / 2; ++k)
      if (centre + k > 0 && centre + k < m_half) base[static_cast<size_t> (k < 0 ? k + size () : k)] = m_spectrum[static_cast<size_t> (centre + k)];
    auto* const samples = reinterpret_cast<fftwf_complex*> (base.data ());
    fftwf_execute_dft (m_back.plan, samples, samples);
    return carrier - static_cast<float> (centre) / static_cast<float> (m_symbols);
  }

private:
  int const m_tones, m_symbols, m_half;
  std::vector<Complex> m_spectrum;
  Buffer<fftwf_complex> const m_scratch;
  Plan const m_back;
};

// The amplitude of every tone in every symbol of a signal, over the noise around it.
class Tones
{
public:
  explicit Tones (SignalShape const& shape)
    : m_tones {shape.tones}
    , m_length {length_of (shape)}
    , m_value (static_cast<size_t> (m_length))
    , m_crowd (static_cast<size_t> (m_length))
    , m_quiet (static_cast<size_t> (m_length))
    , m_around (static_cast<size_t> (m_length))
  {
  }

  // `cycles`: the frequency of the tone 0, per sample.
  void read (std::vector<Complex> const& base, int start, float cycles)
  {
    split (base, start, cycles);
    level ();
  }

  Complex const& operator() (int symbol, int tone) const { return m_value[static_cast<size_t> (symbol)][static_cast<size_t> (tone)]; }
  bool recorded (int symbol) const { return m_crowd[static_cast<size_t> (symbol)] > 0.f; }

  // More energy around a symbol than the signal explains belongs to something else.
  float trust (int strength, int symbol) const
  {
    float const excess = m_crowd[static_cast<size_t> (symbol)] / (1.f + Likelihood::strength (strength) / static_cast<float> (m_tones));
    return excess > 1.f ? 1.f / excess : 1.f;
  }

  float evidence (std::vector<Run> const& runs, int strength) const
  {
    float total = 0.f;
    for (Run const& run : runs)
      {
        Complex sum {};
        float weight = 0.f;
        int used = 0;
        for (auto const& one : run)
          if (recorded (one.first))
            {
              sum += (*this) (one.first, one.second);
              weight += trust (strength, one.first);
              ++used;
            }
        if (used) total += likelihood () (strength, used, std::norm (sum) * weight / static_cast<float> (used * used));
      }
    return total;
  }

private:
  using Spectrum = std::array<Complex, kMostTones>;

  struct Wheel
  {
    float re[kSamples][kMostTones];
    float im[kSamples][kMostTones];
    Wheel ()
    {
      for (int i = 0; i < kSamples; ++i)
        for (int k = 0; k < kMostTones; ++k)
          {
            float const angle = -kTurn * static_cast<float> (i * k % kSamples) / kSamples;
            re[i][k] = std::cos (angle);
            im[i][k] = std::sin (angle);
          }
    }
  };

  void split (std::vector<Complex> const& base, int start, float cycles)
  {
    static Wheel const wheel;
    Complex const forward = std::polar (1.f, -kTurn * cycles);
    for (int s = 0; s < m_length; ++s)
      {
        float re[kMostTones] {}, im[kMostTones] {};
        int const begin = start + kSamples * s;
        if (begin >= 0 && begin + kSamples <= static_cast<int> (base.size ()))
          {
            Complex phase = std::polar (1.f, -kTurn * std::fmod (cycles * static_cast<float> (begin), 1.f));
            for (int i = 0; i < kSamples; ++i, phase *= forward)
              {
                Complex const x = base[static_cast<size_t> (begin + i)] * phase;
                float const xr = x.real (), xi = x.imag ();
                for (int k = 0; k < kMostTones; ++k)
                  {
                    re[k] += xr * wheel.re[i][k] - xi * wheel.im[i][k];
                    im[k] += xr * wheel.im[i][k] + xi * wheel.re[i][k];
                  }
              }
          }
        for (int k = 0; k < m_tones; ++k) m_value[static_cast<size_t> (s)][static_cast<size_t> (k)] = {re[k], im[k]};
      }
  }

  // The mean of the positive values up to `reach` symbols away.
  float mean (std::vector<float> const& values, int symbol, int reach) const
  {
    float sum = 0.f;
    int used = 0;
    for (int k = std::max (0, symbol - reach); k <= std::min (m_length - 1, symbol + reach); ++k)
      if (values[static_cast<size_t> (k)] > 0.f)
        {
          sum += values[static_cast<size_t> (k)];
          ++used;
        }
    return used ? sum / static_cast<float> (used) : 0.f;
  }

  void level ()
  {
    // The noise is what is left without the strongest tone, which may be the signal.
    float const kept = m_tones == 8 ? 7.f * .7546f : 3.f * .6389f;   // mean of the others in noise
    int const reach = m_tones == 8 ? 2 : 4;
    std::array<float, kMostTones> slope;
    slope.fill (1.f);
    for (int round = 0; round < 2; ++round)
      {
        for (int s = 0; s < m_length; ++s)
          {
            float sum = 0.f, most = 0.f;
            for (int k = 0; k < m_tones; ++k)
              {
                float const power = std::norm ((*this) (s, k)) / slope[static_cast<size_t> (k)];
                sum += power;
                most = std::max (most, power);
              }
            m_quiet[static_cast<size_t> (s)] = (sum - most) / kept;
          }
        for (int s = 0; s < m_length; ++s) m_around[static_cast<size_t> (s)] = mean (m_quiet, s, reach);
        if (round) break;
        for (int k = 0; k < m_tones; ++k)
          {
            float sum = 0.f;
            int used = 0;
            for (int s = 0; s < m_length; ++s)
              if (m_around[static_cast<size_t> (s)] > 0.f)
                {
                  sum += std::min (std::norm ((*this) (s, k)) / m_around[static_cast<size_t> (s)], 4.f);
                  ++used;
                }
            slope[static_cast<size_t> (k)] = used ? std::max (.7f, sum / static_cast<float> (used)) : 1.f;
          }
      }
    for (int s = 0; s < m_length; ++s)
      {
        float sum = 0.f;
        for (int k = 0; k < m_tones; ++k)
          {
            Complex& z = m_value[static_cast<size_t> (s)][static_cast<size_t> (k)];
            z *= m_around[static_cast<size_t> (s)] > 0.f ? 1.f / std::sqrt (m_around[static_cast<size_t> (s)] * slope[static_cast<size_t> (k)]) : 0.f;
            sum += std::norm (z);
          }
        m_quiet[static_cast<size_t> (s)] = sum / static_cast<float> (m_tones);
      }
    for (int s = 0; s < m_length; ++s) m_crowd[static_cast<size_t> (s)] = mean (m_quiet, s, m_tones == 8 ? 1 : 3);
  }

  int const m_tones, m_length;
  std::vector<Spectrum> m_value;
  std::vector<float> m_crowd;                  // energy around each symbol, all the tones; 0: not recorded
  std::vector<float> m_quiet, m_around;        // for level ()
};

// What the audio of one place says of the messages that may be there. One for each thread.
class PlaceReader
{
protected:
  PlaceReader (SignalShape const& shape, Slot const& slot)
    : m_shape {shape}
    , m_slot {slot}
    , m_tones {shape}
  {
  }

  // Time and frequency, with what the known symbols say there: the best way of adding them, and
  // each one of the ways.
  struct Offset
  {
    float evidence, cycles;
    int start, strength;
    std::vector<float> each;
  };

  // Around a place, the best ones first. `known`: the same symbols, cut in different ways.
  std::vector<Offset> settle (Spectra const& spectra, Place const& place, std::vector<std::vector<Run>> const& known)
  {
    float const carrier = spectra.tones (place.carrier), off = m_slot.around (carrier, m_base);
    m_zero = carrier - off;
    std::vector<Offset> offsets;
    for (float const fine : {-.072f, -.024f, .024f, .072f})
      for (int const shift : {-3, -1, 1, 3})
        {
          Offset now {kNone, (off + fine) / kSamples, place.start * kSamples / kFine + shift, 0, {}};
          m_tones.read (m_base, now.start, now.cycles);
          for (auto const& runs : known)
            {
              float best = kNone;
              for (int strength = 0; strength < Likelihood::kLevels; ++strength)
                {
                  float const evidence = m_tones.evidence (runs, strength);
                  best = std::max (best, evidence);
                  if (evidence <= now.evidence) continue;
                  now.evidence = evidence;
                  now.strength = strength;
                }
              now.each.push_back (best);
            }
          offsets.push_back (std::move (now));
        }
    std::sort (offsets.begin (), offsets.end (), [] (Offset const& a, Offset const& b) { return a.evidence > b.evidence; });
    return offsets;
  }
  float hz (Offset const& at) const { return (m_zero + at.cycles * kSamples) * 12000.f / static_cast<float> (m_shape.samples); }
  float seconds (Offset const& at) const { return static_cast<float> (at.start * m_shape.samples / kSamples) / 12000.f; }
  void go (Offset const& at) { m_tones.read (m_base, at.start, at.cycles); }

  // For every part, what each value of its bits is worth: the likelihood, or the amplitude if the
  // parts are to be added in phase. `flips`: the bits to change before. Returns the likelihood of
  // "some text or other", the mean over all the values; nothing for the amplitudes.
  float tabulate (Cuts const& cuts, std::vector<int> const& flips, int strength)
  {
    Likelihood const& odds = likelihood ();
    size_t const parts = cuts.parts.size (), size = size_t {1} << (bits_of (m_shape) * cuts.together);
    size_t const tones = static_cast<size_t> (m_shape.tones);
    bool const single = cuts.times == 1;
    m_size = size;
    m_weight.assign (parts, 0.f);
    if (single) m_table.assign (parts * size, 0.f);
    else m_partial.assign (parts * size, Complex {});
    float any = 0.f;
    for (size_t j = 0; j < parts; ++j)
      {
        // The sums of the symbols of this part, for all the bits they may carry.
        Block const& part = cuts.parts[j];
        m_sums.assign (1, Complex {});
        for (int k = 0; k < part.count; ++k)
          {
            int const symbol = symbol_of (m_shape, part.first + k), flip = flips[static_cast<size_t> (part.first + k)];
            m_next.resize (m_sums.size () * tones);
            for (size_t i = 0; i < m_sums.size (); ++i)
              for (size_t b = 0; b < tones; ++b)
                m_next[i * tones + b] = m_sums[i] + m_tones (symbol, gray (static_cast<int> (b) ^ flip, m_shape.tones));
            m_sums.swap (m_next);
            m_weight[j] += m_tones.trust (strength, symbol);
          }
        if (!single)
          {
            std::copy (m_sums.begin (), m_sums.end (), m_partial.begin () + static_cast<std::ptrdiff_t> (j * size));
            continue;
          }
        float const gain = m_weight[j] / static_cast<float> (part.count * part.count);
        float total = 0.f;
        for (size_t i = 0; i < m_sums.size (); ++i)
          {
            float const power = std::norm (m_sums[i]) * gain;
            m_table[j * size + i] = odds (strength, part.count, power);
            total += odds.ratio (strength, part.count, power);
          }
        any += std::log (total / static_cast<float> (m_sums.size ()));
      }
    return any;
  }

  // How unlikely it is that tones at random agree with a message as well as the audio does: with
  // the word, the sender or the end, each one together with the check bits. Minus the logarithm of
  // the probability (Chernoff bound), from the tones as they were received. `ways`: the cuts that
  // fit this path.
  std::array<float, 3> against_chance (Fields const& fields, std::vector<int> const& data, int strength, std::vector<char> const& ways)
  {
    static constexpr std::array<float, 6> kPowers {.2f, .35f, .5f, .7f, 1.f, 1.5f};
    constexpr size_t kWord = 0, kSender = 1, kEnd = 2, kCheck = 3;
    std::array<float, 3> result {};
    for (size_t way = 0; way < fields.open.size (); ++way)
      {
        if (fields.open[way].times > 1 || !ways[way]) continue;
        std::array<float, 4> own {};
        std::array<std::array<float, kPowers.size ()>, 4> any {};
        for (Cuts const* const cuts : {&fields.open[way], &fields.call[way]})
          {
            tabulate (*cuts, data, strength);        // the value 0 is the message itself
            for (size_t j = 0; j < cuts->parts.size (); ++j)
              {
                Block const& part = cuts->parts[j];
                size_t const field = part.first < fields.sender ? kWord : part.first < fields.end ? kSender : part.first < fields.check ? kEnd : kCheck;
                float const* const values = &m_table[j * m_size];
                size_t const count = size_t {1} << (bits_of (m_shape) * part.count);
                own[field] += values[0];
                for (size_t p = 0; p < kPowers.size (); ++p)
                  {
                    float total = 0.f;
                    for (size_t v = 0; v < count; ++v) total += std::exp (kPowers[p] * std::min (values[v], 50.f));
                    any[field][p] += std::log (total / static_cast<float> (count));
                  }
              }
          }
        for (size_t field = 0; field < result.size (); ++field)
          for (size_t p = 0; p < kPowers.size (); ++p)
            result[field] = std::max (result[field], kPowers[p] * (own[field] + own[kCheck]) - any[field][p] - any[kCheck][p]);
      }
    return result;
  }

  SignalShape const& m_shape;
  Slot const& m_slot;
  Tones m_tones;
  std::vector<Complex> m_base;
  // Of the last tabulate (): for every part, `m_size` values.
  size_t m_size {0};
  std::vector<float> m_table, m_weight;
  std::vector<Complex> m_partial;

private:
  float m_zero {0.f};          // of m_base, in tones
  std::vector<Complex> m_sums, m_next;
};

}
}
}

#endif
