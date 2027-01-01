#include "PrimeProfile.hpp"
#pragma once
#include "PrimeAdaptive.hpp"
#include <complex>
#include <array>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <vector>
#include <cstdio>

namespace prime_short {
// Side channel for the current synchronous call only. Keep the Fortran
// output arrays and AP flags unchanged.
#if defined(__linux__)
extern thread_local std::vector<int> recovered;
#else
extern thread_local std::vector<int>& recovered;
#endif
inline void record (int index)
{
  recovered.push_back (index);
  if (prime_profile::option("DECODIUM_PRIME_SHORT_TRACE", nullptr))
    std::fprintf (stderr, "PrimeShort row=%d\n", index);
}
inline bool enabled ()
{
  auto const value = std::getenv ("DECODIUM_FT8_PRIMESYNC_V19");
  return !value || value[0] != '0' || value[1] != 0;
}

// Blind retries, only after the normal decoder has exhausted
// its passes. Limit both the number of calls and cumulative decoder time.
// A call already running is allowed to finish.
struct Budget
{
  using Clock = std::chrono::steady_clock;
  int mode;
  int left;
  int phaseLeft;
  int sweepLeft = [] {
    auto flag = prime_profile::option("DECODIUM_PRIME_V26");
    return flag && flag[0] == '1' && !flag[1] ? 4 : 0;
  } ();
  int jointLeft = [] {
    auto flag = prime_profile::option("DECODIUM_PRIME_V27");
    return flag && flag[0] == '1' && !flag[1] ? 4 : 0;
  } ();
  int combineLeft = [] {
    auto flag = prime_profile::option("DECODIUM_PRIME_V28");
    return flag && flag[0] == '1' && !flag[1] ? 3 : 0;
  } ();
  bool beginSweep (float hz, int sync, int rx, int step)
  {
    int& leftHere = step < 4 ? sweepLeft : step < 8 ? jointLeft : combineLeft;
    if (!coherent || !diversity || leftHere <= 0 || sync < 18
        || std::abs (hz - rx) > 50.f || remaining <= Clock::duration::zero ()) return false;
    --leftHere;
    started = Clock::now ();
    if (trace) std::fprintf (stderr, "PrimeSweep FT%d step=%d sync=%d\n", mode, step, sync);
    return true;
  }
  int wideLeft = 2;
  int timingLeft = 2;
  int driftLeft = prime_adaptive::enabled () ? 2 : 0;
  bool beginDrift (int sync)
  {
    if (driftLeft <= 0 || sync < 22 || remaining <= Clock::duration::zero ()) return false;
    --driftLeft;
    started = Clock::now ();
    if (trace) std::fprintf (stderr, "PrimeDrift FT%d sync=%d\n", mode, sync);
    return true;
  }
  bool diversity = [] {
    auto flag = prime_profile::option("DECODIUM_PRIME_SHORT_DIVERSITY");
    return flag && flag[0] == '1';
  } ();
  bool wide = false;
  bool coherent = [] {
    auto flag = prime_profile::option("DECODIUM_PRIME_SHORT_COHERENT");
    return flag && flag[0] == '1';
  } ();
  Clock::duration remaining;
  Clock::time_point started {};
  bool trace = prime_profile::option("DECODIUM_PRIME_SHORT_TRACE", nullptr) != nullptr;
  explicit Budget (int m, bool active)
    : mode (m), left (active ? 2 * m : 0), phaseLeft (active ? m : 0),
      remaining (std::chrono::milliseconds (m == 2 ? 50 : 150)) {}
  bool begin (float hz, int sync, int rx)
  {
    if (remaining <= Clock::duration::zero ()) return false;
    bool const outside = std::abs (hz - rx) > 50.f;
    wide = outside && left <= mode;
    if (wide)
      {
        if (!diversity || !coherent || wideLeft <= 0 || sync < 26) return false;
        --wideLeft;
      }
    else if (left > 0) --left;
    else return false;
    if (trace) std::fprintf (stderr, "PrimeLDPC FT%d attempt hz=%.1f sync=%d\n", mode, hz, sync);
    started = Clock::now ();
    return true;
  }
  bool beginPhase (float hz, int sync, int rx)
  {
    if (!coherent || remaining <= Clock::duration::zero () || sync < 20) return false;
    if (!wide)
      {
        if (phaseLeft <= 0 || (phaseLeft == 1 && std::abs (hz - rx) > 50.f)) return false;
        --phaseLeft;
      }
    if (trace) std::fprintf (stderr, "PrimePhase FT%d attempt hz=%.1f sync=%d\n", mode, hz, sync);
    started = Clock::now ();
    return true;
  }
  bool beginTiming (int sync)
  {
    if (!diversity || timingLeft <= 0 || sync < 22 || remaining <= Clock::duration::zero ()) return false;
    --timingLeft;
    started = Clock::now ();
    if (trace) std::fprintf (stderr, "PrimeTiming FT%d sync=%d\n", mode, sync);
    return true;
  }
  void finish (int hard)
  {
    auto elapsed = Clock::now () - started;
    remaining -= elapsed;
    if (trace) std::fprintf (stderr, "PrimeLDPC FT%d hard=%d us=%lld\n", mode, hard,
        static_cast<long long> (std::chrono::duration_cast<std::chrono::microseconds> (elapsed).count ()));
  }
};

// The metrics come from the same symbols, so average rather than sum.
// A lone high-confidence outlier cannot overpower two agreeing metrics.
template<size_t N>
std::array<float, N> consensus (std::array<float, N> const& a,
                                std::array<float, N> const& b,
                                std::array<float, N> const& c)
{
  std::array<float, N> result {};
  for (size_t i = 0; i < N; ++i)
    {
      float lo = std::min (a[i], b[i]), hi = std::max (a[i], b[i]);
      float median = std::max (lo, std::min (hi, c[i]));
      result[i] = (a[i] + b[i] + c[i] + 3.f * median) / 6.f;
    }
  return result;
}

struct Correction
{
  int samples {};
  float hz {};
};
using Metric = void (*) (std::complex<float> const*, float*, int*);
Correction refine (std::complex<float> const* base, int count, int start,
                   float rate, Metric metric, float scale, int quality,
                   std::array<float, 174>& llr);

// Both downsampled modes have 32 complex samples per symbol, identical
// Gray mapping and 103 symbols. The fit works in radians per symbol.
extern "C" void ftx_ft2_bitmetrics_phase_pair_c (std::complex<float> const*, float*, float*, bool);
inline std::array<float,174> phaseLLR (std::complex<float> const* window, float scale)
{
  std::array<float,206> quadratic {}, linear {};
  ftx_ft2_bitmetrics_phase_pair_c (window, quadratic.data (), linear.data (), true);
  std::array<float,174> result {};
  for (int i = 0; i < 174; ++i)
    result[i] = scale * linear[8 + i + 8*(i/58)];
  return result;
}

extern "C" void ftx_ft2_bitmetrics_phase_iq_c (std::complex<float> const*, float*, float*, bool, float*, float*, bool);
// Soft coherent detection for 103-symbol FT2/FT4 frames. The complex
// projections are in Gray bit order and share a single reference phase.
inline std::array<float,174> combine28 (std::complex<float> const* window, float scale,
                                       int timing, float rate, Correction& correction)
{
  using C = std::complex<float>;
  constexpr float tau = 6.28318530718f;
  constexpr int known[4][4] = {{0,1,2,3},{1,0,3,2},{3,2,1,0},{2,3,0,1}};
  std::array<float,206> a {}, b {};
  std::array<float,412> re {}, im {};
  correction.samples = timing;
  ftx_ft2_bitmetrics_phase_iq_c (window + timing, a.data (), b.data (), true,
                                re.data (), im.data (), true);
  std::array<C,412> tone {};
  std::array<C,103> pilot {};
  for (int i = 0; i < 412; ++i) tone[i] = C (re[i], im[i]);
  for (int s = 0; s < 103; ++s)
    {
      auto z = tone.data () + 4*s;
      pilot[s] = s%33 < 4 ? z[known[s/33][s%33]] : (z[0]+z[1]+z[2]+z[3])*0.25f;
    }
  struct Fit { float score; float bin; C phase; };
  std::array<Fit,161> peaks {};
  for (int bin = -80; bin <= 80; ++bin)
    {
      C turn = std::polar (1.f, -tau*bin/1024.f), sum {};
      for (int s = 102; s >= 0; --s) sum = sum*turn + pilot[s];
      float mag = std::abs (sum);
      peaks[bin+80] = {mag, float (bin), mag > 0 ? std::conj (sum)/mag : C (1,0)};
    }
  std::sort (peaks.begin (), peaks.end (), [] (Fit x, Fit y) { return x.score > y.score; });
  std::array<Fit,5> fits {};
  int count = 0;
  for (auto fit : peaks)
    {
      bool close = false;
      for (int i=0; i<count; ++i) close |= std::abs (fit.bin-fits[i].bin) < 6;
      if (close) continue;
      fits[count++] = fit;
      if (count == 5) break;
    }
  std::array<std::array<float,174>,5> bits {};
  for (int k = 0; k < count; ++k)
    {
      auto& f = fits[k];
      C turn = std::polar (1.f, -tau*f.bin/1024.f);
      // Estimate phase from posterior tone probabilities, without hard
      // decisions on the unknown data. Last iteration evaluates likelihood.
      for (int iter = 0; iter < 4; ++iter)
        {
          C rot = f.phase, sum {}, slope {};
          f.score = 0;
          int j = 0;
          for (int s = 0; s < 103; ++s, rot *= turn)
            {
              auto z = tone.data () + 4*s;
              if (s%33 < 4)
                {
                  C value = z[known[s/33][s%33]] * rot;
                  sum += value;
                  slope += float (s-51)*value;
                  f.score += value.real ();
                  continue;
                }
              float p[4], peak = -1.e30f;
              for (int i=0; i<4; ++i) { p[i]=(z[i]*rot).real (); peak=std::max (peak,p[i]); }
              float norm = 0;
              for (float& x : p) { x = std::exp (std::max (-60.f, x-peak)); norm += x; }
              if (iter < 3)
                {
                  C value {};
                  for (int i=0; i<4; ++i) value += z[i]*rot*(p[i]/norm);
                  sum += value;
                  slope += float (s-51)*value;
                }
              else
                {
                  f.score += peak + std::log (norm);
                  bits[k][j++] = std::log ((p[2]+p[3])/(p[0]+p[1]));
                  bits[k][j++] = std::log ((p[1]+p[3])/(p[0]+p[2]));
                }
            }
          if (iter < 3 && std::abs (sum)>0.f) {
              // Fit a small residual slope around the centre of the frame.
              // The second moment of symbol indices 0..102 about 51 is 884.
              C adjust = std::conj (sum)/std::abs (sum);
              float shift = std::clamp ((slope*adjust).imag () / (884.f*std::abs (sum)),
                                        -tau/1024.f, tau/1024.f);
              f.phase *= adjust * std::polar (1.f, 51.f*shift);
              f.bin += shift*1024.f/tau;
              turn = std::polar (1.f, -tau*f.bin/1024.f);
            }
        }
    }
  auto best = std::max_element (fits.begin (), fits.begin ()+count,
                               [] (Fit x, Fit y) { return x.score < y.score; });
  correction.hz = best->bin*rate/(1024.f*32.f);
  std::array<float,174> llr {};
  for (int k=0; k<count; ++k)
    {
      float w = std::exp (0.5f*(fits[k].score-best->score));
      for (int i=0; i<174; ++i) llr[i] += w*bits[k][i];
    }
  float power = 0;
  for (auto x : llr) power += x*x;
  float gain = scale / std::sqrt (std::max (1.e-12f, power/174.f));
  for (auto& x : llr) x *= gain;
  return llr;
}

// Rotate by fractions of a tone spacing, common to FT2 and FT4.
inline std::array<float,174> sweepLLR (std::complex<float> const* window, float scale,
                                       int step, float rate, Correction& correction)
{
  if (step >= 8) return combine28 (window, scale, step == 8 ? 0 : step == 9 ? -2 : 2, rate, correction);
  // Four joint timing/frequency hypotheses after the V26 frequency probes.
  // The caller checked the two-sample guard on each side.
  if (step >= 4)
    {
      correction.samples = step < 6 ? -2 : 2;
      window += correction.samples;
      step %= 2;
    }
  float const offset = (step % 2 ? 1.f : -1.f) * (1 + step / 2) / 32.f;
  correction.hz = offset * rate / 32.f;
  auto const delta = std::polar (1.f, -6.28318530718f * offset / 32.f);
  std::complex<float> phasor {1.f, 0.f};
  std::array<std::complex<float>,103*32> shifted;
  for (size_t i = 0; i < shifted.size (); ++i)
    {
      shifted[i] = window[i] * phasor;
      phasor *= delta;
    }
  return phaseLLR (shifted.data (), scale);
}

// Compare two nearby time origins by the reliability of the data bits.
// The caller guarantees two extra samples at both ends.
inline std::array<float,174> alternate (std::complex<float> const* window, float scale, int& shift)
{
  auto early = phaseLLR (window - 2, scale);
  auto late = phaseLLR (window + 2, scale);
  float balance = 0.f;
  for (size_t i = 0; i < early.size (); ++i)
    balance += std::abs (early[i]) - std::abs (late[i]);
  shift = balance > 0 ? -2 : 2;
  return shift < 0 ? early : late;
}


extern "C" void ftx_ft2_drift_llr_c (float const*, float const*, float*);
inline std::array<float,174> driftLLR (std::complex<float> const* window)
{
  std::array<float,824> iq {};
  std::array<float,206> quadratic {}, linear {};
  std::array<float,174> neutral {}, result {};
  ftx_ft2_bitmetrics_phase_iq_c (window, quadratic.data (), linear.data (), true,
                                iq.data (), iq.data () + 412, false);
  auto w = prime_adaptive::weights<103,4> ([&] (int i) {
    return iq[i]*iq[i] + iq[412+i]*iq[412+i];
  });
  // Same phase grid in radians per symbol. Its span in Hz is halved for FT4.
  ftx_ft2_drift_llr_c (iq.data (), neutral.data (), result.data ());
  for (int i = 0; i < 174; ++i) result[i] *= w[4 + i/2 + 4*(i/58)];
  return result;
}

bool retry (std::complex<float> const* samples, int count, int start,
            std::complex<float> const* tweak, float score, float threshold,
            int& remaining);
}
