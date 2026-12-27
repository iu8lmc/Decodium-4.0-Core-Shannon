#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <vector>

namespace decodium::ft2 {
// Compare the decoded tone against the local four-tone mean. Require
// coherent energy within the three data blocks, allowing a small common
// residual frequency error and independent block phases.
inline float payload_coherence (std::array<std::complex<float>, 412> const& bins,
                                std::array<int, 103> const& tones,
                                bool allowDrift = false)
{
  using C = std::complex<float>;
  std::array<C, 87> contrast {};
  float power = 0.f;
  for (int j = 0; j < 87; ++j)
    {
      int const k = j + 4*(1 + j/29);
      auto const* b = bins.data () + 4*k;
      contrast[j] = b[tones[k] & 3] - .25f*(b[0]+b[1]+b[2]+b[3]);
      power += std::norm (contrast[j]);
    }
  if (!(power > 0.f)) return 0.f;
  float peak = 0.f;
  std::array<float, 3> blockPeak {};
  for (int i = -12; i <= 12; ++i)
    {
      C const step = std::polar (1.f, 6.283185307f * .024f * .25f * i);
      float score = 0.f;
      for (int block = 0; block < 3; ++block)
        {
          C sum {};
          for (int j = 0; j < 29; ++j)
            sum = sum*step + contrast[29*block+j];
          float const energy = std::norm (sum);
          score += energy;
          if (allowDrift) blockPeak[block] = std::max (blockPeak[block], energy);
        }
      peak = std::max (peak, score);
    }
  // The primary signal may drift across the slot. Keep one common
  // frequency for secondary stations on the subtraction residual.
  if (allowDrift) peak = blockPeak[0] + blockPeak[1] + blockPeak[2];
  return peak / (29.f * power);
}

// Residual model for a decoded station close to the tuned carrier. Estimate
// frequency and drift from measured symbol projections, never TX parameters.
template<class Samples, class Stop>
bool cancel_tracking (std::vector<short>& pcm, Samples const& wave, Samples const& quad,
                      int start, int nsps, int rate, Stop stop)
{
  using C = std::complex<double>;
  constexpr double tau = 6.283185307179586;
  constexpr int symbols = 103;
  if (rate <= 0 || nsps <= 0 || int (wave.size ()) / (symbols+2) < nsps
      || wave.size () != quad.size () || stop ()) return false;
  using Projection = std::array<C, symbols>;
  double const duration = double (wave.size ()) / rate;
  int const last = int (pcm.size ()) - int (wave.size ());
  if (start < 0 || start > last) return false;
  auto project = [&] (int t) {
    Projection z {};
    for (int k = 0; k < symbols; ++k)
      {
        double x = 0., y = 0.;
        for (int i = (k+1)*nsps; i < (k+2)*nsps; ++i)
          {
            x += pcm[t+i] * wave[i];
            y += pcm[t+i] * quad[i];
          }
        z[k] = C (x,y) * (2. / nsps);
      }
    return z;
  };
  // Model the weak station as a nuisance term: shared sync tones and
  // approximately one matching tone in four on independent payloads.
  auto shared = [] (int k) { return k % 33 < 4 ? 1. : .25; };
  constexpr double energy = 16. + 87./16.;
  auto remove_shared = [&] (Projection& z) {
    C sum {};
    for (int k = 0; k < symbols; ++k) sum += shared (k) * z[k];
    for (int k = 0; k < symbols; ++k) z[k] -= shared (k) * sum / energy;
  };
  double peak = 0., freq = 0., drift = 0.;
  C gain {};
  int best = start;
  auto search = [&] (Projection const& z, int t, double f, double d) {
    C sum {}, overlap {};
    double const step = double (nsps) / rate;
    auto angle = [&] (double s) { return -tau * s * (f + .5*d*(s/duration - 1.)); };
    C ph = std::polar (1., angle (1.5*step));
    C inc = std::polar (1., angle (2.5*step) - angle (1.5*step));
    C const chirp = std::polar (1., -tau*d*step*step/duration);
    for (int k = 0; k < symbols; ++k)
      {
        sum += ph * z[k];
        overlap += ph * shared (k);
        ph *= inc;
        inc *= chirp;
      }
    double const norm = symbols - std::norm (overlap) / energy;
    double const score = std::norm (sum) / norm;
    if (score > peak)
      {
        peak = score;
        gain = sum / norm;
        freq = f;
        drift = d;
        best = t;
      }
  };
  auto z = project (start);
  remove_shared (z);
  for (int f = -70; f <= 70; ++f)
    {
      if (stop ()) return false;
      for (int d = -5; d <= 5; ++d) search (z, start, f*.1, d*.5);
    }
  for (int t = start - 36; t <= start + 36; t += 3)
    if (t >= 0 && t <= last)
      {
        if (stop ()) return false;
        auto local = project (t);
        remove_shared (local);
        search (local, t, freq, drift);
      }
  z = project (best);
  remove_shared (z);
  double const f0 = freq, d0 = drift;
  for (int f = -5; f <= 5; ++f)
    for (int d = -5; d <= 5; ++d)
      search (z, best, f0 + f*.02, d0 + d*.1);
  if (peak <= 0.) return false;
  for (int i = 0; i < int (wave.size ()); ++i)
    {
      if (i % 2048 == 0 && stop ()) return false;
      double const t = double (i) / rate;
      auto const a = gain * std::polar (1., tau*t*(freq + .5*drift*(t/duration - 1.)));
      double const v = pcm[best+i] - a.real ()*wave[i] - a.imag ()*quad[i];
      pcm[best+i] = short (std::lround (std::clamp (v, -32768., 32767.)));
    }
  return true;
}

template<class Samples, class Stop>
bool cancel_constant (std::vector<short>& pcm, Samples const& wave, Samples const& quad,
                      int start, int nsps, bool separate, float fraction, Stop stop)
{
  if (nsps <= 0 || int (wave.size ()) / 105 < nsps || wave.size () != quad.size ()
      || stop ()) return false;
  int best = -1;
  double peak = 0, gain = 0, phaseGain = 0;
  for (int t = start - 36; t <= start + 36; t += 3)
    {
      if (stop ()) return false;
      if (t < 0 || t + int (wave.size ()) > int (pcm.size ())) continue;
      double x = 0, y = 0, energy = 0;
      for (int group = 0; group < 3; ++group)
        for (int i = (5 + 33*group)*nsps; i < (34 + 33*group)*nsps; ++i)
          {
            x += pcm[t+i] * wave[i];
            y += pcm[t+i] * quad[i];
            energy += wave[i] * wave[i];
          }
      double const power = x*x + y*y;
      if (power > peak && energy > 0)
        {
          peak = power;
          best = t;
          gain = x / energy;
          phaseGain = y / energy;
        }
    }
  if (best < 0) return false;
  // In a four-tone alphabet independent payload symbols coincide about
  // one quarter of the time. Estimate leakage using the shared sync tones.
  if (separate)
    {
      double x = 0, y = 0, energy = 0;
      for (int group = 0; group < 4; ++group)
        for (int i = (1 + 33*group)*nsps; i < (5 + 33*group)*nsps; ++i)
          {
            x += pcm[best+i] * wave[i];
            y += pcm[best+i] * quad[i];
            energy += wave[i] * wave[i];
          }
      if (energy <= 0) return false;
      gain = (4*gain - x/energy) / 3;
      phaseGain = (4*phaseGain - y/energy) / 3;
    }
  if (!(fraction > 0.f && fraction <= 1.f)) return false;
  for (int i = 0; i < int (wave.size ()); ++i)
    pcm[best+i] = short (std::lround (std::clamp (
        pcm[best+i] - fraction * (gain * wave[i] + phaseGain * quad[i]), -32768., 32767.)));
  return true;
}

}
