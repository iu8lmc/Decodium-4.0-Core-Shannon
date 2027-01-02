#include "PrimeProfile.hpp"
#include "PrimeShortSync.hpp"
#include <cstring>
#if defined(__linux__)
thread_local std::vector<int> prime_short::recovered;
#else
// Leaked on purpose, see ThreadObject.hpp.
thread_local std::vector<int>& prime_short::recovered = *new std::vector<int>;
#endif
#include "Ft8PrimeRetry.hpp"
#include "Ft8PrimeProjection.hpp"
#include "Ft8PrimeBatch.hpp"
#include "FtxSyncShare.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdlib>
#include <numeric>
#if (defined(__linux__) || defined(_WIN32)) && defined(__x86_64__) && defined(__SSE2__) \
    && !defined(__FMA__) && !defined(__FAST_MATH__)
#include <emmintrin.h>
#define DECODIUM_FT2_FT4_SYNC_SSE2 1
#define DECODIUM_FT8_SYNC_SSE2 1
#endif

namespace
{

using Complex = std::complex<float>;

constexpr float kPi = 3.14159265358979323846f;

template <size_t N>
std::array<Complex, N> apply_tweak (std::array<Complex, N> const& base,
                                    Complex const* tweak,
                                    bool itwk)
{
  if (!itwk)
    {
      return base;
    }

  std::array<Complex, N> result {};
  for (size_t i = 0; i < N; ++i)
    {
      result[i] = tweak[i] * base[i];
    }
  return result;
}

std::array<Complex, 64> make_sync4 (std::array<int, 4> const& sequence)
{
  std::array<Complex, 64> result {};
  constexpr float kSync4PhaseSamples = 16.0f;
  int k = 0;
  float phi = 0.0f;
  for (int i = 0; i < 4; ++i)
    {
      // FT4 sync4d correlates every other sample of the 32 sps stream, so the
      // reference template advances over 16 effective phase steps per symbol.
      float const dphi = 2.0f * kPi * static_cast<float> (sequence[i]) / kSync4PhaseSamples;
      for (int j = 0; j < 16; ++j)
        {
          result[k++] = Complex (std::cos (phi), std::sin (phi));
          phi = std::fmod (phi + dphi, 2.0f * kPi);
        }
    }
  return result;
}

std::array<Complex, 64> const& sync4a ()
{
  static std::array<Complex, 64> value = make_sync4 ({0, 1, 3, 2});
  return value;
}

std::array<Complex, 64> const& sync4b ()
{
  static std::array<Complex, 64> value = make_sync4 ({1, 0, 2, 3});
  return value;
}

std::array<Complex, 64> const& sync4c ()
{
  static std::array<Complex, 64> value = make_sync4 ({2, 3, 1, 0});
  return value;
}

std::array<Complex, 64> const& sync4d ()
{
  static std::array<Complex, 64> value = make_sync4 ({3, 2, 0, 1});
  return value;
}

float sync4_power (Complex const* cd0, int np, int start, std::array<Complex, 64> const& sync,
                   bool allow_left_edge, bool allow_right_edge)
{
  constexpr float fac = 1.0f / 64.0f;
  Complex z {};

  if (start >= 0 && start + 127 <= np - 1)
    {
      for (int i = 0; i < 64; ++i)
        {
          z += cd0[start + i * 2] * std::conj (sync[static_cast<size_t> (i)]);
        }
    }
  else if (allow_left_edge && start < 0)
    {
      int const npts = (start + 127) / 2;
      if (npts > 16)
        {
          int const count = npts + 1;
          for (int i = 0; i < count; ++i)
            {
              z += cd0[i * 2] * std::conj (sync[static_cast<size_t> (64 - count + i)]);
            }
        }
    }
  else if (allow_right_edge && start + 127 > np - 1)
    {
      int const npts = (np - start) / 2;
      if (npts > 16)
        {
          for (int i = 0; i < npts; ++i)
            {
              z += cd0[start + i * 2] * std::conj (sync[static_cast<size_t> (i)]);
            }
        }
    }

  return std::abs (z) * fac;
}

// The four FT2/FT4 sync templates multiplied by the frequency tweak. Built once and reused for every
// start offset of a scan: the old code redid these 4 x 64 complex products on every single call, which
// is as much work as the correlation itself. Without a tweak the shared base templates are used as they
// are (no copy). Arithmetic is the same as before, so the metric is bit-identical.
struct Sync4Templates
{
  std::array<Complex, 64> storage[4];
  std::array<Complex, 64> const* ref[4];

  Sync4Templates (Complex const* ctwk, bool itwk)
  {
    std::array<Complex, 64> const* const base[4] = {&sync4a (), &sync4b (), &sync4c (), &sync4d ()};
    for (int k = 0; k < 4; ++k)
      {
        if (!itwk)
          {
            ref[k] = base[k];
            continue;
          }
        for (size_t n = 0; n < 64; ++n)
          {
            storage[k][n] = ctwk[n] * (*base[k])[n];
          }
        ref[k] = &storage[k];
      }
  }
};

using Sync4Powers = std::array<float, 4>;

Sync4Powers sync4_powers (Complex const* cd0, int np, int i0, Sync4Templates const& tpl)
{
  return {sync4_power (cd0, np, i0, *tpl.ref[0], true, false),
          sync4_power (cd0, np, i0 + 33 * 32, *tpl.ref[1], false, false),
          sync4_power (cd0, np, i0 + 66 * 32, *tpl.ref[2], false, false),
          sync4_power (cd0, np, i0 + 99 * 32, *tpl.ref[3], false, true)};
}

float sync4_sum (Sync4Powers const& p)
{
  float const pmin = std::min (std::min (p[0], p[1]), std::min (p[2], p[3]));
  return p[0] + p[1] + p[2] + p[3] - pmin;
}

// How much of its own energy each group explains, added over the four. `energy`: of the samples
// before each one. The powers come from every other sample, so from half of the energy.
float sync4_share (Sync4Powers const& p, int np, int i0, float const* energy)
{
  float share = 0.0f;
  for (int k = 0; k < 4; ++k)
    {
      int const start = i0 + k * 33 * 32;
      float const e = energy[std::clamp (start + 128, 0, np)] - energy[std::clamp (start, 0, np)];
      if (e > 0.0f) share += 128.0f * p[static_cast<size_t> (k)] * p[static_cast<size_t> (k)] / e;
    }
  return share;
}

float sync4_metric_templates (Complex const* cd0, int np, int i0, Sync4Templates const& tpl)
{
  return sync4_sum (sync4_powers (cd0, np, i0, tpl));
}

float sync4_metric (Complex const* cd0, int np, int i0, Complex const* ctwk, bool itwk)
{
  Sync4Templates const tpl (ctwk, itwk);
  return sync4_metric_templates (cd0, np, i0, tpl);
}
std::array<std::array<Complex, 32>, 7> const& sync8_patterns ()
{
  static std::array<std::array<Complex, 32>, 7> value = [] {
    std::array<std::array<Complex, 32>, 7> patterns {};
    std::array<int, 7> const costas {{3, 1, 4, 0, 6, 5, 2}};
    for (int i = 0; i < 7; ++i)
      {
        float phi = 0.0f;
        float const dphi = 2.0f * kPi * static_cast<float> (costas[static_cast<size_t> (i)]) / 32.0f;
        for (int j = 0; j < 32; ++j)
          {
            patterns[static_cast<size_t> (i)][static_cast<size_t> (j)] = Complex (std::cos (phi), std::sin (phi));
            phi = std::fmod (phi + dphi, 2.0f * kPi);
          }
      }
    return patterns;
  }();
  return value;
}

double log_i0 (double x)
{
  // Numerical Recipes approximation of log(I0(x)); the large-x branch is
  // already scaled, so this stays finite for strong FT8 candidates.
  x = std::abs (x);
  if (x < 3.75)
    {
      double const y = (x / 3.75) * (x / 3.75);
      return std::log (1.0 + y * (3.5156229 + y * (3.0899424 + y * (1.2067492
                 + y * (0.2659732 + y * (0.0360768 + y * 0.0045813))))));
    }
  double const y = 3.75 / x;
  double const scaled = 0.39894228 + y * (0.01328592 + y * (0.00225319
                        + y * (-0.00157565 + y * (0.00916281 + y * (-0.02057706
                        + y * (0.02635537 + y * (-0.01647633 + y * 0.00392377)))))));
  return x - 0.5 * std::log (x) + std::log (scaled);
}

template <size_t N>
double log_sum_exp (std::array<double, N> const& values)
{
  double const maximum = *std::max_element (values.begin (), values.end ());
  double sum = 0.0;
  for (double value : values) sum += std::exp (value - maximum);
  return maximum + std::log (sum);
}

// PrimeSync "Riemann" variant (opt-in research, off by default).
//
// Enabled only when DECODIUM_FT8_PRIMESYNC_RIEMANN=1. It changes nothing
// else: same 17 slope hypotheses in [-1, 1], same amplitudes, same mixture,
// same retry machinery. Only the slope grid differs.
//
// Default grid: uniform, s = (k - 8) / 8 for k = 0..16.
// Riemann grid: the 8 positive slopes are the cumulative sums of the first
// 8 spacings between consecutive non-trivial Riemann zeta zeros
//   gamma = 14.134725, 21.022040, 25.010858, 30.424876, 32.935062,
//           37.586178, 40.918719, 43.327073, 48.005151, ...
//   gaps  = 6.887314, 3.988818, 5.414019, 2.510185,
//           4.651117, 3.332541, 2.408354, 4.678078
// normalised so the largest slope is exactly 1, mirrored to negative
// slopes, with 0 in the middle (index 8, as in the uniform grid).
// Zeta-zero spacings show level repulsion (GUE statistics): grid points
// neither cluster nor leave large holes, but the spacing is irregular.
// Whether that irregularity helps phase-drift estimation at equal grid
// size is an empirical question, to be settled by A/B measurement; no
// claim is made here. Prior weights follow the grid cell widths
// (trapezoidal quadrature), exactly as the uniform weights do.
bool ft8_v19_riemann_grid ()
{
  static bool const enabled = [] {
    char const* value = std::getenv ("DECODIUM_FT8_PRIMESYNC_RIEMANN");
    return value != nullptr && value[0] == '1' && value[1] == '\0';
  }();
  return enabled;
}

  // Slope grids and prior weights. The uniform entries are exactly the
  // values the original code computed inline, so with the Riemann variant
  // off the score is bit-for-bit unchanged.
  static constexpr std::array<double, 17> uniform_slopes {{
    -1.0, -0.875, -0.75, -0.625, -0.5, -0.375, -0.25, -0.125, 0.0,
    0.125, 0.25, 0.375, 0.5, 0.625, 0.75, 0.875, 1.0}};
  static constexpr std::array<double, 17> riemann_slopes {{
    -1.0, -0.8618831178491541, -0.7907781873326284, -0.6923873115001455,
    -0.555066434376609, -0.4809550110012221, -0.3211100008627537,
    -0.20334301523167872, 0.0,
    0.20334301523167872, 0.3211100008627537, 0.4809550110012221,
    0.555066434376609, 0.6923873115001455, 0.7907781873326284,
    0.8618831178491541, 1.0}};
  // Cell widths (Voronoi/trapezoidal) of the Riemann grid; they sum to 2,
  // so width/2 is a prior weight, matching the uniform 1/16 and 0.5/16.
  static constexpr std::array<double, 17> riemann_cell_widths {{
    0.06905844107542292, 0.10461090633368586, 0.08474790317450431,
    0.11785587647800966, 0.10571615024946168, 0.11697821675692766,
    0.13880599788477171, 0.16055500043137683, 0.20334301523167872,
    0.16055500043137683, 0.13880599788477171, 0.11697821675692766,
    0.10571615024946168, 0.11785587647800966, 0.08474790317450431,
    0.10461090633368586, 0.06905844107542292}};
  constexpr std::array<double, 3> amplitudes {{0.3548133892, 0.5011872336, 0.7079457844}};
  constexpr std::array<double, 3> amplitude_prior {{0.25, 0.50, 0.25}};

double ft8_v19_score (Complex const (&z)[3][7])
{
  bool const riemann = ft8_v19_riemann_grid ();
  // The grid is process-wide. All three amplitude hypotheses use the
  // same projection magnitudes for this set of matched Costas symbols.
  static decodium::prime8::projection::Rotations const rotations (
    riemann ? riemann_slopes : uniform_slopes);
  decodium::prime8::projection::Magnitudes magnitudes;
  decodium::prime8::projection::calculate (z, rotations, magnitudes);

  constexpr double rho = 0.50;
  std::array<double, 3> amplitude_terms {};

  for (size_t a = 0; a < amplitudes.size (); ++a)
    {
      double log_f[3][17] {};
      for (int group = 0; group < 3; ++group)
        for (int slope_index = 0; slope_index < 17; ++slope_index)
          log_f[group][slope_index] = log_i0 (2.0 * amplitudes[a] * magnitudes[group][slope_index]);

      std::array<double, 17> common_terms {};
      std::array<double, 17> both_terms {};
      std::array<double, 17> mean_terms[3] {};
      std::array<double, 17> pair01_terms {};
      std::array<double, 17> pair12_terms {};
      for (int slope_index = 0; slope_index < 17; ++slope_index)
        {
          bool const endpoint = slope_index == 0 || slope_index == 16;
          double const log_weight = riemann
            ? std::log (riemann_cell_widths[static_cast<size_t> (slope_index)] / 2.0)
            : std::log (endpoint ? 0.5 / 16.0 : 1.0 / 16.0);
          double const common_weight = riemann
            ? std::log (0.8 * riemann_cell_widths[static_cast<size_t> (slope_index)] / 2.0
                        + (endpoint ? 0.1 : 0.0))
            : std::log (endpoint ? 0.8 / 17.0 + 0.1 : 0.8 / 17.0);
          double const joint = log_f[0][slope_index] + log_f[1][slope_index] + log_f[2][slope_index];
          common_terms[static_cast<size_t> (slope_index)] = joint + common_weight;
          both_terms[static_cast<size_t> (slope_index)] = joint + log_weight;
          pair01_terms[static_cast<size_t> (slope_index)] = log_f[0][slope_index]
            + log_f[1][slope_index] + log_weight;
          pair12_terms[static_cast<size_t> (slope_index)] = log_f[1][slope_index]
            + log_f[2][slope_index] + log_weight;
          for (int group = 0; group < 3; ++group)
            mean_terms[group][static_cast<size_t> (slope_index)] = log_f[group][slope_index] + log_weight;
        }

      double const aligned = log_f[0][8] + log_f[1][8] + log_f[2][8];
      double const common = log_sum_exp (common_terms);
      double const means[3] = {log_sum_exp (mean_terms[0]), log_sum_exp (mean_terms[1]),
                               log_sum_exp (mean_terms[2])};
      double const independent = means[0] + means[1] + means[2];
      double const both = log_sum_exp (both_terms);
      double const one = log_sum_exp (std::array<double, 2> {{
        log_sum_exp (pair01_terms) + means[2], means[0] + log_sum_exp (pair12_terms)}});
      double const markov = log_sum_exp (std::array<double, 3> {{
        std::log (rho * rho) + both,
        std::log (rho * (1.0 - rho)) + one,
        std::log ((1.0 - rho) * (1.0 - rho)) + independent}});
      double const mixture = log_sum_exp (std::array<double, 4> {{
        std::log (0.31) + aligned, std::log (0.48) + common,
        std::log (0.18) + independent, std::log (0.03) + markov}});
      amplitude_terms[a] = std::log (amplitude_prior[a]) - 21.0 * amplitudes[a] * amplitudes[a] + mixture;
    }

  double const log_likelihood = log_sum_exp (amplitude_terms);
  // sync8 callers initialize their maximum to zero. Softplus preserves the
  // V19 ranking while keeping a finite, positive sync score for that API.
  if (log_likelihood > 30.0) return log_likelihood;
  if (log_likelihood < -30.0) return std::exp (log_likelihood);
  return std::log1p (std::exp (log_likelihood));
}

float sync8_metric (Complex const* cd0, int np, int i0, Complex const* ctwk, bool itwk)
{
  float sync = 0.0f;

  const bool adaptive = decodium::prime8::adaptive;
  Complex matched[3][7]{};
  int count[3]{};
  auto const& patterns = sync8_patterns ();

  for (int i = 0; i < 7; ++i)
    {
      std::array<Complex, 32> const pattern = apply_tweak (patterns[static_cast<size_t> (i)], ctwk, itwk);
      int const i1 = i0 + i * 32;
      int const i2 = i1 + 36 * 32;
      int const i3 = i1 + 72 * 32;

      Complex z1 {};
      Complex z2 {};
      Complex z3 {};

      if (i1 >= 0 && i1 + 31 <= np - 1)
        {
          for (int j = 0; j < 32; ++j) z1 += cd0[i1 + j] * std::conj (pattern[static_cast<size_t> (j)]);
        }
      if (i2 >= 0 && i2 + 31 <= np - 1)
        {
          for (int j = 0; j < 32; ++j) z2 += cd0[i2 + j] * std::conj (pattern[static_cast<size_t> (j)]);
        }
      if (i3 >= 0 && i3 + 31 <= np - 1)
        {
          for (int j = 0; j < 32; ++j) z3 += cd0[i3 + j] * std::conj (pattern[static_cast<size_t> (j)]);
        }

      if (adaptive)
        {
          Complex const z[3] = {z1,z2,z3};
          for (int g=0;g<3;++g)
            {
              int const start=i1+36*32*g;
              if (start<0 || start+31>=np) continue;
              matched[g][i]=z[g];
              ++count[g];
            }
        }
      sync += std::norm (z1) + std::norm (z2) + std::norm (z3);
    }

  if (adaptive)
    {
      if (count[0] == 7 && count[1] == 7 && count[2] == 7)
        return static_cast<float> (ft8_v19_score (matched));
    }
  return sync;
}

inline Complex pattern_at (Complex const* data, int rows, int row0, int col1)
{
  return data[row0 + rows * (col1 - 1)];
}

inline float metric_value (Complex const& z, int ipass, bool lastsync)
{
  if (lastsync || ipass == 2 || ipass == 6 || ipass == 7)
    {
      return std::norm (z);
    }
  if (ipass == 1 || ipass == 5 || ipass == 9)
    {
      return std::abs (z);
    }
  return std::abs (z.real ()) + std::abs (z.imag ());
}

inline Complex cd0_at (Complex const* cd0, int logical_index)
{
  return cd0[logical_index + 800];
}

float sync8var_scan_metric (float const* s, int nh1, int i, int j, int ipass,
                            bool lagcc, bool lagccbail, bool& lcq_out)
{
  std::array<int, 7> const icos7 {{3, 1, 4, 0, 6, 5, 2}};
  constexpr int nssy = 4;
  constexpr int nssy36 = 144;
  constexpr int nssy72 = 288;
  constexpr int nfos = 2;
  constexpr int jstrt = 12;

  auto s_at = [s, nh1](int ii, int jj) -> float {
    return s[(ii - 1) + nh1 * (jj - 1)];
  };

  lcq_out = false;

  if (lagcc && !lagccbail)
    {
      constexpr int nfos6 = 12;
      std::array<float, 30> tall {};
      for (int n = 0; n <= 6; ++n)
        {
          int const k = j + jstrt + nssy * n;
          if (k > 0)
            {
              float const ta = s_at (i + nfos * icos7[static_cast<size_t> (n)], k);
              if (ta > 1.0e-9f)
                {
                  float denom = 0.0f;
                  for (int ii = i; ii <= i + nfos6; ii += nfos) denom += s_at (ii, k);
                  tall[static_cast<size_t> (n)] = ta * 6.0f / (denom - ta);
                }
            }

          int const k36 = k + nssy36;
          if (k36 > 0 && k36 <= 372)
            {
              float const tb = s_at (i + nfos * icos7[static_cast<size_t> (n)], k36);
              if (tb > 1.0e-9f)
                {
                  float denom = 0.0f;
                  for (int ii = i; ii <= i + nfos6; ii += nfos) denom += s_at (ii, k36);
                  tall[static_cast<size_t> (n + 16)] = tb * 6.0f / (denom - tb);
                }
            }

          int const k72 = k + nssy72;
          if (k72 <= 372)
            {
              float const tc = s_at (i + nfos * icos7[static_cast<size_t> (n)], k72);
              if (tc > 1.0e-9f)
                {
                  float denom = 0.0f;
                  for (int ii = i; ii <= i + nfos6; ii += nfos) denom += s_at (ii, k72);
                  tall[static_cast<size_t> (n + 23)] = tc * 6.0f / (denom - tc);
                }
            }
        }

      bool lcq = false;
      if (ipass > 1)
        {
          for (int n = 7; n <= 15; ++n)
            {
              int const k = j + jstrt + nssy * n;
              if (k > 0)
                {
                  float denom = 0.0f;
                  for (int ii = i; ii <= i + nfos6; ii += nfos) denom += s_at (ii, k);
                  if (n < 15)
                    {
                      tall[static_cast<size_t> (n)] = s_at (i, k) * 6.0f / (denom - s_at (i, k));
                    }
                  else
                    {
                      tall[static_cast<size_t> (n)] = s_at (i + 2, k) * 6.0f / (denom - s_at (i + 2, k));
                    }
                }
            }
          float const sya = std::accumulate (tall.begin (), tall.begin () + 7, 0.0f);
          float const sycq = std::accumulate (tall.begin () + 7, tall.begin () + 16, 0.0f);
          float const sybc = std::accumulate (tall.begin () + 16, tall.end (), 0.0f);
          float const syb = std::accumulate (tall.begin () + 16, tall.begin () + 23, 0.0f);
          float const syc = std::accumulate (tall.begin () + 23, tall.end (), 0.0f);
          float const sync_abc = std::max ((sya + sycq + sybc) / 30.0f, (sya + sybc) / 21.0f);
          float const sy1 = (sycq + sybc) / 23.0f;
          float const sy2 = sybc / 14.0f;
          float const sync_bc = std::max (sy1, sy2);
          if (sy1 > sy2) lcq = true;
          lcq_out = lcq;
          return std::max (std::max (sync_abc, sync_bc), std::max ((sya + syb) / 14.0f, (sya + syc) / 14.0f));
        }

      float const sya = std::accumulate (tall.begin (), tall.begin () + 7, 0.0f);
      float const sybc = std::accumulate (tall.begin () + 16, tall.end (), 0.0f);
      float const syb = std::accumulate (tall.begin () + 16, tall.begin () + 23, 0.0f);
      float const syc = std::accumulate (tall.begin () + 23, tall.end (), 0.0f);
      float const sync_abc = (sya + sybc) / 21.0f;
      float const sync_bc = sybc / 14.0f;
      return std::max (std::max (sync_abc, sync_bc), std::max ((sya + syb) / 14.0f, (sya + syc) / 14.0f));
    }

  constexpr int nfos6 = 16;
  float ta = 0.0f, tb = 0.0f, tc = 0.0f, tcq = 0.0f;
  float t0a = 0.0f, t0b = 0.0f, t0c = 0.0f, t0cq = 0.0f;
  for (int n = 0; n <= 6; ++n)
    {
      int const k = j + jstrt + nssy * n;
      if (k > 0)
        {
          ta += s_at (i + nfos * icos7[static_cast<size_t> (n)], k);
          for (int ii = i; ii <= i + nfos6; ++ii) t0a += s_at (ii, k);
          t0a -= s_at (i + nfos * icos7[static_cast<size_t> (n)] + 1, k);
        }
      int const k36 = k + nssy36;
      if (k36 > 0 && k36 <= 372)
        {
          tb += s_at (i + nfos * icos7[static_cast<size_t> (n)], k36);
          for (int ii = i; ii <= i + nfos6; ++ii) t0b += s_at (ii, k36);
          t0b -= s_at (i + nfos * icos7[static_cast<size_t> (n)] + 1, k36);
        }
      int const k72 = k + nssy72;
      if (k72 <= 372)
        {
          tc += s_at (i + nfos * icos7[static_cast<size_t> (n)], k72);
          for (int ii = i; ii <= i + nfos6; ++ii) t0c += s_at (ii, k72);
          t0c -= s_at (i + nfos * icos7[static_cast<size_t> (n)] + 1, k72);
        }
    }
  for (int n = 7; n <= 15; ++n)
    {
      int const k = j + jstrt + nssy * n;
      if (k >= 1)
        {
          for (int ii = i; ii <= i + nfos6; ++ii) t0cq += s_at (ii, k);
          if (n < 15)
            {
              tcq += s_at (i, k);
              t0cq -= s_at (i, k + 1);
            }
          else
            {
              tcq += s_at (i + 2, k);
              t0cq -= s_at (i, k + 3);
            }
        }
    }

  float t1 = ta + tb + tc;
  float t01 = t0a + t0b + t0c;
  float t2 = t1 + tcq;
  float t02 = t01 + t0cq;
  t01 = (t01 - t1 * 2.0f) / 42.0f;
  if (t01 < 1.0e-8f) t01 = 1.0f;
  t02 = (t02 - t2 * 2.0f) / 60.0f;
  if (t02 < 1.0e-8f) t02 = 1.0f;
  float const syncf = std::max (t1 / (7.0f * t01), (t1 / 7.0f + tcq / 9.0f) / t02);
  bool lcq = ((t1 / 7.0f + tcq / 9.0f) / t02) > (t1 / (7.0f * t01));

  t1 = tb + tc;
  t01 = t0b + t0c;
  t2 = t1 + tcq;
  t02 = t01 + t0cq;
  t01 = (t01 - t1 * 2.0f) / 28.0f;
  if (t01 < 1.0e-8f) t01 = 1.0f;
  t02 = (t02 - t2 * 2.0f) / 46.0f;
  if (t02 < 1.0e-8f) t02 = 1.0f;
  float const syncs = std::max (t1 / (7.0f * t01), (t1 / 7.0f + tcq / 9.0f) / t02);
  bool const lcq2 = ((t1 / 7.0f + tcq / 9.0f) / t02) > (t1 / (7.0f * t01));

  t1 = ta + tb;
  t01 = t0a + t0b;
  t01 = (t01 - t1 * 2.0f) / 28.0f;
  if (t01 < 1.0e-8f) t01 = 1.0f;
  float const sync_ab = t1 / (7.0f * t01);

  t1 = ta + tc;
  t01 = t0a + t0c;
  t01 = (t01 - t1 * 2.0f) / 28.0f;
  if (t01 < 1.0e-8f) t01 = 1.0f;
  float const sync_ac = t1 / (7.0f * t01);

  lcq_out = (syncf > syncs) ? lcq : lcq2;
  return std::max (std::max (syncf, syncs), std::max (sync_ab, sync_ac));
}


#if defined(DECODIUM_FT8_SYNC_SSE2)
// Four adjacent frequency bins share the same rows. Each SIMD lane retains
// the scalar accumulation order; the final selection remains scalar.
void sync8var_four (float const* s,int nh1,int i,int j,float* scores,signed char* flags)
{
  constexpr int icos7[7]={3,1,4,0,6,5,2};
  __m128 ta=_mm_setzero_ps(),tb=ta,tc=ta,tcq=ta;
  __m128 t0a=ta,t0b=ta,t0c=ta,t0cq=ta;
  auto load=[&](int offset,int row){return _mm_loadu_ps(s+(i-1)+offset+nh1*(row-1));};
  auto accum=[&](__m128& sum,int row) {for(int off=0;off<=16;++off)sum=_mm_add_ps(sum,load(off,row));};
  for(int n=0;n<=6;++n) {
    int const k=j+12+4*n, off=2*icos7[n];
    if(k>0){ta=_mm_add_ps(ta,load(off,k));accum(t0a,k);t0a=_mm_sub_ps(t0a,load(off+1,k));}
    int const k36=k+144;
    if(k36>0 && k36<=372){tb=_mm_add_ps(tb,load(off,k36));accum(t0b,k36);t0b=_mm_sub_ps(t0b,load(off+1,k36));}
    int const k72=k+288;
    if(k72<=372){tc=_mm_add_ps(tc,load(off,k72));accum(t0c,k72);t0c=_mm_sub_ps(t0c,load(off+1,k72));}
  }
  for(int n=7;n<=15;++n) {
    int const k=j+12+4*n;
    if(k>=1) {
      accum(t0cq,k);
      if(n<15){tcq=_mm_add_ps(tcq,load(0,k));t0cq=_mm_sub_ps(t0cq,load(0,k+1));}
      else {tcq=_mm_add_ps(tcq,load(2,k));t0cq=_mm_sub_ps(t0cq,load(0,k+3));}
    }
  }
  alignas(16) float va[4],vb[4],vc[4],vcq[4],v0a[4],v0b[4],v0c[4],v0cq[4];
  _mm_store_ps(va,ta);_mm_store_ps(vb,tb);_mm_store_ps(vc,tc);_mm_store_ps(vcq,tcq);
  _mm_store_ps(v0a,t0a);_mm_store_ps(v0b,t0b);_mm_store_ps(v0c,t0c);_mm_store_ps(v0cq,t0cq);
  for(int lane=0;lane<4;++lane) {
    float ta=va[lane],tb=vb[lane],tc=vc[lane],tcq=vcq[lane];
    float t0a=v0a[lane],t0b=v0b[lane],t0c=v0c[lane],t0cq=v0cq[lane];
    bool lcq_out=false;
    auto finish=[&]() -> float {
  float t1 = ta + tb + tc;
  float t01 = t0a + t0b + t0c;
  float t2 = t1 + tcq;
  float t02 = t01 + t0cq;
  t01 = (t01 - t1 * 2.0f) / 42.0f;
  if (t01 < 1.0e-8f) t01 = 1.0f;
  t02 = (t02 - t2 * 2.0f) / 60.0f;
  if (t02 < 1.0e-8f) t02 = 1.0f;
  float const syncf = std::max (t1 / (7.0f * t01), (t1 / 7.0f + tcq / 9.0f) / t02);
  bool lcq = ((t1 / 7.0f + tcq / 9.0f) / t02) > (t1 / (7.0f * t01));

  t1 = tb + tc;
  t01 = t0b + t0c;
  t2 = t1 + tcq;
  t02 = t01 + t0cq;
  t01 = (t01 - t1 * 2.0f) / 28.0f;
  if (t01 < 1.0e-8f) t01 = 1.0f;
  t02 = (t02 - t2 * 2.0f) / 46.0f;
  if (t02 < 1.0e-8f) t02 = 1.0f;
  float const syncs = std::max (t1 / (7.0f * t01), (t1 / 7.0f + tcq / 9.0f) / t02);
  bool const lcq2 = ((t1 / 7.0f + tcq / 9.0f) / t02) > (t1 / (7.0f * t01));

  t1 = ta + tb;
  t01 = t0a + t0b;
  t01 = (t01 - t1 * 2.0f) / 28.0f;
  if (t01 < 1.0e-8f) t01 = 1.0f;
  float const sync_ab = t1 / (7.0f * t01);

  t1 = ta + tc;
  t01 = t0a + t0c;
  t01 = (t01 - t1 * 2.0f) / 28.0f;
  if (t01 < 1.0e-8f) t01 = 1.0f;
  float const sync_ac = t1 / (7.0f * t01);

  lcq_out = (syncf > syncs) ? lcq : lcq2;
  return std::max (std::max (syncf, syncs), std::max (sync_ab, sync_ac));
    };
    scores[lane]=finish();flags[lane]=lcq_out ? 1 : 0;
  }
}
#endif

}

namespace decodium::prime8 {
namespace {
#if (defined(__GNUC__) || defined(__clang__)) && !defined(__FAST_MATH__) \
  && ((defined(__aarch64__) && defined(__ARM_NEON) && defined(__clang__)) \
      || (defined(__x86_64__) && defined(__SSE2__) && !defined(__FMA__)))
using Patterns = std::array<std::array<Complex, 32>, 7>;

// Same 11 frequency probes as ftx_ft8_a7_search_initial_c, always at 200 Hz.
auto const& frequencyPatterns ()
{
  static auto const table = [] {
    std::array<Patterns, 11> result;
    for (int step = -5; step <= 5; ++step)
      {
        std::array<Complex, 32> tweak;
        float const increment = 2.f * kPi * (step * .5f) * (1.f / 200.f);
        float phase = 0;
        for (auto& sample : tweak)
          {
            sample = {std::cos (phase), std::sin (phase)};
            phase = std::fmod (phase + increment, 2.f * kPi);
          }
        for (int s = 0; s < 7; ++s)
          result[step+5][s] = apply_tweak (sync8_patterns ()[s], tweak.data (), true);
      }
    return result;
  }();
  return table;
}

constexpr int validSamples = 2812;
constexpr int blockStride = 36 * 32;

float scoreLane (projection::Symbols const& z, int start)
{
  if (start >= 0 && start + 79*32 <= validSamples)
    return static_cast<float> (ft8_v19_score (z));

  // sync8_metric omits the entire 32-sample symbol at a partial edge.
  float sum = 0;
  for (int i = 0; i < 7; ++i)
    {
      float power[3] {};
      for (int g = 0; g < 3; ++g)
        {
          int const first = start + g*blockStride + 32*i;
          if (first >= 0 && first+32 <= validSamples)
            power[g] = std::norm (z[g][i]);
        }
      sum += power[0] + power[1] + power[2];
    }
  return sum;
}

// Each vector lane follows one candidate through all 32 complex products.
// Transpose only the three Costas blocks and their timing margins. A separate
// pack for the frequency search follows each lane's own winning time.
template<typename V>
__attribute__((always_inline)) inline void searchLanes (Baseband* group, bool refine)
{
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
  constexpr int width = sizeof (V) / sizeof (float);
  struct Samples { V re, im; };
  Samples data[3][7*32 + 20];
  for (int phase = 0; phase < (refine ? 1 : 2); ++phase)
    {
      bool const frequency = phase == 1;
      int const radius = frequency ? 5 : (refine ? 4 : 10);
      int const pad = frequency ? 0 : radius;
      int centre[width], best[width] {};
      float maximum[width] {};
      for (int lane = 0; lane < width; ++lane)
        {
          centre[lane] = group[lane].start;
          if (refine) best[lane] = centre[lane];
        }
      for (int g = 0; g < 3; ++g)
        for (int j = 0; j < 7*32 + 2*pad; ++j)
          {
            V real {}, imag {};
            for (int lane = 0; lane < width; ++lane)
              {
                int const index = centre[lane] + g*blockStride + j - pad;
                if (index >= 0 && index < validSamples)
                  {
                    auto const z = group[lane].samples[index];
                    real[lane] = z.real ();
                    imag[lane] = z.imag ();
                  }
              }
            data[g][j] = {real, imag};
          }

      for (int step = -radius; step <= radius; ++step)
        {
          int const lag = frequency ? 0 : step;
          auto const& patterns = frequency ? frequencyPatterns ()[step+5] : sync8_patterns ();
          projection::Symbols matched[width];
          for (int i = 0; i < 7; ++i)
            {
              V re[3] {}, im[3] {};
              for (int j = 0; j < 32; ++j)
                {
                  float const c = patterns[i][j].real (), s = -patterns[i][j].imag ();
                  for (int g = 0; g < 3; ++g)
                    {
                      auto const& x = data[g][i*32 + pad + lag + j];
                      re[g] += x.re*c - x.im*s;
                      im[g] += x.im*c + x.re*s;
                    }
                }
              for (int lane = 0; lane < width; ++lane)
                for (int g = 0; g < 3; ++g)
                  matched[lane][g][i] = Complex (re[g][lane], im[g][lane]);
            }
          for (int lane = 0; lane < width; ++lane)
            {
              int const start = centre[lane] + lag;
              float const score = scoreLane (matched[lane], start);
              if (score > maximum[lane])
                {
                  maximum[lane] = score;
                  best[lane] = frequency ? step : start;
                }
            }
        }
      for (int lane = 0; lane < width; ++lane)
        {
          if (frequency) group[lane].offset = best[lane] * .5f;
          else group[lane].start = best[lane];
          if (refine) group[lane].score = maximum[lane];
        }
    }
}

using Float4 = float __attribute__((vector_size(16)));
void search4 (Baseband* group, bool refine) { searchLanes<Float4> (group, refine); }

#if defined(__x86_64__)
using Float8 = float __attribute__((vector_size(32)));
__attribute__((target("avx"))) void searchAvx (Baseband* group, bool refine)
{
  searchLanes<Float8> (group, refine);
}
__attribute__((target("avx2"))) void searchAvx2 (Baseband* group, bool refine)
{
  searchLanes<Float8> (group, refine);
}
#endif
#endif
} // namespace

Batch syncBatch ()
{
#if (defined(__GNUC__) || defined(__clang__)) && !defined(__FAST_MATH__)
#if defined(__x86_64__) && defined(__SSE2__) && !defined(__FMA__)
  if (__builtin_cpu_supports ("avx2")) return {8, searchAvx2, "AVX2"};
  if (__builtin_cpu_supports ("avx")) return {8, searchAvx, "AVX"};
  return {4, search4, "SSE2"};
#elif defined(__aarch64__) && defined(__ARM_NEON) && defined(__clang__)
  return {4, search4, "NEON"};
#endif
#endif
  return {1, nullptr, "scalar"};
}
} // namespace decodium::prime8

extern "C" void ftx_sync2d_c (Complex const* cd0, int np, int i0,
                               Complex const* ctwk, int itwk, float* sync)
{
  *sync = sync4_metric (cd0, np, i0, ctwk, itwk != 0);
}

// FT8 V19 likelihood adapted to four groups of four symbols. Keep
// native FT2/FT4 templates and the fine carrier search. Marginalize
// unknown symbol phase slopes when ranking the five timing candidates.
static double short_phase_score (Complex const* x, Sync4Templates const& tpl, bool irregular)
{
  using Terms = std::array<double, 17>;
  using Rotations = decodium::prime8::projection::Rotations;
  static Rotations const regular (uniform_slopes), riemann (riemann_slopes);
  auto const& rot = irregular ? riemann : regular;
  Terms mag[4] {}, weight {}, commonWeight {};
  for (int k = 0; k < 17; ++k)
    {
      bool const edge = k == 0 || k == 16;
      double const p = irregular ? riemann_cell_widths[k] / 2 : (edge ? 0.5 : 1.) / 16;
      weight[k] = std::log (p);
      commonWeight[k] = std::log (0.8 * (irregular ? p : 1./17) + (edge ? 0.1 : 0.));
    }
  for (int g = 0; g < 4; ++g)
    {
      Complex symbols[4] {};
      for (int i = 0; i < 64; ++i)
        symbols[i/16] += x[33*32*g + 2*i] * std::conj ((*tpl.ref[g])[i]);
      for (int k = 0; k < 17; ++k)
        {
          Complex z {};
          for (int t = 0; t < 4; ++t)
            z += symbols[t] * Complex (rot.re[t][k], rot.im[t][k]);
          mag[g][k] = std::abs (z) / 4.; // 16 samples per symbol, unit RMS input
        }
    }
  std::array<double, 3> likelihood {};
  for (int a = 0; a < 3; ++a)
    {
      Terms joint {}, chain {};
      double independent = 0;
      for (int g = 0; g < 4; ++g)
        {
          Terms marginal {};
          double const previous = g ? log_sum_exp (chain) : 0.;
          for (int k = 0; k < 17; ++k)
            {
              double const f = log_i0 (2 * amplitudes[a] * mag[g][k]);
              marginal[k] = f + weight[k];
              joint[k] += f;
              // With probability 1/2 retain the previous slope, else redraw.
              chain[k] = g ? f + log_sum_exp (std::array<double,2> {{
                  chain[k], previous + weight[k]}}) - std::log (2.) : marginal[k];
            }
          independent += log_sum_exp (marginal);
        }
      double const aligned = joint[8];
      for (int k = 0; k < 17; ++k) joint[k] += commonWeight[k];
      likelihood[a] = std::log (amplitude_prior[a]) - 16 * amplitudes[a] * amplitudes[a]
        + log_sum_exp (std::array<double,4> {{std::log (0.31) + aligned,
            std::log (0.48) + log_sum_exp (joint), std::log (0.18) + independent,
            std::log (0.03) + log_sum_exp (chain)}});
    }
  return log_sum_exp (likelihood);
}

// Estimate residual carrier and timing on known symbols only. Each
// group has its own unknown phase. Preserve the original window and LLRs
// if the new alignment fails the mode's synchronization checks.
prime_short::Correction prime_short::refine (Complex const* base, int count, int start,
    float rate, Metric metric, float scale, int quality, std::array<float, 174>& llr)
{
  constexpr int length = 103 * 32;
  if (!base || start < 0 || start > count - length) return {};
  auto const flag = prime_profile::option("DECODIUM_PRIME_REFINE");
  if (flag && flag[0] == '0') return {};
  Sync4Templates const original (nullptr, false);
  float best = sync4_metric_templates (base, count, start, original);
  Correction chosen;
  auto const variant = prime_profile::option("DECODIUM_PRIME_SHORT_GRID", "uniform");
  bool const adaptive = variant && (std::strcmp (variant, "uniform") == 0
                                   || std::strcmp (variant, "riemann") == 0);
  bool const irregular = adaptive && variant[0] == 'r';
  std::array<float, 5> peaks {}, offsets {};
  for (float hz : {0.f, -0.25f, 0.25f, -0.5f, 0.5f, -1.f, 1.f})
    {
      std::array<Complex, 64> tweak {};
      Complex const step = std::polar (1.f, 4.f * kPi * hz / rate);
      tweak[0] = 1.f;
      for (int i = 1; i < 64; ++i) tweak[i] = tweak[i-1] * step;
      Sync4Templates const tpl (tweak.data (), true);
      for (int dt : {0, -1, 1, -2, 2})
        {
          int pos = start + dt;
          if (pos < 0 || pos > count - length) continue;
          float score = sync4_metric_templates (base, count, pos, tpl);
          if (score > peaks[dt+2]) { peaks[dt+2] = score; offsets[dt+2] = hz; }
          if (score > best) { best = score; chosen = {dt, hz}; }
        }
    }
  if (adaptive)
    {
      double maximum = -1.e100;
      for (int dt : {0, -1, 1, -2, 2})
        {
          if (!(peaks[dt+2] > 0.f)) continue;
          float hz = offsets[dt+2];
          std::array<Complex, 64> tweak {};
          for (int i = 0; i < 64; ++i)
            tweak[i] = std::polar (1.f, 4.f * kPi * hz * i / rate);
          Sync4Templates const tpl (tweak.data (), true);
          double score = short_phase_score (base + start + dt, tpl, irregular);
          if (score > maximum) { maximum = score; chosen = {dt, hz}; }
        }
    }
  if (!chosen.samples && !chosen.hz) return {};
  std::array<Complex, length> corrected {};
  Complex const step = std::polar (1.f, -2.f * kPi * chosen.hz / rate);
  Complex phase {1.f, 0.f};
  for (int i = 0; i < length; ++i)
    {
      corrected[i] = base[start + chosen.samples + i] * phase;
      phase *= step;
    }
  std::array<float, 206 * 3> metrics {};
  int bad = 0;
  metric (corrected.data (), metrics.data (), &bad);
  if (bad) return {};
  constexpr int expected[4][8] = {{0,0,0,1,1,0,1,1},{0,1,0,0,1,1,1,0},
                                  {1,1,1,0,0,1,0,0},{1,0,1,1,0,0,0,1}};
  int matches = 0;
  for (int g = 0; g < 4; ++g)
    for (int i = 0; i < 8; ++i)
      matches += (metrics[66*g+i] >= 0.f) == expected[g][i];
  if (matches < quality) return {};
  std::array<float, 174> columns[3] {};
  for (int c = 0; c < 3; ++c)
    for (int i = 0; i < 174; ++i)
      columns[c][i] = scale * metrics[206*c + 8 + i + 8*(i/58)];
  llr = consensus (columns[0], columns[1], columns[2]);
  if (prime_profile::option("DECODIUM_PRIME_SHORT_TRACE", nullptr))
    std::fprintf (stderr, "PrimeRefine dt_samples=%d hz=%.2f sync=%d->%d\n",
                  chosen.samples, chosen.hz, quality, matches);
  return chosen;
}

// FT2/FT4 use four groups of four symbols. Project each matched group
// onto a shared phase slope, allowing independent initial phases. Keep
// the original score for all downstream quality and subtraction gates.
bool prime_short::retry (Complex const* samples, int count, int start,
                         Complex const* tweak, float score, float threshold,
                         int& remaining)
{
  if (remaining <= 0 || !(score >= 0.9f * threshold && score < threshold)
      || start < 0 || start > count - 103 * 32) return false;
  --remaining;
  if (prime_profile::option("DECODIUM_PRIME_SHORT_TRACE", nullptr))
    std::fprintf (stderr, "PrimeShort attempt\n");
  Sync4Templates const tpl (tweak, true);
  Complex symbols[4][4] {};
  for (int g = 0; g < 4; ++g)
    for (int i = 0; i < 64; ++i)
      symbols[g][i / 16] += samples[start + g * 33 * 32 + 2 * i]
                            * std::conj ((*tpl.ref[g])[i]);

  // Symmetric residual slopes in radians per symbol. Require support
  // from three groups and blend with the ordinary coherent metric.
  static auto const rotations = [] {
    std::array<std::array<Complex, 4>, 8> table {};
    for (int k = 0; k < 8; ++k)
      for (int s = 0; s < 4; ++s)
        table[k][s] = std::polar (1.f, (k < 4 ? k - 4 : k - 3) * 0.25f * s);
    return table;
  } ();
  for (auto const& rotation : rotations)
    {
      float total = 0.f, weakest = 1.e30f;
      int support = 0;
      for (auto const& group : symbols)
        {
          Complex z {};
          for (int s = 0; s < 4; ++s) z += group[s] * rotation[s];
          float const magnitude = std::abs (z) / 64.f;
          total += magnitude;
          weakest = std::min (weakest, magnitude);
          if (magnitude >= threshold / 6.f) ++support;
        }
      if (support >= 3 && 0.5f * (score + total - weakest) >= threshold)
        {
          if (prime_profile::option("DECODIUM_PRIME_SHORT_TRACE", nullptr))
            std::fprintf (stderr, "PrimeShort admitted\n");
          return true;
        }
    }
  return false;
}

// FT2 RX only. Reward pairs of matching groups without requiring phase
// continuity across the payload. Normalize locally to limit burst interference.
extern "C" int ftx_ft2_primesync_peak_c (Complex const* samples, int np, int lo, int hi)
{
  Sync4Templates const tpl (nullptr, false);
  float best = 0.f;
  int pos = -1;
  hi = std::min (hi, np - 103 * 32);
  for (int t = std::max (lo, 0); t <= hi; ++t)
    {
      float sum = 0.f, pairs = 0.f;
      for (int g = 0; g < 4; ++g)
        {
          Complex z {};
          float energy = 0.f;
          for (int i = 0; i < 64; ++i)
            {
              auto const x = samples[t + g * 33 * 32 + 2*i];
              z += x * std::conj ((*tpl.ref[g])[i]);
              energy += std::norm (x);
            }
          float const match = energy > 0.f ? std::norm (z) / (64.f * energy) : 0.f;
          pairs += sum * match;
          sum += match;
        }
      if (pairs > best) { best = pairs; pos = t; }
    }
  return pos;
}

// FT2 only. Test a common phase across all four groups at the RX bin.
extern "C" int ftx_ft2_costas_peak_c (Complex const* samples, int np, int lo, int hi)
{
  Sync4Templates const tpl (nullptr, false);
  // Average the four tone references for unknown data. Sum the three
  // data blocks before applying this template, without assuming any bits.
  static auto const meanTone = [] {
    std::array<Complex, 16> values {};
    for (int i = 0; i < 16; ++i)
      for (int tone = 0; tone < 4; ++tone)
        values[i] += std::polar (0.25f, -2.f * kPi * i * tone / 16.f);
    return values;
  } ();
  float best = 0.f;
  int pos = -1;
  hi = std::min (hi, np - 103 * 32);
  std::array<Complex, 16> blocks {};
  int const begin = std::max (lo, 0);
  if (begin > hi) return -1;
  auto dataSum = [&] (int start) {
    Complex sum {};
    for (int g = 0; g < 3; ++g)
      for (int s = 4; s < 33; ++s)
        sum += samples[start + (33*g + s) * 32];
    return sum;
  };
  // Advancing by two samples reuses 15 of the 16 data sums.
  for (int i = 0; i < 15; ++i) blocks[i] = dataSum (begin + 2*i);
  for (int t = begin; t <= hi; t += 2)
    {
      int const head = ((t - begin) / 2) % 16;
      blocks[(head + 15) % 16] = dataSum (t + 30);
      Complex z {};
      for (int i = 0; i < 16; ++i) z += blocks[(head+i)%16] * meanTone[i];
      for (int g = 0; g < 4; ++g)
        for (int i = 0; i < 64; ++i)
          z += samples[t + g * 33 * 32 + 2*i] * std::conj ((*tpl.ref[g])[i]);
      float const power = std::norm (z);
      if (power > best) { best = power; pos = t; }
    }
  return pos;
}

// Best FT2 sync over a range of start offsets for one frequency tweak: same result as calling
// ftx_sync2d_c for every offset and keeping the first strict maximum, with the tweaked templates built
// once. Start offsets can be negative, so "nothing found" is signalled by *sync_best staying at -1e30
// (below any real metric), never by *ibest. With `share`, also the share of every offset (see
// sync4_share and Detector/FtxSyncShare.hpp).
extern "C" void ftx_sync2d_scan_share_c (Complex const* cd0, int np, int ibmin, int ibmax, int ibstp,
                                          Complex const* ctwk, int itwk, float* sync_best, int* ibest,
                                          float const* energy, float* share)
{
  Sync4Templates const tpl (ctwk, itwk != 0);
  float best = -1.0e30f;
  int best_i = -1;
  int i0 = ibmin;
  auto take = [&] (int i, Sync4Powers const& p) {
    float const sync = sync4_sum (p);
    if (sync > best)
      {
        best = sync;
        best_i = i;
      }
    if (share) *share++ = sync4_share (p, np, i, energy);
  };
#if defined(DECODIUM_FT2_FT4_SYNC_SSE2)
  // Four independent start offsets share each template. Each SIMD lane keeps
  // the original accumulation order; unusual/nonfinite values use scalar.
  auto fourPowers = [&] (int start, std::array<Complex, 64> const& pattern, float* output) {
    __m128 re = _mm_setzero_ps ();
    __m128 im = _mm_setzero_ps ();
    for (int i = 0; i < 64; ++i)
      {
        int const p = start + 2 * i;
        __m128 const ar = _mm_set_ps (cd0[p + 3 * ibstp].real (), cd0[p + 2 * ibstp].real (),
                                      cd0[p + ibstp].real (), cd0[p].real ());
        __m128 const ai = _mm_set_ps (cd0[p + 3 * ibstp].imag (), cd0[p + 2 * ibstp].imag (),
                                      cd0[p + ibstp].imag (), cd0[p].imag ());
        __m128 const br = _mm_set1_ps (pattern[i].real ());
        __m128 const bi = _mm_set1_ps (-pattern[i].imag ());
        re = _mm_add_ps (re, _mm_sub_ps (_mm_mul_ps (ar, br), _mm_mul_ps (ai, bi)));
        im = _mm_add_ps (im, _mm_add_ps (_mm_mul_ps (ar, bi), _mm_mul_ps (ai, br)));
      }
    alignas(16) float rr[4], ii[4];
    _mm_store_ps (rr, re);
    _mm_store_ps (ii, im);
    for (int j = 0; j < 4; ++j)
      {
        if (!std::isfinite (rr[j]) || !std::isfinite (ii[j])) return false;
        output[j] = std::abs (Complex (rr[j], ii[j])) * (1.0f / 64.0f);
      }
    return true;
  };
  // FT2's real bounds are small and the step is 1 or 4. The conservative
  // guard keeps integer arithmetic and all four loads in range.
  if (ibstp > 0 && ibstp <= 1024 && np >= 3296 && np <= 10000000
      && ibmin >= -10000 && ibmax <= 10000000)
    {
      for (; i0 + 3 * ibstp <= ibmax; i0 += 4 * ibstp)
        {
          float powers[4][4];
          bool finite = true;
          for (int k = 0; k < 4 && finite; ++k)
            {
              // At a slot boundary only the clipped Costas group needs
              // scalar handling. Other groups still have four full windows.
              int const start = i0 + k * 33 * 32;
              if (start >= 0 && start + 3 * ibstp + 127 < np)
                finite = fourPowers (start, *tpl.ref[k], powers[k]);
              else
                for (int j = 0; j < 4; ++j)
                  powers[k][j] = sync4_power (cd0, np, start + j * ibstp,
                                              *tpl.ref[k], k == 0, k == 3);
            }
          for (int j = 0; j < 4; ++j)
            take (i0 + j * ibstp, finite ? Sync4Powers {powers[0][j], powers[1][j], powers[2][j], powers[3][j]}
                                         : sync4_powers (cd0, np, i0 + j * ibstp, tpl));
        }
    }
#endif
  for (; i0 <= ibmax; i0 += ibstp) take (i0, sync4_powers (cd0, np, i0, tpl));
  *sync_best = best;
  *ibest = best_i;
}

extern "C" void ftx_sync2d_scan_c (Complex const* cd0, int np, int ibmin, int ibmax, int ibstp,
                                    Complex const* ctwk, int itwk, float* sync_best, int* ibest)
{
  ftx_sync2d_scan_share_c (cd0, np, ibmin, ibmax, ibstp, ctwk, itwk, sync_best, ibest, nullptr, nullptr);
}

extern "C" void ftx_sync4d_c (Complex const* cd0, int np, int i0,
                               Complex const* ctwk, int itwk, float* sync)
{
  *sync = sync4_metric (cd0, np, i0, ctwk, itwk != 0);
}

extern "C" void ftx_sync4d_ref_c (Complex const* cd0, int np, int i0,
                                   Complex const* ctwk, int itwk, float* sync)
{
  ftx_sync4d_c (cd0, np, i0, ctwk, itwk, sync);
}

extern "C" void ftx_sync8d_c (Complex const* cd0, int np, int i0,
                               Complex const* ctwk, int itwk, float* sync)
{
  *sync = sync8_metric (cd0, np, i0, ctwk, itwk != 0);
}

extern "C" void sync8d_ (Complex const* cd0, int* i0, Complex const* ctwk, int* itwk, float* sync)
{
  if (!i0 || !itwk || !sync)
    {
      return;
    }

  ftx_sync8d_c (cd0, 2812, *i0, ctwk, *itwk, sync);
}

extern "C" void ftx_sync8var_scan_c (float const* s, int nh1, int nhsym, int iaw, int ibw,
                                     int jzb, int jzt, int ipass, int lagcc, int lagccbail,
                                     float* sync2d, signed char* syncq)
{
  (void) nhsym;
  std::fill_n (sync2d, nh1 * (jzt - jzb + 1), 0.0f);
  std::fill_n (syncq, nh1 * (jzt - jzb + 1), 0);

  for (int j = jzb; j <= jzt; ++j)
    {
      int i=iaw;
#if defined(DECODIUM_FT8_SYNC_SSE2)
      if ((!lagcc || lagccbail) && iaw >= 1 && ibw >= iaw && ibw <= nh1
          && j >= -62 && j <= 62 && nh1 >= 20 && nh1 <= 100000 && nhsym >= 372)
        for (; i + 3 <= ibw && i + 19 <= nh1; i += 4) {
          float vals[4];signed char flags[4];
          sync8var_four(s,nh1,i,j,vals,flags);
          for(int k=0;k<4;++k) {
            size_t idx=static_cast<size_t>((i+k-1)+nh1*(j-jzb));
            sync2d[idx]=vals[k];syncq[idx]=flags[k];
          }
        }
#endif
      for (; i <= ibw; ++i)
        {
          bool lcq = false;
          float const value = sync8var_scan_metric (s, nh1, i, j, ipass, lagcc != 0, lagccbail != 0, lcq);
          size_t const offset = static_cast<size_t> ((i - 1) + nh1 * (j - jzb));
          sync2d[offset] = value;
          syncq[offset] = lcq ? 1 : 0;
        }
    }
}

extern "C" void ftx_sync8dvar_c (Complex const* cd0, int i0, Complex const* ctwk, int itwk,
                                 int ipass, int lastsync, int iqso, int lcq,
                                 int lcallsstd, int lcqcand, Complex const* csync,
                                 Complex const* csynce, Complex const* csyncsd,
                                 Complex const* csyncsdcq, Complex const* csynccq,
                                 float* sync)
{
  *sync = 0.0f;
  std::array<Complex, 7> zt1 {};
  std::array<Complex, 7> zt2 {};
  std::array<Complex, 7> zt3 {};

  for (int i = 0; i <= 6; ++i)
    {
      int const i1 = i0 + i * 32;
      int const i2 = i1 + 1152;
      int const i3 = i1 + 2304;
      std::array<Complex, 32> pattern {};
      for (int k = 1; k <= 32; ++k)
        {
          pattern[static_cast<size_t> (k - 1)] = pattern_at (csync, 7, i, k);
          if (itwk == 1) pattern[static_cast<size_t> (k - 1)] *= ctwk[k - 1];
        }
      for (int k = 0; k < 32; ++k)
        {
          zt1[static_cast<size_t> (i)] += cd0_at (cd0, i1 + k) * std::conj (pattern[static_cast<size_t> (k)]);
          zt2[static_cast<size_t> (i)] += cd0_at (cd0, i2 + k) * std::conj (pattern[static_cast<size_t> (k)]);
          zt3[static_cast<size_t> (i)] += cd0_at (cd0, i3 + k) * std::conj (pattern[static_cast<size_t> (k)]);
        }
    }

  if (ipass == 1 || ipass == 5 || ipass == 9 || ipass == 2 || ipass == 6 || ipass == 7)
    {
      for (int i = 0; i <= 6; ++i)
        {
          *sync += metric_value (zt1[static_cast<size_t> (i)], ipass, lastsync != 0);
          *sync += metric_value (zt2[static_cast<size_t> (i)], ipass, lastsync != 0);
          *sync += metric_value (zt3[static_cast<size_t> (i)], ipass, lastsync != 0);
        }
    }
  else
    {
      for (int i = 0; i <= 6; ++i)
        {
          Complex const z1 = (i < 6) ? (zt1[static_cast<size_t> (i)] + zt1[static_cast<size_t> (i + 1)]) / 2.0f : zt1[static_cast<size_t> (i)];
          Complex const z2 = (i < 6) ? (zt2[static_cast<size_t> (i)] + zt2[static_cast<size_t> (i + 1)]) / 2.0f : zt2[static_cast<size_t> (i)];
          Complex const z3 = (i < 6) ? (zt3[static_cast<size_t> (i)] + zt3[static_cast<size_t> (i + 1)]) / 2.0f : zt3[static_cast<size_t> (i)];
          *sync += metric_value (z1, ipass, lastsync != 0);
          *sync += metric_value (z2, ipass, lastsync != 0);
          *sync += metric_value (z3, ipass, lastsync != 0);
        }
    }

  if (itwk == 1 && lcqcand != 0 && iqso == 1)
    {
      for (int i = 0; i <= 7; ++i)
        {
          Complex z4 {};
          for (int k = 1; k <= 32; ++k)
            {
              Complex pattern = pattern_at (csynccq, 8, i, k) * ctwk[k - 1];
              int const i4 = i0 + (i + 7) * 32 + (k - 1);
              z4 += cd0_at (cd0, i4) * std::conj (pattern);
            }
          Complex const z_eff = (ipass == 3 || ipass == 4 || ipass == 8) && i < 7 ? z4 / 2.0f : z4;
          *sync += metric_value (z_eff, ipass, false);
        }
    }

  if (lastsync == 0)
    {
      if (((iqso > 1 && iqso < 4) && lcallsstd != 0) || (iqso == 4 && lcq == 0))
        {
          Complex const* extra = (iqso == 4 && lcq == 0) ? csyncsd : csynce;
          for (int i = 0; i <= 18; ++i)
            {
              Complex z4 {};
              for (int k = 1; k <= 32; ++k)
                {
                  Complex pattern = pattern_at (extra, 19, i, k);
                  if (itwk == 1) pattern *= ctwk[k - 1];
                  int const i4 = i0 + (i + 7) * 32 + (k - 1);
                  z4 += cd0_at (cd0, i4) * std::conj (pattern);
                }
              Complex const z_eff = (ipass == 2 || ipass == 6 || ipass == 7) && i < 18 ? z4 / 2.0f : z4;
              *sync += metric_value (z_eff, ipass, false);
            }
        }

      if (iqso == 4 && lcq != 0)
        {
          for (int i = 0; i <= 57; ++i)
            {
              Complex z4 {};
              for (int k = 1; k <= 32; ++k)
                {
                  Complex pattern = pattern_at (csyncsdcq, 58, i, k);
                  if (itwk == 1) pattern *= ctwk[k - 1];
                  int const slot = (i < 29) ? (i + 7) : (i + 14);
                  int const i4 = i0 + slot * 32 + (k - 1);
                  z4 += cd0_at (cd0, i4) * std::conj (pattern);
                }
              *sync += metric_value (z4, ipass, false);
            }
        }
    }
}
