#include "ThreadObject.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <complex>
#include <limits>
#include <memory>
#include <vector>

#include <fftw3.h>

#include "Detector/FftCompat.hpp"
#include "Detector/FtxFastMath.hpp"

namespace
{

using Complex = std::complex<float>;

constexpr float kTiny = 1.0e-30f;

template <typename T>
T clamp_value (T value, T lo, T hi)
{
  return std::max (lo, std::min (hi, value));
}

struct ComplexFft32
{
  ComplexFft32 ()
    : in (reinterpret_cast<fftwf_complex*> (fftwf_malloc (sizeof (fftwf_complex) * 32))),
      out (reinterpret_cast<fftwf_complex*> (fftwf_malloc (sizeof (fftwf_complex) * 32))),
      plan (nullptr)
  {
    if (in && out)
      {
        plan = decodium::fft_compat::plan_dft_1d (32, in, out, FFTW_FORWARD, FFTW_ESTIMATE);
      }
  }

  ~ComplexFft32 ()
  {
    if (plan)
      {
        decodium::fft_compat::destroy_plan (plan);
      }
    if (out)
      {
        fftwf_free (out);
      }
    if (in)
      {
        fftwf_free (in);
      }
  }

  bool valid () const
  {
    return in && out && plan;
  }

  fftwf_complex* in;
  fftwf_complex* out;
  fftwf_plan plan;
};

ComplexFft32& fft32 ()
{
  // FFTW teardown can race macOS/OpenMP TLS finalization during application
  // shutdown. Keep this tiny per-thread workspace alive until process exit
  // instead of destroying its FFTW plan from a late thread_local destructor.
  static thread_local auto* instance = new ComplexFft32;
  return *instance;
}

inline float abs2 (Complex const& value)
{
  return std::norm (value);
}

inline float abs1 (Complex const& value)
{
  return std::abs (value);
}

inline float& bm_at (float* bitmetrics, int rows, int row, int col)
{
  return bitmetrics[row + rows * col];
}

// Troncamento a intero del demodulatore storico (tipizzazione implicita del
// Fortran). Un valore fuori dal campo di int, o non finito, non si puo'
// convertire: prima era comportamento indefinito, ora satura (NaN da' zero).
// Per ogni valore rappresentabile il risultato e' quello di prima.
inline std::int64_t ft2_legacy_trunc (float value)
{
  if (value >= 2147483648.0f)
    {
      return std::numeric_limits<std::int32_t>::max ();
    }
  if (value <= -2147483648.0f)
    {
      return std::numeric_limits<std::int32_t>::min ();
    }
  if (value != value)
    {
      return 0;
    }
  return static_cast<std::int32_t> (value);
}

float ft2_legacy_equalized_beta (std::array<std::array<float, 4>, 103> const& pwr_eq,
                                 float* noise_var_eq_out = nullptr)
{
  static std::array<int, 4> const icos4a {{0, 1, 3, 2}};
  static std::array<int, 4> const icos4b {{1, 0, 2, 3}};
  static std::array<int, 4> const icos4c {{2, 3, 1, 0}};
  static std::array<int, 4> const icos4d {{3, 2, 0, 1}};

  std::int64_t noise_sum_eq = 0;
  int nnoise_eq = 0;
  for (int k = 0; k < 4; ++k)
    {
      for (int itone = 0; itone < 4; ++itone)
        {
          if (itone != icos4a[static_cast<size_t> (k)])
            {
              noise_sum_eq += ft2_legacy_trunc (pwr_eq[static_cast<size_t> (k)][static_cast<size_t> (itone)]);
              ++nnoise_eq;
            }
          if (itone != icos4b[static_cast<size_t> (k)])
            {
              noise_sum_eq += ft2_legacy_trunc (pwr_eq[static_cast<size_t> (k + 33)][static_cast<size_t> (itone)]);
              ++nnoise_eq;
            }
          if (itone != icos4c[static_cast<size_t> (k)])
            {
              noise_sum_eq += ft2_legacy_trunc (pwr_eq[static_cast<size_t> (k + 66)][static_cast<size_t> (itone)]);
              ++nnoise_eq;
            }
          if (itone != icos4d[static_cast<size_t> (k)])
            {
              noise_sum_eq += ft2_legacy_trunc (pwr_eq[static_cast<size_t> (k + 99)][static_cast<size_t> (itone)]);
              ++nnoise_eq;
            }
        }
    }

  int noise_var_eq = 0;
  if (nnoise_eq > 0)
    {
      noise_var_eq = static_cast<int> (ft2_legacy_trunc (static_cast<float> (noise_sum_eq)
                                       / std::max (1.0f, static_cast<float> (nnoise_eq))));
    }
  if (static_cast<float> (noise_var_eq) < 1.0e-10f)
    {
      noise_var_eq = static_cast<int> (1.0e-10f);
    }
  if (noise_var_eq_out)
    {
      *noise_var_eq_out = static_cast<float> (noise_var_eq);
    }

  float beta_eq = std::numeric_limits<float>::infinity ();
  if (noise_var_eq != 0)
    {
      beta_eq = 0.5f / static_cast<float> (noise_var_eq);
    }
  return clamp_value (beta_eq, 0.01f, 50.0f);
}

float ft2_legacy_base_noise_var (std::array<std::array<float, 4>, 103> const& pwr)
{
  static std::array<int, 4> const icos4a {{0, 1, 3, 2}};
  static std::array<int, 4> const icos4b {{1, 0, 2, 3}};
  static std::array<int, 4> const icos4c {{2, 3, 1, 0}};
  static std::array<int, 4> const icos4d {{3, 2, 0, 1}};

  std::int64_t noise_sum = 0;
  int nnoise = 0;
  for (int k = 0; k < 4; ++k)
    {
      for (int itone = 0; itone < 4; ++itone)
        {
          if (itone != icos4a[static_cast<size_t> (k)])
            {
              noise_sum += ft2_legacy_trunc (pwr[static_cast<size_t> (k)][static_cast<size_t> (itone)]);
              ++nnoise;
            }
          if (itone != icos4b[static_cast<size_t> (k)])
            {
              noise_sum += ft2_legacy_trunc (pwr[static_cast<size_t> (k + 33)][static_cast<size_t> (itone)]);
              ++nnoise;
            }
          if (itone != icos4c[static_cast<size_t> (k)])
            {
              noise_sum += ft2_legacy_trunc (pwr[static_cast<size_t> (k + 66)][static_cast<size_t> (itone)]);
              ++nnoise;
            }
          if (itone != icos4d[static_cast<size_t> (k)])
            {
              noise_sum += ft2_legacy_trunc (pwr[static_cast<size_t> (k + 99)][static_cast<size_t> (itone)]);
              ++nnoise;
            }
        }
    }

  float noise_var = 0.0f;
  if (nnoise > 0)
    {
      noise_var = static_cast<float> (noise_sum) / std::max (1.0f, static_cast<float> (nnoise));
    }
  return std::max (noise_var, 1.0e-10f);
}

void normalizebmet_cpp (float* data, int n)
{
  float sum = 0.0f;
  float sum2 = 0.0f;
  for (int i = 0; i < n; ++i)
    {
      sum += data[i];
      sum2 += data[i] * data[i];
    }

  float const mean = sum / static_cast<float> (n);
  float const mean2 = sum2 / static_cast<float> (n);
  float const var = mean2 - mean * mean;
  float sigma = 0.0f;
  if (var > 0.0f)
    {
      sigma = std::sqrt (var);
    }
  else
    {
      sigma = std::sqrt (std::max (mean2, 0.0f));
    }
  if (sigma <= 0.0f)
    {
      return;
    }

  for (int i = 0; i < n; ++i)
    {
      data[i] /= sigma;
    }
}

// DECODIUM_FT8_STORICO_ENERGIA=1: somma di energie nello storico CQ (vedi
// save_cq_signal_history in FtxFt8Stage4.cpp). Letto una volta sola.
inline bool ft8_history_energy_mode ()
{
  static bool const v = [] {
    // Acceso di default dalla 1.0.625. DECODIUM_FT8_STORICO_ENERGIA=0 lo spegne.
    char const* raw = std::getenv ("DECODIUM_FT8_STORICO_ENERGIA");
    return !raw || raw[0] != '0';
  }();
  return v;
}

void normalizebmet_rms_cpp (float* data, int n)
{
  float sum2 = 0.0f;
  for (int i = 0; i < n; ++i)
    {
      sum2 += data[i] * data[i];
    }

  float const mean2 = sum2 / static_cast<float> (n);
  float const sigma = std::sqrt (std::max (mean2, 0.0f));
  if (sigma <= 0.0f)
    {
      return;
    }

  for (int i = 0; i < n; ++i)
    {
      data[i] /= sigma;
    }
}

void finalize_ft2_bitmetric_columns (float* bitmetrics, int rows)
{
  bm_at (bitmetrics, rows, 204, 1) = bm_at (bitmetrics, rows, 204, 0);
  bm_at (bitmetrics, rows, 205, 1) = bm_at (bitmetrics, rows, 205, 0);
  for (int i = 200; i < 204; ++i)
    {
      bm_at (bitmetrics, rows, i, 2) = bm_at (bitmetrics, rows, i, 1);
    }
  bm_at (bitmetrics, rows, 204, 2) = bm_at (bitmetrics, rows, 204, 0);
  bm_at (bitmetrics, rows, 205, 2) = bm_at (bitmetrics, rows, 205, 0);

  normalizebmet_cpp (bitmetrics + rows * 1, rows);
  normalizebmet_cpp (bitmetrics + rows * 2, rows);
}

std::array<std::array<bool, 8>, 256> const& one8_table ()
{
  static std::array<std::array<bool, 8>, 256> table = [] {
    std::array<std::array<bool, 8>, 256> value {};
    for (int i = 0; i < 256; ++i)
      {
        for (int j = 0; j < 8; ++j)
          {
            value[static_cast<size_t> (i)][static_cast<size_t> (j)] = (i & (1 << j)) != 0;
          }
      }
    return value;
  }();
  return table;
}

std::array<std::array<bool, 9>, 512> const& one9_table ()
{
  static std::array<std::array<bool, 9>, 512> table = [] {
    std::array<std::array<bool, 9>, 512> value {};
    for (int i = 0; i < 512; ++i)
      {
        for (int j = 0; j < 9; ++j)
          {
            value[static_cast<size_t> (i)][static_cast<size_t> (j)] = (i & (1 << j)) != 0;
          }
      }
    return value;
  }();
  return table;
}

void fft_symbol_4tones (Complex const* input, std::array<Complex, 4>& tones,
                        std::array<float, 4>& mags, std::array<float, 4>* power = nullptr)
{
  auto& fft = fft32 ();
  if (!fft.valid ())
    {
      tones.fill (Complex {});
      mags.fill (0.0f);
      if (power)
        {
          power->fill (0.0f);
        }
      return;
    }

  for (int i = 0; i < 32; ++i)
    {
      fft.in[i][0] = input[i].real ();
      fft.in[i][1] = input[i].imag ();
    }
  fftwf_execute (fft.plan);

  for (int i = 0; i < 4; ++i)
    {
      Complex const value {fft.out[i][0], fft.out[i][1]};
      tones[static_cast<size_t> (i)] = value;
      mags[static_cast<size_t> (i)] = abs1 (value);
      if (power)
        {
          (*power)[static_cast<size_t> (i)] = abs2 (value);
        }
    }
}

void dft_symbol_4tones (Complex const* input, std::array<Complex, 4>& tones,
                        std::array<float, 4>& mags, std::array<float, 4>* power = nullptr)
{
  constexpr int NSS = 32;
  constexpr float kTwoPi = 6.28318530717958647692f;

  tones.fill (Complex {});
  mags.fill (0.0f);
  if (power)
    {
      power->fill (0.0f);
    }

  static auto const phasors = [] {
    std::array<std::array<Complex, 4>, NSS> table {};
    for (int n = 0; n < NSS; ++n)
      for (int bin = 0; bin < 4; ++bin)
        {
          float const angle = -kTwoPi * static_cast<float> (bin * n) / static_cast<float> (NSS);
          table[static_cast<size_t> (n)][static_cast<size_t> (bin)] = Complex {std::cos (angle), std::sin (angle)};
        }
    return table;
  } ();
  for (int n = 0; n < NSS; ++n)
    {
      Complex const sample = input[n];
      for (int bin = 0; bin < 4; ++bin)
        {
          tones[static_cast<size_t> (bin)] += sample * phasors[static_cast<size_t> (n)][static_cast<size_t> (bin)];
        }
    }

  for (int bin = 0; bin < 4; ++bin)
    {
      Complex const value = tones[static_cast<size_t> (bin)];
      mags[static_cast<size_t> (bin)] = abs1 (value);
      if (power)
        {
          (*power)[static_cast<size_t> (bin)] = abs2 (value);
        }
    }
}

void fft_symbol_8tones_ft8 (Complex const* input, std::array<Complex, 8>& tones,
                            std::array<float, 8>& mags)
{
  auto& fft = fft32 ();
  if (!fft.valid ())
    {
      tones.fill (Complex {});
      mags.fill (0.0f);
      return;
    }

  for (int i = 0; i < 32; ++i)
    {
      fft.in[i][0] = input[i].real ();
      fft.in[i][1] = input[i].imag ();
    }
  fftwf_execute (fft.plan);

  for (int i = 0; i < 8; ++i)
    {
      Complex const value {fft.out[i][0], fft.out[i][1]};
      tones[static_cast<size_t> (i)] = value;
      mags[static_cast<size_t> (i)] = abs1 (value);
    }
}

float ft8_sync_average (Complex const* cd0, int np2, int ibest,
                        std::array<int, 7> const& icos7)
{
  constexpr int NN = 79;
  constexpr int NSS = 32;

  float total = 0.0f;
  int count = 0;
  for (int symbol = 0; symbol < NN; ++symbol)
    {
      int sync_index = -1;
      if (symbol < 7)
        {
          sync_index = symbol;
        }
      else if (symbol >= 36 && symbol < 43)
        {
          sync_index = symbol - 36;
        }
      else if (symbol >= 72)
        {
          sync_index = symbol - 72;
        }
      if (sync_index < 0)
        {
          continue;
        }

      int const i1 = ibest + symbol * NSS;
      if (i1 < 0 || i1 + NSS - 1 > np2 - 1)
        {
          continue;
        }

      std::array<Complex, NSS> csymb {};
      for (int i = 0; i < NSS; ++i)
        {
          csymb[static_cast<size_t> (i)] = cd0[i1 + i];
        }

      std::array<Complex, 8> tones {};
      std::array<float, 8> mags {};
      fft_symbol_8tones_ft8 (csymb.data (), tones, mags);

      int const sync_tone = icos7[static_cast<size_t> (sync_index)];
      float const sync_level = mags[static_cast<size_t> (sync_tone)];
      float total_level = 0.0f;
      for (float value : mags)
        {
          total_level += value;
        }
      float const noise_level = (total_level - sync_level) / 7.0f;
      if (noise_level > 1.0e-16f)
        {
          total += sync_level / noise_level;
          ++count;
        }
    }

  return count > 0 ? total / static_cast<float> (count) : 99.0f;
}

void condition_ft8_weak_symbol_edges (std::array<Complex, 32>& csymb)
{
  csymb[0] *= 1.9f;
  csymb[31] *= 1.9f;

  float const first = abs1 (csymb[0]);
  float const last = abs1 (csymb[31]);
  if (last <= 1.0e-16f)
    {
      return;
    }

  float const scr = std::sqrt (first) / std::sqrt (last);
  if (scr > 1.0f)
    {
      csymb[31] *= scr;
    }
  else if (scr > 1.0e-16f)
    {
      csymb[0] /= scr;
    }
}

bool check_ft4_sync (std::array<std::array<float, 4>, 103> const& s4, int minimum)
{
  static std::array<int, 4> const icos4a {{0, 1, 3, 2}};
  static std::array<int, 4> const icos4b {{1, 0, 2, 3}};
  static std::array<int, 4> const icos4c {{2, 3, 1, 0}};
  static std::array<int, 4> const icos4d {{3, 2, 0, 1}};
  int is1 = 0;
  int is2 = 0;
  int is3 = 0;
  int is4 = 0;

  for (int k = 0; k < 4; ++k)
    {
      auto argmax = [] (std::array<float, 4> const& row) {
        return static_cast<int> (std::max_element (row.begin (), row.end ()) - row.begin ());
      };
      if (icos4a[static_cast<size_t> (k)] == argmax (s4[static_cast<size_t> (k)])) ++is1;
      if (icos4b[static_cast<size_t> (k)] == argmax (s4[static_cast<size_t> (k + 33)])) ++is2;
      if (icos4c[static_cast<size_t> (k)] == argmax (s4[static_cast<size_t> (k + 66)])) ++is3;
      if (icos4d[static_cast<size_t> (k)] == argmax (s4[static_cast<size_t> (k + 99)])) ++is4;
    }

  return (is1 + is2 + is3 + is4) >= minimum;
}

void ft2_channel_est_cpp (Complex const* cd, Complex* cd_eq, float* ch_snr)
{
  static std::array<int, 4> const icos4a {{0, 1, 3, 2}};
  static std::array<int, 4> const icos4b {{1, 0, 2, 3}};
  static std::array<int, 4> const icos4c {{2, 3, 1, 0}};
  static std::array<int, 4> const icos4d {{3, 2, 0, 1}};
  constexpr int NN = 103;
  constexpr int NSS = 32;

  std::array<int, 16> sync_pos {};
  for (int j = 0; j < 4; ++j)
    {
      sync_pos[static_cast<size_t> (j)] = j + 1;
      sync_pos[static_cast<size_t> (j + 4)] = j + 34;
      sync_pos[static_cast<size_t> (j + 8)] = j + 67;
      sync_pos[static_cast<size_t> (j + 12)] = j + 100;
    }

  std::array<Complex, 16> h_sync {};
  std::array<Complex, NN> h_est {};
  std::array<float, NN> h_mag {};
  float sum_noise = 0.0f;
  float ncount = 0.0f;

  for (int j = 0; j < 16; ++j)
    {
      int const k = sync_pos[static_cast<size_t> (j)];
      int const idx = (k - 1) * NSS;
      std::array<Complex, 4> cs_rx {};
      std::array<float, 4> mags {};
      std::array<float, 4> power {};
      fft_symbol_4tones (cd + idx, cs_rx, mags, &power);

      int itone = 0;
      if (j < 4) itone = icos4a[static_cast<size_t> (j)];
      else if (j < 8) itone = icos4b[static_cast<size_t> (j - 4)];
      else if (j < 12) itone = icos4c[static_cast<size_t> (j - 8)];
      else itone = icos4d[static_cast<size_t> (j - 12)];

      h_sync[static_cast<size_t> (j)] = cs_rx[static_cast<size_t> (itone)];
      for (int m = 0; m < 4; ++m)
        {
          if (m != itone)
            {
              sum_noise += power[static_cast<size_t> (m)];
              ncount += 1.0f;
            }
        }
    }

  float noise_var = ncount > 0.0f ? sum_noise / ncount : 1.0e-10f;
  noise_var = std::max (noise_var, 1.0e-10f);

  for (int j = 0; j < 16; ++j)
    {
      h_est[static_cast<size_t> (sync_pos[static_cast<size_t> (j)] - 1)] = h_sync[static_cast<size_t> (j)];
    }

  h_est[0] = h_sync[0];
  h_est[1] = 0.5f * (h_sync[0] + h_sync[1]);
  h_est[2] = 0.5f * (h_sync[1] + h_sync[2]);
  h_est[3] = 0.5f * (h_sync[2] + h_sync[3]);

  for (int k = 5; k <= 33; ++k)
    {
      float w = static_cast<float> (k - 3) / static_cast<float> (35 - 3);
      w = clamp_value (w, 0.0f, 1.0f);
      h_est[static_cast<size_t> (k - 1)] = (1.0f - w) * 0.5f * (h_sync[2] + h_sync[3])
        + w * 0.5f * (h_sync[4] + h_sync[5]);
    }

  h_est[33] = 0.5f * (h_sync[4] + h_sync[5]);
  h_est[34] = 0.5f * (h_sync[5] + h_sync[6]);
  h_est[35] = 0.5f * (h_sync[6] + h_sync[7]);
  h_est[36] = h_sync[7];

  for (int k = 38; k <= 66; ++k)
    {
      float w = static_cast<float> (k - 36) / static_cast<float> (68 - 36);
      w = clamp_value (w, 0.0f, 1.0f);
      h_est[static_cast<size_t> (k - 1)] = (1.0f - w) * 0.5f * (h_sync[6] + h_sync[7])
        + w * 0.5f * (h_sync[8] + h_sync[9]);
    }

  h_est[66] = 0.5f * (h_sync[8] + h_sync[9]);
  h_est[67] = 0.5f * (h_sync[9] + h_sync[10]);
  h_est[68] = 0.5f * (h_sync[10] + h_sync[11]);
  h_est[69] = h_sync[11];

  for (int k = 71; k <= 99; ++k)
    {
      float w = static_cast<float> (k - 69) / static_cast<float> (101 - 69);
      w = clamp_value (w, 0.0f, 1.0f);
      h_est[static_cast<size_t> (k - 1)] = (1.0f - w) * 0.5f * (h_sync[10] + h_sync[11])
        + w * 0.5f * (h_sync[12] + h_sync[13]);
    }

  h_est[99] = 0.5f * (h_sync[12] + h_sync[13]);
  h_est[100] = 0.5f * (h_sync[13] + h_sync[14]);
  h_est[101] = 0.5f * (h_sync[14] + h_sync[15]);
  h_est[102] = h_sync[15];

  for (int k = 0; k < NN; ++k)
    {
      h_mag[static_cast<size_t> (k)] = abs2 (h_est[static_cast<size_t> (k)]);
    }

  for (int k = 0; k < NN; ++k)
    {
      int const idx = k * NSS;
      float const den = h_mag[static_cast<size_t> (k)] + noise_var;
      if (den > 1.0e-20f)
        {
          Complex const coeff = std::conj (h_est[static_cast<size_t> (k)]) / den;
          for (int i = 0; i < NSS; ++i)
            {
              cd_eq[idx + i] = cd[idx + i] * coeff;
            }
        }
      else
        {
          std::copy (cd + idx, cd + idx + NSS, cd_eq + idx);
        }

      ch_snr[k] = noise_var > 1.0e-20f ? h_mag[static_cast<size_t> (k)] / noise_var : 100.0f;
    }
}

// Somme complesse di tutte le combinazioni di toni di un gruppo di nsym simboli
// consecutivi. tone (k, v) restituisce il tono v, gia' in ordine Gray, del
// simbolo k-esimo del gruppo. Nell'indice di una combinazione il primo simbolo
// occupa le cifre piu' significative e la somma procede dal primo simbolo
// all'ultimo, come nelle espressioni scritte per esteso che questa funzione
// sostituisce: i valori ottenuti sono gli stessi, bit per bit.
template <typename ToneAt>
inline int ftx_build_group_sums (int tones, int nsym, ToneAt const& tone, Complex* sums)
{
  int count = tones;
  for (int value = 0; value < tones; ++value)
    {
      sums[value] = tone (0, value);
    }
  for (int symbol = 1; symbol < nsym; ++symbol)
    {
      std::array<Complex, 8> next {};
      for (int value = 0; value < tones; ++value)
        {
          next[static_cast<size_t> (value)] = tone (symbol, value);
        }
      // Espansione sul posto, dall'ultima combinazione alla prima.
      for (int i = count - 1; i >= 0; --i)
        {
          Complex const base = sums[i];
          for (int value = tones - 1; value >= 0; --value)
            {
              sums[i * tones + value] = base + next[static_cast<size_t> (value)];
            }
        }
      count *= tones;
    }
  return count;
}

// Massimi per bit di un gruppo di nsym simboli: FT8 (8 toni, fino a 3 simboli)
// e FT4 (4 toni, fino a 4 simboli).
//
// La metrica di un bit e' max(|somma|) sulle combinazioni col bit a 1 meno lo
// stesso massimo col bit a 0. La forma diretta calcolava il modulo (hypotf) di
// tutte le combinazioni e poi le riscorreva una volta per bit: in FT8 da sola
// era oltre meta' del tempo di una decodifica a profondita' 3.
//
// Qui il confronto avviene sui moduli al quadrato, che ordinano le combinazioni
// allo stesso modo, e il modulo vero viene calcolato solo per le vincitrici.
// I massimi per bit si ricavano dai massimi marginali per cifra (una cifra =
// un simbolo), cosi' le combinazioni si scorrono una volta sola.
// Il valore restituito e' lo stesso abs1() della combinazione vincente che
// calcolava la forma diretta.
//
// I quadrati sono in doppia precisione di proposito. In singola, due
// combinazioni con moduli vicini entro l'ultimo bit potevano scambiarsi
// l'ordine rispetto ad abs1() e il massimo usciva diverso di un bit (misurato:
// un valore su decine di milioni). In doppia i prodotti sono esatti e
// l'ordine coincide con quello dei moduli.
//
// max1[p] / max0[p]: modulo massimo fra le combinazioni col bit p dell'indice
// rispettivamente a 1 e a 0, per p = 0 .. (bit per simbolo) * nsym - 1.
//
// L'area di lavoro appartiene al chiamante, che la crea una volta per tutti i
// gruppi: 8^3 combinazioni in FT8, 4^4 in FT4.
struct FtxMaximaWorkspace
{
  std::array<Complex, 512> sums {};
  std::array<double, 512> power {};
};

template <size_t Tones, size_t Symbols>
inline void ftx_group_bit_maxima (std::array<std::array<Complex, Tones>, Symbols> const& cs,
                                  std::array<int, Tones> const& graymap,
                                  int nsym, int ks, float* max1, float* max0,
                                  FtxMaximaWorkspace& work)
{
  static_assert (Tones == 4 || Tones == 8, "four or eight tones per symbol");
  constexpr int tones = static_cast<int> (Tones);
  constexpr int digit_bits = Tones == 8 ? 3 : 2;

  std::array<Complex, 512>& sums = work.sums;
  std::array<double, 512>& power = work.power;
  int const nt = ftx_build_group_sums (
      tones, nsym,
      [&cs, &graymap, ks] (int symbol, int value) {
        return cs[static_cast<size_t> (ks - 1 + symbol)]
                 [static_cast<size_t> (graymap[static_cast<size_t> (value)])];
      },
      sums.data ());

  for (int i = 0; i < nt; ++i)
    {
      double const re = sums[static_cast<size_t> (i)].real ();
      double const im = sums[static_cast<size_t> (i)].imag ();
      power[static_cast<size_t> (i)] = re * re + im * im;
    }

  // Massimo marginale per ogni valore di ogni cifra dell'indice.
  std::array<std::array<double, 8>, 4> best_power {};
  std::array<std::array<int, 8>, 4> best_index {};
  for (int digit = 0; digit < nsym; ++digit)
    {
      int const shift = digit_bits * digit;
      for (int value = 0; value < tones; ++value)
        {
          best_power[static_cast<size_t> (digit)][static_cast<size_t> (value)] = -1.0;
          best_index[static_cast<size_t> (digit)][static_cast<size_t> (value)] = value << shift;
        }
    }
  for (int i = 0; i < nt; ++i)
    {
      double const value = power[static_cast<size_t> (i)];
      for (int digit = 0; digit < nsym; ++digit)
        {
          size_t const slot = static_cast<size_t> ((i >> (digit_bits * digit)) & (tones - 1));
          if (value > best_power[static_cast<size_t> (digit)][slot])
            {
              best_power[static_cast<size_t> (digit)][slot] = value;
              best_index[static_cast<size_t> (digit)][slot] = i;
            }
        }
    }

  for (int bit = 0; bit < digit_bits * nsym; ++bit)
    {
      size_t const digit = static_cast<size_t> (bit / digit_bits);
      int const mask = 1 << (bit % digit_bits);
      double power1 = -1.0;
      double power0 = -1.0;
      int index1 = -1;
      int index0 = -1;
      for (int value = 0; value < tones; ++value)
        {
          double const candidate = best_power[digit][static_cast<size_t> (value)];
          if ((value & mask) != 0)
            {
              if (index1 < 0 || candidate > power1)
                {
                  power1 = candidate;
                  index1 = best_index[digit][static_cast<size_t> (value)];
                }
            }
          else if (index0 < 0 || candidate > power0)
            {
              power0 = candidate;
              index0 = best_index[digit][static_cast<size_t> (value)];
            }
        }
      max1[bit] = abs1 (sums[static_cast<size_t> (index1)]);
      max0[bit] = abs1 (sums[static_cast<size_t> (index0)]);
    }
}

// Massimo di n valori. Quattro accumulatori indipendenti invece di una sola
// catena: il massimo e' una selezione esatta, quindi l'ordine non cambia il
// risultato.
inline float ftx_max_of (float const* values, int n)
{
  float a = -1.0e30f;
  float b = -1.0e30f;
  float c = -1.0e30f;
  float d = -1.0e30f;
  int i = 0;
  for (; i + 4 <= n; i += 4)
    {
      a = std::max (a, values[i]);
      b = std::max (b, values[i + 1]);
      c = std::max (c, values[i + 2]);
      d = std::max (d, values[i + 3]);
    }
  for (; i < n; ++i)
    {
      a = std::max (a, values[i]);
    }
  return std::max (std::max (a, b), std::max (c, d));
}

// Copia in dst, in ordine crescente di indice, gli elementi di src il cui
// indice ha il bit indicato a 1 (set) o a 0. nt e' una potenza di due.
inline void ftx_gather_half (float const* src, int nt, int bit, bool set, float* dst)
{
  int const run = 1 << bit;
  for (int base = set ? run : 0; base < nt; base += 2 * run)
    {
      // Ciclo esplicito: per i tratti corti una chiamata a memmove costa piu'
      // della copia.
      for (int j = 0; j < run; ++j)
        {
          dst[j] = src[base + j];
        }
      dst += run;
    }
}

// Area di lavoro di ftx_group_bit_lse. Appartiene al chiamante, che la crea
// una volta per tutti i gruppi: azzerarla a ogni gruppo costerebbe piu' degli
// esponenziali risparmiati.
struct FtxLseWorkspace
{
  std::array<float, 256> value {};
  std::array<float, 256> folded {};
  std::array<float, 256> global_terms {};
  std::array<float, 128> half_values {};
  // Una corsia per ogni meta' di ogni bit: gli addendi in ordine di indice.
  std::array<std::array<float, 128>, 16> lanes {};
};

// Metriche di bit FT2 di un gruppo: per ogni bit dell'indice di combinazione
//
//   (max1 + log sum exp (v - max1)) - (max0 + log sum exp (v - max0))
//
// dove le somme corrono sulle combinazioni col bit a 1 e a 0 e max1/max0 sono i
// rispettivi massimi. values[i] e' il valore gia' scalato della combinazione i;
// nt = 2^nbits, al piu' 256. metric[p] e' la metrica del bit p dell'indice.
//
// La forma diretta ricalcolava un esponenziale per ogni combinazione e per
// ogni bit, e sommava una combinazione alla volta. Qui:
//  - per ogni bit una delle due meta' contiene il massimo globale, quindi i
//    suoi termini exp (v - max) sono gli stessi per tutti i bit e si calcolano
//    una volta sola;
//  - gli esponenziali dell'altra meta' si calcolano su un vettore contiguo,
//    vettorizzabile dove il compilatore lo consente;
//  - le sedici somme (due meta' per otto bit) avanzano insieme invece che una
//    dopo l'altra.
// Ogni addendo e' lo stesso valore di prima e ogni somma procede nello stesso
// ordine di indice: i risultati coincidono bit per bit con la forma diretta.
inline void ftx_group_bit_lse (float const* values, int nt, int nbits, float* metric,
                               FtxLseWorkspace& work)
{
  std::array<float, 256>& value = work.value;
  std::array<float, 256>& folded = work.folded;
  std::copy_n (values, nt, value.begin ());
  std::copy_n (values, nt, folded.begin ());

  // Massimi delle due meta' per ogni bit: si toglie ogni volta il bit piu' alto
  // sostituendo ogni coppia col suo massimo.
  std::array<float, 8> max1 {};
  std::array<float, 8> max0 {};
  int width = nt;
  for (int bit = nbits - 1; bit >= 0; --bit)
    {
      int const half = width / 2;
      max0[static_cast<size_t> (bit)] = ftx_max_of (folded.data (), half);
      max1[static_cast<size_t> (bit)] = ftx_max_of (folded.data () + half, half);
      for (int j = 0; j < half; ++j)
        {
          folded[static_cast<size_t> (j)] =
              std::max (folded[static_cast<size_t> (j)], folded[static_cast<size_t> (half + j)]);
        }
      width = half;
    }

  // Termini riferiti al massimo globale, comuni a tutti i bit.
  float const global = std::max (max1[0], max0[0]);
  float* const global_terms = work.global_terms.data ();
  for (int i = 0; i < nt; ++i)
    {
      global_terms[i] = decodium::ftx_expf (value[static_cast<size_t> (i)] - global);
    }

  int const half = nt / 2;
  float* const half_values = work.half_values.data ();
  for (int bit = 0; bit < nbits; ++bit)
    {
      for (int set = 0; set <= 1; ++set)
        {
          float const maximum = set != 0 ? max1[static_cast<size_t> (bit)]
                                         : max0[static_cast<size_t> (bit)];
          float* const lane = work.lanes[static_cast<size_t> (2 * bit + set)].data ();
          if (maximum == global)
            {
              ftx_gather_half (global_terms, nt, bit, set != 0, lane);
            }
          else
            {
              ftx_gather_half (value.data (), nt, bit, set != 0, half_values);
              for (int j = 0; j < half; ++j)
                {
                  lane[j] = decodium::ftx_expf (half_values[j] - maximum);
                }
            }
        }
    }

  // Tutte le somme insieme, ciascuna nel proprio ordine di indice. Le corsie
  // oltre 2 * nbits non sono usate: sommarle costa meno che distinguerle.
  std::array<float, 16> lse {};
  for (int j = 0; j < half; ++j)
    {
      for (size_t lane = 0; lane < 16; ++lane)
        {
          lse[lane] += work.lanes[lane][static_cast<size_t> (j)];
        }
    }

  for (int bit = 0; bit < nbits; ++bit)
    {
      float const maxp1 = max1[static_cast<size_t> (bit)];
      float const maxp0 = max0[static_cast<size_t> (bit)];
      float const lse1 = lse[static_cast<size_t> (2 * bit + 1)];
      float const lse0 = lse[static_cast<size_t> (2 * bit)];
      metric[bit] = (maxp1 + std::log (std::max (lse1, kTiny))) -
                    (maxp0 + std::log (std::max (lse0, kTiny)));
    }
}

// Metrica di bit FT2, scelta con DECODIUM_FT2_METRIC (letta una volta sola):
//   assente, 0  somma logaritmica di esponenziali delle energie (storica);
//   1 o "i0"    verosimiglianza non coerente esatta: log I0 (2 A |c| / N0) per
//               ipotesi, con A e N0 stimati sui simboli di sincronismo;
//   2 o "amp"   max-log sulle ampiezze |c|, senza alcuna stima.
// Vale solo per le tre colonne non equalizzate di run_ft2_bitmetrics_impl.
// Il valore si confronta per intero: qualunque altra stringa lascia la metrica
// storica. La scelta diversa da quella storica (o un valore non riconosciuto)
// e' scritta una volta su stderr.
// SPENTA di default, sperimentale: vedi doc/FT2_BIT_METRIC_VARIANTS.md.
inline int ft2_metric_mode ()
{
  static int const v = [] {
    char const* raw = std::getenv ("DECODIUM_FT2_METRIC");
    if (!raw || !raw[0] || std::strcmp (raw, "0") == 0)
      {
        return 0;
      }
    if (std::strcmp (raw, "1") == 0 || std::strcmp (raw, "i0") == 0)
      {
        std::fprintf (stderr, "[FT2] DECODIUM_FT2_METRIC=%s: metrica log I0 (sperimentale)\n", raw);
        return 1;
      }
    if (std::strcmp (raw, "2") == 0 || std::strcmp (raw, "amp") == 0)
      {
        std::fprintf (stderr, "[FT2] DECODIUM_FT2_METRIC=%s: metrica max-log sulle ampiezze (sperimentale)\n", raw);
        return 2;
      }
    std::fprintf (stderr, "[FT2] DECODIUM_FT2_METRIC=%s non riconosciuto: resta la metrica storica\n", raw);
    return 0;
  }();
  return v;
}

// log I0 (x) per x >= 0: tabella a passo 1/16 fino a 64 con interpolazione
// lineare (errore assoluto sotto 3e-4), oltre x - costante. Oltre 64 il
// termine trascurato, meta' del logaritmo di x, cambia la differenza fra due
// ipotesi vicine di meno dell'uno per cento.
struct Ft2LogI0Table
{
  static constexpr int kPerUnit = 16;
  static constexpr int kLimit = 64;
  std::array<float, kPerUnit * kLimit + 2> value {};
  float tail_offset {0.0f};

  Ft2LogI0Table ()
  {
    for (size_t i = 0; i < value.size (); ++i)
      {
        double const x = static_cast<double> (i) / kPerUnit;
        double const t = 0.25 * x * x;
        double term = 1.0;
        double sum = 1.0;
        for (int k = 1; k < 400 && term > 1.0e-17 * sum; ++k)
          {
            term *= t / (static_cast<double> (k) * static_cast<double> (k));
            sum += term;
          }
        value[i] = static_cast<float> (std::log (sum));
      }
    tail_offset = static_cast<float> (kLimit) - value[static_cast<size_t> (kPerUnit * kLimit)];
  }
};

inline float ft2_log_i0 (float x)
{
  static Ft2LogI0Table const table;
  if (!(x < static_cast<float> (Ft2LogI0Table::kLimit)))
    {
      return x - table.tail_offset;
    }
  float const position = std::max (x, 0.0f) * static_cast<float> (Ft2LogI0Table::kPerUnit);
  int const index = static_cast<int> (position);
  float const frac = position - static_cast<float> (index);
  float const lo = table.value[static_cast<size_t> (index)];
  return lo + frac * (table.value[static_cast<size_t> (index + 1)] - lo);
}

// Potenza media sui toni attesi dei 16 simboli di sincronismo FT2 e sugli
// altri 48 toni degli stessi simboli (solo rumore), senza il troncamento a
// intero di ft2_legacy_base_noise_var.
void ft2_sync_levels (std::array<std::array<float, 4>, 103> const& pwr,
                      float& sync_power, float& noise_power)
{
  static std::array<std::array<int, 4>, 4> const icos {{
      {{0, 1, 3, 2}}, {{1, 0, 2, 3}}, {{2, 3, 1, 0}}, {{3, 2, 0, 1}}}};
  float sync_sum = 0.0f;
  float noise_sum = 0.0f;
  for (int block = 0; block < 4; ++block)
    {
      for (int k = 0; k < 4; ++k)
        {
          std::array<float, 4> const& row = pwr[static_cast<size_t> (33 * block + k)];
          int const expected = icos[static_cast<size_t> (block)][static_cast<size_t> (k)];
          for (int itone = 0; itone < 4; ++itone)
            {
              if (itone == expected) sync_sum += row[static_cast<size_t> (itone)];
              else noise_sum += row[static_cast<size_t> (itone)];
            }
        }
    }
  sync_power = sync_sum / 16.0f;
  noise_power = noise_sum / 48.0f;
}

// Max-log di un gruppo: per ogni bit dell'indice di combinazione, massimo dei
// valori col bit a 1 meno massimo dei valori col bit a 0.
inline void ftx_group_bit_maxlog (float const* values, int nt, int nbits, float* metric)
{
  for (int bit = 0; bit < nbits; ++bit)
    {
      float max1 = -1.0e30f;
      float max0 = -1.0e30f;
      for (int i = 0; i < nt; ++i)
        {
          if ((i & (1 << bit)) != 0) max1 = std::max (max1, values[i]);
          else max0 = std::max (max0, values[i]);
        }
      metric[bit] = max1 - max0;
    }
}

void run_ft4_bitmetrics (Complex const* cd, float* bitmetrics, int* badsync)
{
  static std::array<int, 4> const graymap {{0, 1, 3, 2}};
  constexpr int NN = 103;
  constexpr int NSS = 32;
  constexpr int rows = 2 * NN;

  std::fill (bitmetrics, bitmetrics + rows * 3, 0.0f);
  *badsync = 0;

  std::array<std::array<Complex, 4>, NN> cs {};
  std::array<std::array<float, 4>, NN> s4 {};

  for (int k = 0; k < NN; ++k)
    {
      std::array<Complex, 4> tones {};
      std::array<float, 4> mags {};
      fft_symbol_4tones (cd + k * NSS, tones, mags);
      cs[static_cast<size_t> (k)] = tones;
      s4[static_cast<size_t> (k)] = mags;
    }

  if (!check_ft4_sync (s4, 8))
    {
      *badsync = 1;
      return;
    }

  FtxMaximaWorkspace maxima_work;
  for (int nseq = 1; nseq <= 3; ++nseq)
    {
      int const nsym = (nseq == 1 ? 1 : (nseq == 2 ? 2 : 4));
      int const ibmax = (nsym == 1 ? 1 : (nsym == 2 ? 3 : 7));

      for (int ks = 1; ks <= NN - nsym + 1; ks += nsym)
        {
          // Massimi indicizzati per bit dell'indice di combinazione.
          std::array<float, 8> group_max1 {};
          std::array<float, 8> group_max0 {};
          ftx_group_bit_maxima (cs, graymap, nsym, ks,
                                group_max1.data (), group_max0.data (), maxima_work);

          int const ipt = 1 + (ks - 1) * 2;
          for (int ib = 0; ib <= ibmax; ++ib)
            {
              if (ipt + ib > rows)
                {
                  continue;
                }
              bm_at (bitmetrics, rows, ipt + ib - 1, nseq - 1) =
                  group_max1[static_cast<size_t> (ibmax - ib)]
                  - group_max0[static_cast<size_t> (ibmax - ib)];
            }
        }
    }

  bm_at (bitmetrics, rows, 204, 1) = bm_at (bitmetrics, rows, 204, 0);
  bm_at (bitmetrics, rows, 205, 1) = bm_at (bitmetrics, rows, 205, 0);
  for (int i = 200; i < 204; ++i)
    {
      bm_at (bitmetrics, rows, i, 2) = bm_at (bitmetrics, rows, i, 1);
    }
  bm_at (bitmetrics, rows, 204, 2) = bm_at (bitmetrics, rows, 204, 0);
  bm_at (bitmetrics, rows, 205, 2) = bm_at (bitmetrics, rows, 205, 0);

  normalizebmet_cpp (bitmetrics + rows * 0, rows);
  normalizebmet_cpp (bitmetrics + rows * 1, rows);
  normalizebmet_cpp (bitmetrics + rows * 2, rows);
}

void run_ft2_bitmetrics_impl (Complex const* cd, float* bitmetrics, int* badsync,
                              bool allow_equalized_branch,
                              float* bitmetrics_base_out,
                              float* bmet_eq_raw_out,
                              float* bmet_eq_out,
                              Complex* cd_eq_out,
                              float* ch_snr_out,
                              int* use_cheq_out,
                              float* snr_min_out,
                              float* snr_max_out,
                              float* snr_mean_out,
                              float* fading_depth_out,
                              float* noise_var_out,
                              float* noise_var_eq_out)
{
  static std::array<int, 4> const graymap {{0, 1, 3, 2}};
  auto const& one = one8_table ();
  constexpr int NN = 103;
  constexpr int NSS = 32;
  constexpr int rows = 2 * NN;

  std::fill (bitmetrics, bitmetrics + rows * 3, 0.0f);
  *badsync = 0;
  if (bitmetrics_base_out)
    {
      std::fill (bitmetrics_base_out, bitmetrics_base_out + rows * 3, 0.0f);
    }
  if (bmet_eq_raw_out)
    {
      std::fill (bmet_eq_raw_out, bmet_eq_raw_out + rows, 0.0f);
    }
  if (bmet_eq_out)
    {
      std::fill (bmet_eq_out, bmet_eq_out + rows, 0.0f);
    }
  if (cd_eq_out)
    {
      std::fill_n (cd_eq_out, NN * NSS, Complex {});
    }
  if (ch_snr_out)
    {
      std::fill (ch_snr_out, ch_snr_out + NN, 0.0f);
    }
  if (use_cheq_out) *use_cheq_out = 0;
  if (snr_min_out) *snr_min_out = 0.0f;
  if (snr_max_out) *snr_max_out = 0.0f;
  if (snr_mean_out) *snr_mean_out = 0.0f;
  if (fading_depth_out) *fading_depth_out = 0.0f;
  if (noise_var_out) *noise_var_out = 0.0f;
  if (noise_var_eq_out) *noise_var_eq_out = 0.0f;

  std::array<std::array<Complex, 4>, NN> cs {};
  std::array<std::array<float, 4>, NN> s4 {};
  std::array<std::array<float, 4>, NN> pwr {};

  for (int k = 0; k < NN; ++k)
    {
      std::array<Complex, 4> tones {};
      std::array<float, 4> mags {};
      std::array<float, 4> power {};
      fft_symbol_4tones (cd + k * NSS, tones, mags, &power);
      cs[static_cast<size_t> (k)] = tones;
      s4[static_cast<size_t> (k)] = mags;
      pwr[static_cast<size_t> (k)] = power;
    }

  float noise_var = ft2_legacy_base_noise_var (pwr);
  if (noise_var_out)
    {
      *noise_var_out = noise_var;
    }
  float beta = clamp_value (0.5f / noise_var, 0.01f, 50.0f);

  // Metrica alternativa (DECODIUM_FT2_METRIC). Per log I0 serve il guadagno
  // 2 A / N0: N0 e' la potenza media dei toni di solo rumore del sincronismo,
  // A^2 la potenza media dei toni di sincronismo meno N0, non meno di N0.
  int const metric_mode = ft2_metric_mode ();
  float amp_gain = 0.0f;
  if (metric_mode == 1)
    {
      float sync_power = 0.0f;
      float noise_power = 0.0f;
      ft2_sync_levels (pwr, sync_power, noise_power);
      noise_power = std::max (noise_power, kTiny);
      float const amp2 = std::max (sync_power - noise_power, noise_power);
      amp_gain = 2.0f * std::sqrt (amp2) / noise_power;
    }

  if (!check_ft4_sync (s4, 3))
    {
      *badsync = 1;
      return;
    }

  std::array<float, rows> bmet_eq {};
  FtxLseWorkspace lse_work;
  for (int nseq = 1; nseq <= 3; ++nseq)
    {
      int const nsym = (nseq == 1 ? 1 : (nseq == 2 ? 2 : 4));
      int const nt = 1 << (2 * nsym);
      int const ibmax = (nsym == 1 ? 1 : (nsym == 2 ? 3 : 7));
      float const beta_eff = beta / static_cast<float> (nsym);
      std::array<Complex, 256> sums {};
      std::array<float, 256> sp {};

      for (int ks = 1; ks <= NN - nsym + 1; ks += nsym)
        {
          ftx_build_group_sums (
              4, nsym,
              [&cs, ks] (int symbol, int value) {
                return cs[static_cast<size_t> (ks - 1 + symbol)]
                         [static_cast<size_t> (graymap[static_cast<size_t> (value)])];
              },
              sums.data ());
          if (metric_mode == 0)
            {
              for (int i = 0; i < nt; ++i)
                {
                  float const power = abs2 (sums[static_cast<size_t> (i)]);
                  sp[static_cast<size_t> (i)] = beta_eff * power;
                }
            }
          else
            {
              for (int i = 0; i < nt; ++i)
                {
                  float const magnitude = std::sqrt (abs2 (sums[static_cast<size_t> (i)]));
                  sp[static_cast<size_t> (i)] =
                      metric_mode == 1 ? ft2_log_i0 (amp_gain * magnitude) : magnitude;
                }
            }

          std::array<float, 8> group_metric {};
          if (metric_mode == 2)
            {
              ftx_group_bit_maxlog (sp.data (), nt, ibmax + 1, group_metric.data ());
            }
          else
            {
              ftx_group_bit_lse (sp.data (), nt, ibmax + 1, group_metric.data (), lse_work);
            }

          int const ipt = 1 + (ks - 1) * 2;
          for (int ib = 0; ib <= ibmax; ++ib)
            {
              if (ipt + ib > rows)
                {
                  continue;
                }
              bm_at (bitmetrics, rows, ipt + ib - 1, nseq - 1) =
                  group_metric[static_cast<size_t> (ibmax - ib)];
            }
        }
    }

  std::array<float, rows * 3> bitmetrics_base {};
  std::copy_n (bitmetrics, rows * 3, bitmetrics_base.data ());
  normalizebmet_cpp (bitmetrics_base.data () + rows * 0, rows);
  finalize_ft2_bitmetric_columns (bitmetrics_base.data (), rows);
  if (bitmetrics_base_out)
    {
      std::copy_n (bitmetrics_base.data (), rows * 3, bitmetrics_base_out);
    }

  std::vector<Complex> cd_eq (NN * NSS);
  std::array<float, NN> ch_snr {};
  ft2_channel_est_cpp (cd, cd_eq.data (), ch_snr.data ());
  if (cd_eq_out)
    {
      std::copy_n (cd_eq.data (), NN * NSS, cd_eq_out);
    }
  if (ch_snr_out)
    {
      std::copy_n (ch_snr.data (), NN, ch_snr_out);
    }

  float snr_min = ch_snr[0];
  float snr_max = ch_snr[0];
  float snr_mean = 0.0f;
  for (float value : ch_snr)
    {
      snr_min = std::min (snr_min, value);
      snr_max = std::max (snr_max, value);
      snr_mean += value;
    }
  snr_mean /= static_cast<float> (NN);
  float fading_depth = snr_min > 1.0e-10f ? 10.0f * std::log10 (snr_max / snr_min) : 30.0f;
  if (snr_min_out) *snr_min_out = snr_min;
  if (snr_max_out) *snr_max_out = snr_max;
  if (snr_mean_out) *snr_mean_out = snr_mean;
  if (fading_depth_out) *fading_depth_out = fading_depth;
  // The legacy FT2 demapper relies on implicit Fortran typing in the
  // equalized-noise path. Keep that behaviour explicit here so the C++ port
  // matches the historical decoder output, including weak-signal edge cases.
  bool const use_cheq = allow_equalized_branch && fading_depth > 2.0f;
  if (use_cheq_out)
    {
      *use_cheq_out = use_cheq ? 1 : 0;
    }

  if (use_cheq)
    {
      std::array<std::array<Complex, 4>, NN> cs_eq {};
      std::array<std::array<float, 4>, NN> pwr_eq {};
      for (int k = 0; k < NN; ++k)
        {
          std::array<Complex, 4> tones {};
          std::array<float, 4> mags {};
          std::array<float, 4> power {};
          dft_symbol_4tones (cd_eq.data () + k * NSS, tones, mags, &power);
          cs_eq[static_cast<size_t> (k)] = tones;
          pwr_eq[static_cast<size_t> (k)] = power;
        }

      float beta_eq = ft2_legacy_equalized_beta (pwr_eq, noise_var_eq_out);

      for (int ks = 1; ks <= NN; ++ks)
        {
          std::array<float, 4> sp_eq {};
          for (int i = 0; i < 4; ++i)
            {
              sp_eq[static_cast<size_t> (i)] = pwr_eq[static_cast<size_t> (ks - 1)][static_cast<size_t> (graymap[static_cast<size_t> (i)])];
            }
          int const ipt = 1 + (ks - 1) * 2;
          float snr_weight = 1.0f;
          if (snr_mean > 1.0e-10f)
            {
              snr_weight = std::sqrt (ch_snr[static_cast<size_t> (ks - 1)] / snr_mean);
              snr_weight = clamp_value (snr_weight, 0.1f, 3.0f);
            }
          for (int ib = 0; ib <= 1; ++ib)
            {
              if (ipt + ib > rows)
                {
                  continue;
                }
              float maxp1 = -1.0e30f;
              float maxp0 = -1.0e30f;
              for (int i = 0; i < 4; ++i)
                {
                  float const pval = beta_eq * sp_eq[static_cast<size_t> (i)];
                  bool const set = one[static_cast<size_t> (i)][static_cast<size_t> (1 - ib)];
                  if (set) maxp1 = std::max (maxp1, pval);
                  else maxp0 = std::max (maxp0, pval);
                }
              float lse1 = 0.0f;
              float lse0 = 0.0f;
              for (int i = 0; i < 4; ++i)
                {
                  bool const set = one[static_cast<size_t> (i)][static_cast<size_t> (1 - ib)];
                  float const pval = beta_eq * sp_eq[static_cast<size_t> (i)];
                  if (set) lse1 += decodium::ftx_expf (pval - maxp1);
                  else lse0 += decodium::ftx_expf (pval - maxp0);
                }
              bmet_eq[static_cast<size_t> (ipt + ib - 1)] =
                ((maxp1 + std::log (std::max (lse1, kTiny))) -
                 (maxp0 + std::log (std::max (lse0, kTiny)))) * snr_weight;
            }
        }

      if (bmet_eq_raw_out)
        {
          std::copy_n (bmet_eq.data (), rows, bmet_eq_raw_out);
        }
      normalizebmet_cpp (bmet_eq.data (), rows);
      if (bmet_eq_out)
        {
          std::copy_n (bmet_eq.data (), rows, bmet_eq_out);
        }
      float blend = clamp_value ((fading_depth - 2.0f) / 10.0f, 0.0f, 0.90f);
      normalizebmet_cpp (bitmetrics + rows * 0, rows);
      for (int i = 0; i < rows; ++i)
        {
          bm_at (bitmetrics, rows, i, 0) =
            (1.0f - blend) * bm_at (bitmetrics, rows, i, 0) + blend * bmet_eq[static_cast<size_t> (i)];
        }
      normalizebmet_cpp (bitmetrics + rows * 0, rows);
    }
  else
    {
      normalizebmet_cpp (bitmetrics + rows * 0, rows);
    }

  finalize_ft2_bitmetric_columns (bitmetrics, rows);
}

void run_ft2_bitmetrics (Complex const* cd, float* bitmetrics, int* badsync)
{
  run_ft2_bitmetrics_impl (cd, bitmetrics, badsync,
                           true,
                           nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                           nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
}

void run_ft8_bitmetrics (Complex const* cd0, int np2, int ibest, int imetric,
                         float scale, bool weak_deep,
                         bool equalize_tone_power,
                         Complex const* history_cs,
                         Complex* current_cs_out,
                         float* s8_out, int* nsync_out,
                         float* llra, float* llrb, float* llrc,
                         float* llrd, float* llre)
{
  constexpr int NN = 79;
  constexpr int NSS = 32;
  static std::array<int, 7> const icos7 {{3, 1, 4, 0, 6, 5, 2}};
  static std::array<int, 8> const graymap {{0, 1, 3, 2, 5, 6, 4, 7}};
  auto const& one = one9_table ();

  std::array<std::array<Complex, 8>, NN> cs {};
  std::array<std::array<Complex, 8>, NN> cs_reverse {};
  std::array<float, 512> s2 {};
  std::array<float, 174> bmeta {};
  std::array<float, 174> bmetb {};
  std::array<float, 174> bmetc {};
  std::array<float, 174> bmetd {};
  std::array<float, 174> bmete {};

  bool const reverse_metric = (imetric == 3);
  bool const need_reverse_tones = reverse_metric || imetric == 4;
  int const metric_shape = reverse_metric ? 1 : (imetric == 4 ? 2 : imetric);
  float const sync_average = ft8_sync_average (cd0, np2, ibest, icos7);
  bool const condition_weak_edges = sync_average < 2.5f;

  for (int k = 0; k < NN; ++k)
    {
      int const i1 = ibest + k * NSS;
      std::array<Complex, 32> csymb {};
      if (i1 >= 0 && i1 + 31 <= np2 - 1)
        {
          for (int i = 0; i < NSS; ++i)
            {
              csymb[static_cast<size_t> (i)] = cd0[i1 + i];
            }
        }
      if (condition_weak_edges)
        {
          condition_ft8_weak_symbol_edges (csymb);
        }

      std::array<Complex, 8> forward_tones {};
      std::array<float, 8> forward_mags {};
      fft_symbol_8tones_ft8 (csymb.data (), forward_tones, forward_mags);

      // I toni del simbolo rovesciato servono solo alle metriche 3 e 4.
      std::array<Complex, 8> reverse_tones {};
      std::array<float, 8> reverse_mags {};
      if (need_reverse_tones)
        {
          std::array<Complex, 32> csymb_reverse {};
          for (int i = 0; i < NSS; ++i)
            {
              csymb_reverse[static_cast<size_t> (i)] =
                  std::conj (csymb[static_cast<size_t> (NSS - 1 - i)]);
            }
          fft_symbol_8tones_ft8 (csymb_reverse.data (), reverse_tones, reverse_mags);
        }

      auto const& tones = reverse_metric ? reverse_tones : forward_tones;
      auto const& mags = reverse_metric ? reverse_mags : forward_mags;
      for (int tone = 0; tone < 8; ++tone)
        {
          cs[static_cast<size_t> (k)][static_cast<size_t> (tone)] = tones[static_cast<size_t> (tone)] / 1.0e3f;
          cs_reverse[static_cast<size_t> (k)][static_cast<size_t> (tone)] =
              reverse_tones[static_cast<size_t> (tone)] / 1.0e3f;
          s8_out[tone + 8 * k] = mags[static_cast<size_t> (tone)];
        }
    }

  if (equalize_tone_power)
    {
      std::array<float, 8> tone_power {};
      for (int tone = 0; tone < 8; ++tone)
        {
          for (int symbol = 0; symbol < 7; ++symbol)
            {
              tone_power[static_cast<size_t> (tone)] += s8_out[tone + 8 * symbol];
            }
          for (int symbol = 17; symbol < NN; ++symbol)
            {
              tone_power[static_cast<size_t> (tone)] += s8_out[tone + 8 * symbol];
            }
        }
      int quiet_tone = 0;
      for (int tone = 1; tone < 8; ++tone)
        {
          if (tone_power[static_cast<size_t> (tone)] < tone_power[static_cast<size_t> (quiet_tone)])
            {
              quiet_tone = tone;
            }
        }
      float const quiet_power = tone_power[static_cast<size_t> (quiet_tone)];
      if (quiet_power > 1.0e-12f)
        {
          for (int tone = 0; tone < 8; ++tone)
            {
              if (tone == quiet_tone)
                {
                  continue;
                }
              float const ratio = tone_power[static_cast<size_t> (tone)] / quiet_power;
              if (ratio <= 1.5f)
                {
                  continue;
                }
              float const complex_scale = 1.0f / std::sqrt (ratio);
              for (int symbol = 0; symbol < NN; ++symbol)
                {
                  s8_out[tone + 8 * symbol] /= ratio;
                  cs[static_cast<size_t> (symbol)][static_cast<size_t> (tone)] *= complex_scale;
                  cs_reverse[static_cast<size_t> (symbol)][static_cast<size_t> (tone)] *= complex_scale;
                }
            }
        }
    }

  if (current_cs_out)
    {
      for (int symbol = 0; symbol < NN; ++symbol)
        {
          for (int tone = 0; tone < 8; ++tone)
            {
              current_cs_out[symbol * 8 + tone] =
                  cs[static_cast<size_t> (symbol)][static_cast<size_t> (tone)];
            }
        }
    }

  int is1 = 0;
  int is2 = 0;
  int is3 = 0;
  for (int k = 0; k < 7; ++k)
    {
      auto argmax_symbol = [s8_out](int symbol) {
        int best = 0;
        float best_value = s8_out[8 * symbol];
        for (int tone = 1; tone < 8; ++tone)
          {
            float const value = s8_out[tone + 8 * symbol];
            if (value > best_value)
              {
                best = tone;
                best_value = value;
              }
          }
        return best;
      };

      if (icos7[static_cast<size_t> (k)] == argmax_symbol (k)) ++is1;
      if (icos7[static_cast<size_t> (k)] == argmax_symbol (k + 36)) ++is2;
      if (icos7[static_cast<size_t> (k)] == argmax_symbol (k + 72)) ++is3;
    }
  *nsync_out = is1 + is2 + is3;

  float srr = 99.0f;
  if (weak_deep)
    {
      float synclev = 0.0f;
      float sumlev = 0.0f;
      for (int k = 0; k < 7; ++k)
        {
          int const symbol = k + 36;
          synclev += s8_out[icos7[static_cast<size_t> (k)] + 8 * symbol];
          for (int tone = 0; tone < 8; ++tone)
            {
              sumlev += s8_out[tone + 8 * symbol];
            }
        }
      float snoiselev = (sumlev - synclev) / 7.0f;
      if (snoiselev < 0.1f)
        {
          snoiselev = 1.0f;
        }
      srr = synclev / snoiselev;
    }
  bool const use_weak_transform = weak_deep && srr < 2.5f;
  FtxMaximaWorkspace maxima_work;

  for (int nsym = 1; nsym <= 3; ++nsym)
    {
      int const nt = 1 << (3 * nsym);
      for (int ihalf = 1; ihalf <= 2; ++ihalf)
        {
          for (int k = 1; k <= 29; k += nsym)
            {
              int const ks = (ihalf == 1) ? (k + 7) : (k + 43);
              int const i32 = 1 + (k - 1) * 3 + (ihalf - 1) * 87;
              int ibmax = 2;
              if (nsym == 2) ibmax = 5;
              if (nsym == 3) ibmax = 8;

              // Massimi indicizzati per bit dell'indice di combinazione.
              std::array<float, 9> group_max1 {};
              std::array<float, 9> group_max0 {};
              if (!history_cs)
                {
                  ftx_group_bit_maxima (cs, graymap, nsym, ks,
                                        group_max1.data (), group_max0.data (),
                                        maxima_work);
                  // Le forme di metrica sono crescenti nel modulo: applicarle
                  // al solo massimo equivale ad applicarle a ogni combinazione.
                  auto const shape = [&] (float value) {
                    if (use_weak_transform)
                      {
                        if (metric_shape == 1)
                          {
                            if (srr > 2.3f)
                              {
                                value *= value;
                              }
                            else if (value < 5.77f)
                              {
                                float const value2 = value * value;
                                value = 1.0f + 8.0f * value2 - 0.12f * value2 * value2;
                              }
                            else
                              {
                                value = (value + 5.82f) * (value + 5.82f);
                              }
                          }
                        else
                          {
                            value = std::pow (0.5f * value, 3.0f);
                          }
                      }
                    else if (metric_shape == 2)
                      {
                        value *= value;
                      }
                    return value;
                  };
                  for (int bit = 0; bit <= ibmax; ++bit)
                    {
                      group_max1[static_cast<size_t> (bit)] = shape (group_max1[static_cast<size_t> (bit)]);
                      group_max0[static_cast<size_t> (bit)] = shape (group_max0[static_cast<size_t> (bit)]);
                    }
                }
              else
                {
                  for (int i = 0; i < nt; ++i)
                    {
                      int const i1 = i / 64;
                      int const i2 = (i & 63) / 8;
                      int const i3 = i & 7;
                      float value = 0.0f;
                      Complex current {};
                      Complex history {};
                      if (nsym == 1)
                        {
                          int const tone = graymap[static_cast<size_t> (i3)];
                          current = cs[static_cast<size_t> (ks - 1)][static_cast<size_t> (tone)];
                          history = history_cs[(ks - 1) * 8 + tone];
                        }
                      else if (nsym == 2)
                        {
                          int const tone1 = graymap[static_cast<size_t> (i2)];
                          int const tone2 = graymap[static_cast<size_t> (i3)];
                          current =
                              cs[static_cast<size_t> (ks - 1)][static_cast<size_t> (tone1)] +
                              cs[static_cast<size_t> (ks)][static_cast<size_t> (tone2)];
                          history = history_cs[(ks - 1) * 8 + tone1]
                                    + history_cs[ks * 8 + tone2];
                        }
                      else
                        {
                          int const tone1 = graymap[static_cast<size_t> (i1)];
                          int const tone2 = graymap[static_cast<size_t> (i2)];
                          int const tone3 = graymap[static_cast<size_t> (i3)];
                          current =
                              cs[static_cast<size_t> (ks - 1)][static_cast<size_t> (tone1)] +
                              cs[static_cast<size_t> (ks)][static_cast<size_t> (tone2)] +
                              cs[static_cast<size_t> (ks + 1)][static_cast<size_t> (tone3)];
                          history = history_cs[(ks - 1) * 8 + tone1]
                                    + history_cs[ks * 8 + tone2]
                                    + history_cs[(ks + 1) * 8 + tone3];
                        }
                      // Con DECODIUM_FT8_STORICO_ENERGIA=1 lo storico porta la
                      // radice della somma delle energie passate, e qui si sommano
                      // le ENERGIE (|S|^2), non i moduli: e' il combinatore quadratico
                      // classico, misurato in FT2 entro 0,05 dB dalla verosimiglianza
                      // esatta. Il risultato resta in unita' di modulo per le forme
                      // di metrica a valle.
                      value = ft8_history_energy_mode ()
                                  ? std::sqrt (abs2 (current) + abs2 (history))
                                  : abs1 (current) + abs1 (history);
                      if (use_weak_transform)
                        {
                          value = std::pow (0.5f * value, 3.0f);
                        }
                      s2[static_cast<size_t> (i)] = value;
                    }
                  for (int bit = 0; bit <= ibmax; ++bit)
                    {
                      float max1 = -1.0e30f;
                      float max0 = -1.0e30f;
                      for (int i = 0; i < nt; ++i)
                        {
                          float const value = s2[static_cast<size_t> (i)];
                          if (one[static_cast<size_t> (i)][static_cast<size_t> (bit)]) max1 = std::max (max1, value);
                          else max0 = std::max (max0, value);
                        }
                      group_max1[static_cast<size_t> (bit)] = max1;
                      group_max0[static_cast<size_t> (bit)] = max0;
                    }
                }

              for (int ib = 0; ib <= ibmax; ++ib)
                {
                  if (i32 + ib > 174)
                    {
                      continue;
                    }

                  float const max1 = group_max1[static_cast<size_t> (ibmax - ib)];
                  float const max0 = group_max0[static_cast<size_t> (ibmax - ib)];
                  float const bm = max1 - max0;
                  int const out_index = i32 + ib - 1;

                  if (nsym == 1)
                    {
                      bmeta[static_cast<size_t> (out_index)] = bm;
                      float const den = std::max (max1, max0);
                      bmetd[static_cast<size_t> (out_index)] = den > 0.0f ? (bm / den) : 0.0f;
                    }
                  else if (nsym == 2)
                    {
                      bmetb[static_cast<size_t> (out_index)] = bm;
                    }
                  else
                    {
                      bmetc[static_cast<size_t> (out_index)] = bm;
                    }
                }
            }
        }
    }

  for (int i = 0; i < 174; ++i)
    {
      std::array<float, 3> const temp {{
          bmeta[static_cast<size_t> (i)],
          bmetb[static_cast<size_t> (i)],
          bmetc[static_cast<size_t> (i)]
        }};
      int best = 0;
      float best_abs = std::abs (temp[0]);
      for (int j = 1; j < 3; ++j)
        {
          float const current_abs = std::abs (temp[static_cast<size_t> (j)]);
          if (current_abs > best_abs)
            {
              best = j;
              best_abs = current_abs;
            }
        }
      bmete[static_cast<size_t> (i)] = temp[static_cast<size_t> (best)];
    }

  std::array<float, 174> bmet_reverse {};
  bool const use_reverse_extra = (imetric == 4);
  if (use_reverse_extra)
    {
      std::array<float, 174> rbmeta {};
      std::array<float, 174> rbmetb {};
      std::array<float, 174> rbmetc {};
      for (int nsym = 1; nsym <= 3; ++nsym)
        {
          for (int ihalf = 1; ihalf <= 2; ++ihalf)
            {
              for (int k = 1; k <= 29; k += nsym)
                {
                  int const ks = (ihalf == 1) ? (k + 7) : (k + 43);
                  int const i32 = 1 + (k - 1) * 3 + (ihalf - 1) * 87;
                  int ibmax = 2;
                  if (nsym == 2) ibmax = 5;
                  if (nsym == 3) ibmax = 8;
                  std::array<float, 9> group_max1 {};
                  std::array<float, 9> group_max0 {};
                  ftx_group_bit_maxima (cs_reverse, graymap, nsym, ks,
                                        group_max1.data (), group_max0.data (),
                                        maxima_work);
                  if (use_weak_transform)
                    {
                      for (int bit = 0; bit <= ibmax; ++bit)
                        {
                          group_max1[static_cast<size_t> (bit)] =
                              std::pow (0.5f * group_max1[static_cast<size_t> (bit)], 3.0f);
                          group_max0[static_cast<size_t> (bit)] =
                              std::pow (0.5f * group_max0[static_cast<size_t> (bit)], 3.0f);
                        }
                    }
                  for (int ib = 0; ib <= ibmax; ++ib)
                    {
                      if (i32 + ib > 174)
                        {
                          continue;
                        }
                      float const max1 = group_max1[static_cast<size_t> (ibmax - ib)];
                      float const max0 = group_max0[static_cast<size_t> (ibmax - ib)];
                      float const bm = max1 - max0;
                      int const out_index = i32 + ib - 1;
                      if (nsym == 1) rbmeta[static_cast<size_t> (out_index)] = bm;
                      else if (nsym == 2) rbmetb[static_cast<size_t> (out_index)] = bm;
                      else rbmetc[static_cast<size_t> (out_index)] = bm;
                    }
                }
            }
        }

      for (int i = 0; i < 174; ++i)
        {
          std::array<float, 3> const temp {{
              rbmeta[static_cast<size_t> (i)],
              rbmetb[static_cast<size_t> (i)],
              rbmetc[static_cast<size_t> (i)]
            }};
          int best = 0;
          float best_abs = std::abs (temp[0]);
          for (int j = 1; j < 3; ++j)
            {
              float const current_abs = std::abs (temp[static_cast<size_t> (j)]);
              if (current_abs > best_abs)
                {
                  best = j;
                  best_abs = current_abs;
                }
            }
          bmet_reverse[static_cast<size_t> (i)] = temp[static_cast<size_t> (best)];
        }
    }

  normalizebmet_rms_cpp (bmeta.data (), 174);
  normalizebmet_rms_cpp (bmetb.data (), 174);
  normalizebmet_rms_cpp (bmetc.data (), 174);
  normalizebmet_rms_cpp (bmetd.data (), 174);
  normalizebmet_rms_cpp (bmete.data (), 174);
  if (use_reverse_extra)
    {
      normalizebmet_rms_cpp (bmet_reverse.data (), 174);
    }

  for (int i = 0; i < 174; ++i)
    {
      llra[i] = scale * bmeta[static_cast<size_t> (i)];
      llrb[i] = scale * bmetb[static_cast<size_t> (i)];
      llrc[i] = scale * bmetc[static_cast<size_t> (i)];
      llrd[i] = scale * bmetd[static_cast<size_t> (i)];
      llre[i] = scale * (use_reverse_extra
                         ? bmet_reverse[static_cast<size_t> (i)]
                         : bmete[static_cast<size_t> (i)]);
    }
}

}

extern "C" void ftx_ft4_bitmetrics_c (Complex const* cd, float* bitmetrics, int* badsync)
{
  run_ft4_bitmetrics (cd, bitmetrics, badsync);
}

extern "C" void ftx_ft4_bitmetrics_ref_c (Complex const* cd, float* bitmetrics, int* badsync)
{
  run_ft4_bitmetrics (cd, bitmetrics, badsync);
}

extern "C" void ftx_ft2_bitmetrics_c (Complex const* cd, float* bitmetrics, int* badsync)
{
  run_ft2_bitmetrics (cd, bitmetrics, badsync);
}

// Moduli dei 4 toni per ciascuno dei 103 simboli della finestra: mags[k*4+j].
// Serve alla conferma a livello di tono del messaggio atteso (Stage7, tipo 8):
// con la sequenza di toni nota, la statistica e' la somma non coerente del
// modulo sul tono atteso meno la media degli altri tre, sui simboli dati.
extern "C" void ftx_ft2_symbol_mags_c (Complex const* cd, float* mags)
{
  constexpr int NN = 103;
  constexpr int NSS = 32;
  for (int k = 0; k < NN; ++k)
    {
      std::array<Complex, 4> tones {};
      std::array<float, 4> m {};
      fft_symbol_4tones (cd + k * NSS, tones, m);
      for (int j = 0; j < 4; ++j)
        {
          mags[k * 4 + j] = m[static_cast<size_t> (j)];
        }
    }
}

// Accumulo fra slot (Stage7, DECODIUM_FT2_ACCUMULO). Spettri di simbolo e
// fattore di rumore di UNA finestra, da sommare a livello di IPOTESI con
// quelli di altri slot della stessa stazione. cs_out[k*4+j] = FFT del simbolo
// k sul tono j (103 x 4); beta_out = 0,5 / varianza di rumore, lo stesso beta
// che il demodulatore usa per scalare le energie.
// Reduce successive adjacent pairs, retaining the original order of ties.
// At each level the even and odd blocks give the maxima for the next bit.
// The bottom value also ignores NaNs in the same way as the scalar scan.
static inline void ft8_max_log_pairs (float* scores, int count, int bits, int offset,
                                      float* output, float* relative = nullptr)
{
  constexpr float bottom = -1.0e30f;
  for (int bit = bits - 1; bit >= 0; --bit, count /= 2)
    {
      float high = bottom, low = bottom;
      for (int i = 0; i < count; i += 2)
        {
          float const x = scores[i], y = scores[i + 1];
          low = std::max (low, x);
          high = std::max (high, y);
          scores[i / 2] = std::max (std::max (bottom, x), y);
        }
      int const index = offset + bit;
      if (index >= 174) continue;
      output[index] = high - low;
      if (relative)
        {
          float const denominator = std::max (high, low);
          relative[index] = denominator > 0.0f ? output[index] / denominator : 0.0f;
        }
    }
}

// Bit-metrics COERENTI per FT8: la fase del canale stimata dai 21 simboli
// Costas (tre gruppi da 7 ai simboli k, k+36, k+72, toni {3,1,4,0,6,5,2}).
//
// Stessa idea della versione FT2 qui sotto, con le differenze del modo: 8
// ipotesi di tono invece di 4, max-log invece di log-sum-exp, tre blocchi di
// combinazione coerente (1, 2 e 3 simboli) invece di 1, 2 e 4, e la
// normalizzazione in RMS sui 174 bit invece che in sigma sulle 206 righe.
//
// Con la fase nota l'ipotesi si pesa sulla PROIEZIONE invece che sul modulo, e
// la proiezione puo' essere negativa: e' quella l'informazione in piu', perche'
// un tono in controfase e' meno probabile di uno a energia nulla.
//
// Tetto teorico su FT8: 1,27 dB (terne 3,96 contro 2,69 del limite coerente),
// piu' alto dell'1,1 di FT2. Come in FT2 va usata come attempt IN PIU', mai al
// posto delle altre: da sola peggiora a segnale forte.
//
// cs: [79][8] spettri per simbolo, gia' catturati da
// ftx_ft8_bitmetrics_capture_c. Uscite: cinque insiemi da 174, gia' scalati.
extern "C" void ftx_ft8_bitmetrics_coherent_c (Complex const* cs, float scale,
                                               float* llra, float* llrb, float* llrc,
                                               float* llrd, float* llre)
{
  static std::array<int, 8> const graymap {{0, 1, 3, 2, 5, 6, 4, 7}};
  static int const icos7[7] = {3, 1, 4, 0, 6, 5, 2};
  static int const gruppo[3] = {0, 36, 72};

  // Ancore di fase sui tre gruppi Costas.
  std::array<Complex, 3> ancora {};
  std::array<float, 3> centro {};
  for (int g = 0; g < 3; ++g)
    {
      Complex somma {};
      for (int k = 0; k < 7; ++k)
        somma += cs[static_cast<size_t> ((gruppo[g] + k) * 8 + icos7[k])];
      float const mag = std::abs (somma);
      ancora[static_cast<size_t> (g)] = mag > 0.0f ? somma / mag : Complex {1.0f, 0.0f};
      centro[static_cast<size_t> (g)] = static_cast<float> (gruppo[g]) + 3.0f;
    }
  auto rotazione = [&] (int simbolo) {
    float const x = static_cast<float> (simbolo);
    Complex rif;
    if (x <= centro[0]) rif = ancora[0];
    else if (x >= centro[2]) rif = ancora[2];
    else
      {
        int const g = (x > centro[1]) ? 1 : 0;
        float const t = (x - centro[static_cast<size_t> (g)])
                        / (centro[static_cast<size_t> (g + 1)] - centro[static_cast<size_t> (g)]);
        rif = ancora[static_cast<size_t> (g)] * (1.0f - t) + ancora[static_cast<size_t> (g + 1)] * t;
      }
    float const mag = std::abs (rif);
    return mag > 0.0f ? std::conj (rif / mag) : Complex {1.0f, 0.0f};
  };

  std::array<float, 174> bmeta {}, bmetb {}, bmetc {};
  for (int nsym = 1; nsym <= 3; ++nsym)
    {
      int const nt = 1 << (3 * nsym);
      for (int ihalf = 1; ihalf <= 2; ++ihalf)
        {
          for (int k = 1; k <= 29; k += nsym)
            {
              int const ks = (ihalf == 1) ? (k + 7) : (k + 43);
              Complex const rot = rotazione (ks - 1);
              std::array<float, 512> sp {};
              for (int i = 0; i < nt; ++i)
                {
                  int const i1 = (i >> 6) & 7, i2 = (i >> 3) & 7, i3 = i & 7;
                  Complex somma {};
                  if (nsym == 1)
                    somma = cs[static_cast<size_t> ((ks - 1) * 8 + graymap[static_cast<size_t> (i3)])];
                  else if (nsym == 2)
                    somma = cs[static_cast<size_t> ((ks - 1) * 8 + graymap[static_cast<size_t> (i2)])]
                            + cs[static_cast<size_t> (ks * 8 + graymap[static_cast<size_t> (i3)])];
                  else
                    somma = cs[static_cast<size_t> ((ks - 1) * 8 + graymap[static_cast<size_t> (i1)])]
                            + cs[static_cast<size_t> (ks * 8 + graymap[static_cast<size_t> (i2)])]
                            + cs[static_cast<size_t> ((ks + 1) * 8 + graymap[static_cast<size_t> (i3)])];
                  sp[static_cast<size_t> (i)] = std::real (somma * rot);
                }

              int const i32 = 1 + (k - 1) * 3 + (ihalf - 1) * 87;
              auto& dst = nsym == 1 ? bmeta : (nsym == 2 ? bmetb : bmetc);
              ft8_max_log_pairs (sp.data (), nt, 3 * nsym, i32 - 1, dst.data ());
            }
        }
    }

  normalizebmet_rms_cpp (bmeta.data (), 174);
  normalizebmet_rms_cpp (bmetb.data (), 174);
  normalizebmet_rms_cpp (bmetc.data (), 174);

  for (int i = 0; i < 174; ++i)
    {
      float const a = bmeta[static_cast<size_t> (i)];
      float const b = bmetb[static_cast<size_t> (i)];
      float const c = bmetc[static_cast<size_t> (i)];
      float primo = a, secondo = b;
      if (std::abs (b) > std::abs (primo)) { secondo = primo; primo = b; }
      else if (std::abs (b) > std::abs (secondo)) { secondo = b; }
      if (std::abs (c) > std::abs (primo)) { secondo = primo; primo = c; }
      else if (std::abs (c) > std::abs (secondo)) { secondo = c; }
      llra[i] = scale * a;
      llrb[i] = scale * b;
      llrc[i] = scale * c;
      llrd[i] = scale * primo;
      llre[i] = scale * secondo;
    }
}

// Bit-metrics FT8 con informazione a priori sugli ALTRI bit del gruppo
// (demodulazione iterativa, BICM-ID).
//
// PERCHE'. Il demodulatore scompone ogni gruppo di simboli in bit trattati come
// indipendenti; non lo sono, perche' condividono le stesse ipotesi di tono. Il
// calcolo dell'informazione mutua (lab/tools/fsk_gmi.py) misura quanto costa
// quella scomposizione: 0,93 dB su un simbolo, 1,45 su coppie, 1,63 su terne --
// e cresce proprio dove la produzione combina piu' simboli. Il max-log invece
// non c'entra (0,06-0,13 dB dalla metrica esatta): ottimizzare la formula
// sarebbe tempo buttato.
//
// COME. `la` porta l'estrinseca del decodificatore
// (superldpc_extrinsic174_91_c): per ogni ipotesi si somma alla metrica il
// contributo a priori di TUTTI i bit del gruppo TRANNE quello che si sta
// calcolando. Escluderlo e' cio' che rende l'uscita estrinseca, cioe' notizia
// nuova per il decodificatore e non l'eco della sua stessa opinione.
//
// LA SCALA CONTA. La metrica e' un modulo |cs|, l'a priori un LLR: sommarli
// direttamente vorrebbe dire pesare l'a priori a caso. Il fattore di
// conversione e' l'RMS della metrica grezza diviso `scale`, perche' l'uscita
// normalizzata vale scale*(max1-max0)/rms. Si ricava qui da una prima passata
// di max-log senza a priori, cosi' non dipende da cosa passa il chiamante.
// Gli |cs| delle ipotesi si calcolano UNA volta sola e si riusano nelle due
// passate: la parte cara sono quelli, non il max-log.
//
// I CINQUE INSIEMI sono quelli di run_ft8_bitmetrics e non altri: a, b, c sono
// le metriche a 1, 2 e 3 simboli; d e' quella a un simbolo divisa per il
// proprio livello max(max1,max0); e e' quella col modulo maggiore fra le tre.
// (Attenzione: NON e' la coppia "primo e secondo" della versione coerente.
// Con `la` nullo questa funzione riproduce la produzione bit per bit, e il
// banco lo verifica su tutti e cinque -- e' l'unico modo di sapere che
// l'innesto e' inerte da spento.)
//
// Come la passata coerente va usata come tentativo IN PIU', mai al posto degli
// altri. Misurato sul banco (tests/ft8_bicm_genie.cpp, solo il ramo a un
// simbolo): +21,3% di decodifiche, ~0,3 dB, zero falsi su 2236 cornici di
// rumore e sulle 960 prove con segnale. Il banco pero' confronta con la sola
// llra, mentre qui la produzione ha gia' cinque passate: il guadagno
// incrementale vero va misurato sulla catena, non dedotto da quel numero --
// e' l'errore che aveva gonfiato la passata coerente da +23% a +80%.
// Rapporto: lab/misure/20260910_bicm_id_ft8.md
//
// cs: [79][8] spettri per simbolo, gia' catturati da
// ftx_ft8_bitmetrics_capture_c (stesso ingresso della versione coerente).
// la: [174] convenzione Decodium (positivo = bit 1); nullo = nessuna.
// Uscite: cinque insiemi da 174, gia' scalati.
extern "C" void ftx_ft8_bitmetrics_bicm_c (Complex const* cs, float scale, float const* la,
                                           float* llra, float* llrb, float* llrc,
                                           float* llrd, float* llre)
{
  static std::array<int, 8> const graymap {{0, 1, 3, 2, 5, 6, 4, 7}};

  struct Gruppo
  {
    int nsym {0};
    int i32 {0};
    int ibmax {0};
    std::size_t off {0};
  };

  // Passata comune: i moduli delle ipotesi, una volta sola per ogni gruppo.
  std::vector<float> ipotesi;
  ipotesi.reserve (12700);                 // 58*8 + 30*64 + 20*512
  std::vector<Gruppo> gruppi;
  gruppi.reserve (110);
  for (int nsym = 1; nsym <= 3; ++nsym)
    {
      int const nt = 1 << (3 * nsym);
      int const ibmax = (nsym == 1 ? 2 : (nsym == 2 ? 5 : 8));
      for (int ihalf = 1; ihalf <= 2; ++ihalf)
        {
          for (int k = 1; k <= 29; k += nsym)
            {
              int const ks = (ihalf == 1) ? (k + 7) : (k + 43);
              std::size_t const off = ipotesi.size ();
              for (int i = 0; i < nt; ++i)
                {
                  int const i1 = i / 64, i2 = (i & 63) / 8, i3 = i & 7;
                  Complex somma {};
                  if (nsym == 1)
                    somma = cs[static_cast<size_t> ((ks - 1) * 8 + graymap[static_cast<size_t> (i3)])];
                  else if (nsym == 2)
                    somma = cs[static_cast<size_t> ((ks - 1) * 8 + graymap[static_cast<size_t> (i2)])]
                            + cs[static_cast<size_t> (ks * 8 + graymap[static_cast<size_t> (i3)])];
                  else
                    somma = cs[static_cast<size_t> ((ks - 1) * 8 + graymap[static_cast<size_t> (i1)])]
                            + cs[static_cast<size_t> (ks * 8 + graymap[static_cast<size_t> (i2)])]
                            + cs[static_cast<size_t> ((ks + 1) * 8 + graymap[static_cast<size_t> (i3)])];
                  ipotesi.push_back (abs1 (somma));
                }
              gruppi.push_back (Gruppo {nsym, 1 + (k - 1) * 3 + (ihalf - 1) * 87, ibmax, off});
            }
        }
    }

  // Keep the original scores for the weighted pass. Only the scratch
  // block is reduced in place.
  std::array<float, 174> bmeta {}, bmetb {}, bmetc {}, bmetd {}, bmete {};
  std::array<float, 512> scratch;
  for (Gruppo const& g : gruppi)
    {
      int const nt = 1 << (3 * g.nsym);
      std::copy_n (ipotesi.data () + g.off, nt, scratch.data ());
      auto& dst = g.nsym == 1 ? bmeta : (g.nsym == 2 ? bmetb : bmetc);
      ft8_max_log_pairs (scratch.data (), nt, g.ibmax + 1, g.i32 - 1, dst.data (),
                         g.nsym == 1 ? bmetd.data () : nullptr);
    }

  if (la)
    {
      auto rms_di = [] (std::array<float, 174> const& v) {
        double s = 0.0;
        for (int i = 0; i < 174; ++i) s += static_cast<double> (v[static_cast<size_t> (i)]) * v[static_cast<size_t> (i)];
        double const r = std::sqrt (s / 174.0);
        return r > 0.0 ? static_cast<float> (r) : 1.0f;
      };
      float const conv[3] = {rms_di (bmeta) / scale, rms_di (bmetb) / scale, rms_di (bmetc) / scale};

      // Passata 2: le stesse ipotesi, ora pesate con l'estrinseca.
      std::array<float, 512> peso {};
      std::array<float, 9> proprio {};
      for (Gruppo const& g : gruppi)
        {
          int const nt = 1 << (3 * g.nsym);
          float const cv = conv[static_cast<size_t> (g.nsym - 1)];
          for (int ib = 0; ib <= g.ibmax; ++ib)
            {
              int const c = g.i32 + ib - 1;
              proprio[static_cast<size_t> (ib)] = (c < 174) ? cv * la[c] : 0.0f;
            }
          // Extend the partial sums in exactly the original bit order.
          // Each weight is the preceding prefix plus its last set bit.
          peso[0] = 0.0f;
          for (int ib = 0; ib <= g.ibmax; ++ib)
            {
              int const step = 1 << (g.ibmax - ib);
              for (int i = 0; i < nt; i += 2 * step)
                peso[i + step] = peso[i] + proprio[ib];
            }
          auto const* scores = ipotesi.data () + g.off;
          for (int i = 0; i < nt; ++i)
            scratch[i] = scores[i] + (peso[i] - 0.0f);
          auto& dst = g.nsym == 1 ? bmeta : (g.nsym == 2 ? bmetb : bmetc);
          for (int ib = 0; ib <= g.ibmax && g.i32 + ib <= 174; ++ib)
            {
              int const step = 1 << (g.ibmax - ib);
              float high = -1.0e30f, low = -1.0e30f;
              for (int start = 0; start < nt; start += 2 * step)
                for (int i = start; i < start + step; ++i)
                  {
                    low = std::max (low, scratch[i]);
                    int const j = i + step;
                    // Subtract before adding to preserve rounding.
                    high = std::max (high, scores[j] + (peso[j] - proprio[ib]));
                  }
              int const index = g.i32 + ib - 1;
              dst[index] = high - low;
              if (g.nsym == 1)
                {
                  float const den = std::max (high, low);
                  bmetd[index] = den > 0.0f ? dst[index] / den : 0.0f;
                }
            }
        }
    }

  // e = quella col modulo maggiore fra le tre, come in run_ft8_bitmetrics.
  for (int i = 0; i < 174; ++i)
    {
      std::array<float, 3> const temp {{bmeta[static_cast<size_t> (i)],
                                        bmetb[static_cast<size_t> (i)],
                                        bmetc[static_cast<size_t> (i)]}};
      int best = 0;
      float best_abs = std::abs (temp[0]);
      for (int j = 1; j < 3; ++j)
        {
          float const current_abs = std::abs (temp[static_cast<size_t> (j)]);
          if (current_abs > best_abs) { best = j; best_abs = current_abs; }
        }
      bmete[static_cast<size_t> (i)] = temp[static_cast<size_t> (best)];
    }

  normalizebmet_rms_cpp (bmeta.data (), 174);
  normalizebmet_rms_cpp (bmetb.data (), 174);
  normalizebmet_rms_cpp (bmetc.data (), 174);
  normalizebmet_rms_cpp (bmetd.data (), 174);
  normalizebmet_rms_cpp (bmete.data (), 174);

  for (int i = 0; i < 174; ++i)
    {
      llra[i] = scale * bmeta[static_cast<size_t> (i)];
      llrb[i] = scale * bmetb[static_cast<size_t> (i)];
      llrc[i] = scale * bmetc[static_cast<size_t> (i)];
      llrd[i] = scale * bmetd[static_cast<size_t> (i)];
      llre[i] = scale * bmete[static_cast<size_t> (i)];
    }
}

// Bit-metrics COERENTI: la fase del canale stimata dai simboli di
// sincronismo, invece di essere ignorata.
//
// PERCHE'. Il demodulatore di FT2 e' non coerente: usa l'energia dell'ipotesi
// di tono, perche' la fase del canale non si conosce. Ma la fase non e'
// l'informazione da decodificare, e' un parametro di disturbo -- e i parametri
// di disturbo si stimano. FT2 trasmette 16 simboli di sincronismo con toni
// NOTI (i quattro gruppi Costas ai simboli 0-3, 33-36, 66-69, 99-102): su
// quelli la fase si misura direttamente.
//
// COME. Un'ancora per gruppo (somma coerente dei suoi quattro simboli al tono
// giusto, per alzare il rapporto segnale-rumore della stima), poi
// interpolazione fra un'ancora e l'altra. L'interpolazione si fa sui vettori
// complessi unitari e non sugli angoli, cosi' non serve gestire i salti di
// 2 pi greco. Con la fase nota l'informazione sta nella parte reale e la
// quadratura e' solo rumore, quindi l'ipotesi si pesa sulla sua proiezione.
//
// COSA ASPETTARSI. Da sola questa metrica PEGGIORA a rapporto segnale-rumore
// alto, dove il non coerente va gia' bene e l'errore di stima butta via
// segnale. Va usata come passata IN PIU' accanto alle cinque cieche, mai al
// loro posto: misurato +23% di decodifiche e +6% di fantasmi contro le cinque
// passate di produzione (lab/misure/20260909_genio_ft8_e_fase.md).
//
// Uscita: 206 righe normalizzate, stesso formato di un piano di
// ftx_ft2_bitmetrics_c, da mappare con gli indici di build_llr_sets.
static float ft2_fit_pilot (std::array<Complex, 103> const& pilot, bool fixed,
                            Complex& correction, Complex& step, int radius = 24)
{
  constexpr int NN = 103;
  // 24 ms per FT2 symbol, in steps of 1/8 Hz.
  static auto const turns = [] {
    std::array<Complex, 129> values {};
    for (int bin = -64; bin <= 64; ++bin)
      values[bin + 64] = std::polar (1.0f, -bin * (6.28318530718f * 0.024f / 8.0f));
    return values;
  } ();
  float best = 0.0f;
  // The coherent Costas candidate is already aligned to the RX bin.
  // Keep that frequency hypothesis instead of fitting the same peak again.
  for (int bin = fixed ? 0 : -radius; bin <= (fixed ? 0 : radius); ++bin)
    {
      Complex const turn = turns[bin + 64];
      Complex sum {};
      for (int s = NN - 1; s >= 0; --s) sum = sum * turn + pilot[s];
      float const power = std::norm (sum);
      if (power > best)
        {
          best = power;
          step = turn;
          correction = std::conj (sum) / std::sqrt (power);
        }
    }
  return best;
}

extern "C" void ftx_ft2_bitmetrics_phase_iq_c (Complex const* cd, float* rows_out, float* linear_out, bool fitOffset, float* scores, float* quadrature, bool fixed)
{
  constexpr int NN = 103;
  constexpr int NSS = 32;
  constexpr int rows = 2 * NN;
  static std::array<int, 4> const graymap {{0, 1, 3, 2}};
  static int const icos[4][4] = {{0,1,3,2},{1,0,2,3},{2,3,1,0},{3,2,0,1}};
  static int const gruppo[4] = {0, 33, 66, 99};

  std::array<std::array<Complex, 4>, NN> cs {};
  std::array<std::array<float, 4>, NN> pwr {};
  for (int k = 0; k < NN; ++k)
    {
      std::array<Complex, 4> tones {};
      std::array<float, 4> mags {};
      std::array<float, 4> power {};
      fft_symbol_4tones (cd + k * NSS, tones, mags, &power);
      cs[static_cast<size_t> (k)] = tones;
      pwr[static_cast<size_t> (k)] = power;
    }
  float const beta = clamp_value (0.5f / ft2_legacy_base_noise_var (pwr), 0.01f, 50.0f);
  // With a phase reference, the log likelihood is linear in the projection.
  // Estimate one amplitude per frame instead of weighting noisy peaks twice.
  float syncPower = 0.0f, noisePower = 0.0f;
  ft2_sync_levels (pwr, syncPower, noisePower);
  noisePower = std::max (noisePower, kTiny);
  float const gain = 2.0f * std::sqrt (std::max (syncPower - noisePower, noisePower)) / noisePower;

  // Ancore di fase sui quattro gruppi Costas.
  std::array<Complex, 4> ancora {};
  std::array<float, 4> centro {};
  for (int g = 0; g < 4; ++g)
    {
      Complex somma {};
      for (int k = 0; k < 4; ++k)
        {
          somma += cs[static_cast<size_t> (gruppo[g] + k)][static_cast<size_t> (icos[g][k])];
        }
      float const mag = std::abs (somma);
      ancora[static_cast<size_t> (g)] = mag > 0.0f ? somma / mag : Complex {1.0f, 0.0f};
      centro[static_cast<size_t> (g)] = static_cast<float> (gruppo[g]) + 1.5f;
    }

  // Fit residual frequency and phase separately for each timing hypothesis.
  // The sync groups alone alias every 33 symbols. Include the mean of the
  // four possible tones between them, without guessing any message bits.
  Complex correction {1.0f, 0.0f}, step {1.0f, 0.0f};
  bool fitted = false;
  if (linear_out && fitOffset)
    {
      std::array<Complex, NN> pilot {};
      for (int s = 0; s < NN; ++s)
        pilot[s] = s % 33 < 4 ? cs[s][icos[s / 33][s % 33]]
            : 0.25f * (cs[s][0] + cs[s][1] + cs[s][2] + cs[s][3]);
      fitted = ft2_fit_pilot (pilot, fixed, correction, step) > 0.f;
    }

  for (int s = 0; s < NN; ++s)
    {
      float const x = static_cast<float> (s);
      Complex rif;
      if (x <= centro[0]) rif = ancora[0];
      else if (x >= centro[3]) rif = ancora[3];
      else
        {
          int g = 0;
          while (g < 3 && x > centro[static_cast<size_t> (g + 1)]) ++g;
          float const t = (x - centro[static_cast<size_t> (g)])
                          / (centro[static_cast<size_t> (g + 1)] - centro[static_cast<size_t> (g)]);
          rif = ancora[static_cast<size_t> (g)] * (1.0f - t)
                + ancora[static_cast<size_t> (g + 1)] * t;
        }
      float const rmag = std::abs (rif);
      Complex const rot = rmag > 0.0f ? std::conj (rif / rmag) : Complex {1.0f, 0.0f};
      float quadratic[4], linear[4];
      for (int i = 0; i < 4; ++i)
        {
          float const proj = std::real (cs[s][graymap[i]] * rot);
          quadratic[i] = beta * proj * std::fabs (proj);
          linear[i] = gain * (fitted ? std::real (cs[s][graymap[i]] * correction) : proj);
          if (quadrature) quadrature[4*s+i] = gain * std::imag (cs[s][graymap[i]] * (fitted ? correction : rot));
        }
      if (fitted) correction *= step;
      auto emitBits = [s] (float const* w, float* m) {
        for (int r = 2 * s; r < 2 * s + 2; ++r)
          {
            int const mio = 1 - r % 2;
            float max1 = -1.0e30f, max0 = -1.0e30f;
            for (int i = 0; i < 4; ++i)
              {
                if ((i & (1 << mio)) != 0) max1 = std::max (max1, w[i]);
                else max0 = std::max (max0, w[i]);
              }
            float lse1 = 0.0f, lse0 = 0.0f;
            for (int i = 0; i < 4; ++i)
              {
                if ((i & (1 << mio)) != 0) lse1 += decodium::ftx_expf (w[i] - max1);
                else lse0 += decodium::ftx_expf (w[i] - max0);
              }
            m[static_cast<size_t> (r)] = (max1 + std::log (std::max (lse1, kTiny)))
                                         - (max0 + std::log (std::max (lse0, kTiny)));
          }
      };
      emitBits (quadratic, rows_out);
      if (linear_out) emitBits (linear, linear_out);
      if (scores) std::copy_n (linear, 4, scores + 4 * s);
    }
  normalizebmet_cpp (rows_out, rows);
  if (linear_out) normalizebmet_cpp (linear_out, rows);
}

extern "C" void ftx_ft2_bitmetrics_phase_scores_c (Complex const* cd, float* rows_out, float* linear_out, bool fitOffset, float* scores)
{
  ftx_ft2_bitmetrics_phase_iq_c (cd, rows_out, linear_out, fitOffset, scores, nullptr, false);
}

extern "C" void ftx_ft2_bitmetrics_phase_pair_c (Complex const* cd, float* rows_out, float* linear_out, bool fitOffset)
{
  ftx_ft2_bitmetrics_phase_scores_c (cd, rows_out, linear_out, fitOffset, nullptr);
}

extern "C" void ftx_ft2_bitmetrics_coherent_c (Complex const* cd, float* rows_out)
{
  ftx_ft2_bitmetrics_phase_pair_c (cd, rows_out, nullptr, false);
}

// Scores are in binary label order after Gray mapping. Only the OTHER
// bit in the symbol contributes a prior, never the bit being demapped.
extern "C" void ftx_ft2_bicm_c (float const* scores, float const* ext, float* llr)
{
  auto add = [] (float a, float b) {
    return std::max (a, b) + std::log1p (std::exp (-std::fabs (a - b)));
  };
  float rows[206];
  for (int s = 0; s < 103; ++s)
    {
      int const j = 2 * (s - 4 * (1 + s / 33));
      bool const data = s % 33 >= 4;
      float const hi = data ? ext[j] : 0.0f;
      float const lo = data ? ext[j + 1] : 0.0f;
      auto w = scores + 4 * s;
      rows[2*s] = add (w[2], w[3] + lo) - add (w[0], w[1] + lo);
      rows[2*s+1] = add (w[1], w[3] + hi) - add (w[0], w[2] + hi);
    }
  normalizebmet_cpp (rows, 206);
  for (int j = 0; j < 174; ++j) llr[j] = 2.83f * rows[j + 8 * (1 + j / 58)];
}

// After carrier correction a coherent tone lies on the real axis.
// Marginalize a common residual phase over seven hypotheses. Input is
// [412 in-phase, 412 quadrature] in Gray-label order. The current symbol
// contributes no prior to its own phase weights.
extern "C" void ftx_ft2_phase_marginal_c (float const* iq, float const* ext,
                                           float step, float* llr)
{
  constexpr int sync[4][4] = {{0,1,2,3},{1,0,3,2},{3,2,1,0},{2,3,0,1}};
  auto add = [] (float a, float b) {
    return std::max (a,b) + std::log1p (std::exp (-std::fabs (a-b)));
  };
  std::array<float, 412> marginal;
  marginal.fill (-1.e30f);
  for (int bin = -3; bin <= 3; ++bin)
    {
      float const c = std::cos (bin * step), q = std::sin (bin * step);
      float projected[412], evidence[103];
      double total = 0;
      for (int s = 0; s < 103; ++s)
        {
          float* w = projected + 4*s;
          for (int i = 4*s; i < 4*s+4; ++i)
            projected[i] = c * iq[i] - q * iq[412+i];
          if (s % 33 < 4)
            evidence[s] = w[sync[s/33][s%33]];
          else
            {
              int const j = 2 * (s - 4 * (1 + s/33));
              float const lo = ext[j+1];
              evidence[s] = add (add (w[0], w[1]+lo), add (w[2], w[3]+lo)+ext[j]);
            }
          total += evidence[s];
        }
      for (int s = 0; s < 103; ++s)
        {
          float const prior = float (total - evidence[s]);
          for (int i = 4*s; i < 4*s+4; ++i)
            marginal[i] = add (marginal[i], prior + projected[i]);
        }
    }
  ftx_ft2_bicm_c (marginal.data (), ext, llr);
}

// Refit only when a nearby carrier explains the pilots appreciably
// better. The data pilot averages all four labels without deciding bits.
extern "C" bool ftx_ft2_adaptive_carrier_c (float const* iq, float const* ext, float* llr)
{
  constexpr int sync[4][4] = {{0,1,2,3},{1,0,3,2},{3,2,1,0},{2,3,0,1}};
  std::array<Complex, 103> pilot {};
  Complex dc {};
  for (int s = 0; s < 103; ++s)
    {
      auto tone = [=] (int k) { return Complex (iq[4*s+k], iq[412+4*s+k]); };
      pilot[s] = s % 33 < 4 ? tone (sync[s/33][s%33])
                             : 0.25f * (tone (0) + tone (1) + tone (2) + tone (3));
      dc += pilot[s];
    }
  Complex rotation {}, turn {};
  float const power = ft2_fit_pilot (pilot, false, rotation, turn, 4);
  if (!(power > 1.25f * std::norm (dc))) return false;
  std::array<float, 824> adjusted {};
  for (int s = 0; s < 103; ++s, rotation *= turn)
    for (int i = 4*s; i < 4*s+4; ++i)
      {
        Complex const z = rotation * Complex (iq[i], iq[412+i]);
        adjusted[i] = z.real ();
        adjusted[412+i] = z.imag ();
      }
  ftx_ft2_phase_marginal_c (adjusted.data (), ext, 0.174532925f, llr);
  return true;
}

// Estimate local noise from quadrature, without selecting a winning tone.
extern "C" void ftx_ft2_local_noise_llr_c (float const* scores, float const* ext, float* llr)
{
  std::array<float, 103> energy {};
  float total = 0.f;
  for (int s = 0; s < 103; ++s)
    {
      for (int k = 0; k < 4; ++k)
        {
          float const q = scores[412 + 4*s + k];
          energy[s] += q*q;
        }
      total += energy[s];
    }
  float const mean = total / 103.f;
  std::array<float, 412> adjusted;
  for (int s = 0; s < 103; ++s)
    {
      float const local = (energy[std::max (s-1, 0)] + 2.f*energy[s] + energy[std::min (s+1, 102)]) * 0.25f;
      float const gain = mean > kTiny ? std::clamp (2.f*mean / (mean+local), 0.5f, 1.5f) : 1.f;
      for (int k = 4*s; k < 4*s+4; ++k) adjusted[k] = scores[k] * gain;
    }
  ftx_ft2_bicm_c (adjusted.data (), ext, llr);
}

// A residual timing offset rotates the four FFT bins by different angles.
// Preserve the fitted phase at the band centre and the original bit prior.
extern "C" void ftx_ft2_timing_llr_c (float const* scores, float const* ext, float dt, float* llr)
{
  constexpr int gray[] = {0, 1, 3, 2};
  std::array<float, 412> adjusted;
  for (int i = 0; i < 4; ++i)
    {
      auto const r = std::polar (1.f, 6.2831853f * dt * (gray[i]-1.5f) / 32.f);
      for (int j = i; j < 412; j += 4)
        adjusted[j] = scores[j] * r.real () - scores[412+j] * r.imag ();
    }
  ftx_ft2_bicm_c (adjusted.data (), ext, llr);
}

// A linear frequency drift produces quadratic phase about the frame centre.
// Refit residual carrier for each drift to avoid locking to a side peak.
extern "C" void ftx_ft2_drift_llr_c (float const* scores, float const* ext, float* llr)
{
  constexpr int sync[4][4] = {{0,1,2,3}, {1,0,3,2}, {3,2,1,0}, {2,3,0,1}};
  static auto const curves = [] {
    std::array<std::array<Complex, 103>, 9> table {};
    for (int b = -4; b <= 4; ++b)
      for (int s = 0; s < 103; ++s)
        table[b+4][s] = std::polar (1.f, -3.14159265f * 0.024f * (0.5f*b) * (s-51)*(s-51) / 102.f);
    return table;
  } ();
  auto iq = [scores] (int i) { return Complex (scores[i], scores[412+i]); };
  std::array<Complex, 103> pilot {};
  for (int s = 0; s < 103; ++s)
    if (s % 33 < 4)
      pilot[s] = iq (4*s + sync[s/33][s%33]);
    else
      for (int i = 0; i < 4; ++i) pilot[s] += 0.25f * iq (4*s+i);
  float best = 0.f;
  Complex rot {1.f, 0.f}, step {1.f, 0.f};
  int selected = 4;
  for (int b = 0; b < 9; ++b)
    {
      std::array<Complex, 103> corrected;
      for (int s = 0; s < 103; ++s) corrected[s] = pilot[s] * curves[b][s];
      Complex r {}, d {};
      float const power = ft2_fit_pilot (corrected, false, r, d, 12);
      if (power > best) { best = power; rot = r; step = d; selected = b; }
    }
  std::array<float, 412> adjusted;
  for (int s = 0; s < 103; ++s, rot *= step)
    for (int i = 4*s; i < 4*s+4; ++i)
      adjusted[i] = std::real (iq (i) * curves[selected][s] * rot);
  ftx_ft2_bicm_c (adjusted.data (), ext, llr);
}

extern "C" void ftx_ft2_joint_scores_c (Complex const* cs, float const* beta, int count,
                                       float* llr, float* previous, float* joint, float* priorJoint,
                                       float* scores, float* priorScores)
{
  constexpr int tones[4][4] = {{0,1,3,2},{1,0,2,3},{2,3,1,0},{3,2,0,1}};
  constexpr int gray[4] = {0,1,3,2};
  std::array<float, 412> sum {};
  std::array<float, 412> refined {};
  static auto const timingGrid = [] {
    constexpr int offsets[] = {0, -2, 2, -4, 4};
    std::array<std::array<Complex, 4>, 5> grid {};
    for (int j = 0; j < 5; ++j)
      for (int k = 0; k < 4; ++k)
        grid[j][k] = std::polar (1.f, 6.28318530718f * k * offsets[j] / 32.f);
    return grid;
  } ();
  std::array<float, 174> const noPrior {};
  for (int slot = count - 1; slot >= 0; --slot)
    {
      if (!slot) ftx_ft2_bicm_c (sum.data (), noPrior.data (), previous);
      if (!slot && priorJoint) ftx_ft2_bicm_c (refined.data (), noPrior.data (), priorJoint);
      if (!slot && priorScores) std::copy (refined.begin (), refined.end (), priorScores);
      auto c = cs + 412 * slot;
      float best = 0.f;
      Complex rot {}, step {};
      std::array<Complex, 4> timing {};
      // Timing error adds a linear phase ramp across the four tone bins.
      for (auto const& shift : timingGrid)
        {
          std::array<Complex, 103> pilot {};
          for (int s = 0; s < 103; ++s)
            if (s % 33 < 4)
              {
                int const k = tones[s/33][s%33];
                pilot[s] = c[4*s+k] * shift[k];
              }
            else
              for (int k = 0; k < 4; ++k) pilot[s] += 0.25f * c[4*s+k] * shift[k];
          Complex r {}, d {};
          float const power = ft2_fit_pilot (pilot, false, r, d, 64);
          if (power > best) { best = power; rot = r; step = d; timing = shift; }
        }
      float const gain = std::sqrt (8.f * beta[slot]);
      if (joint)
        {
          // Use earlier bursts as a soft tone prior. Fit timing, frequency
          // and phase on this burst without modifying the original history.
          Complex r = rot, d = step;
          auto jointTiming = timing;
          if (slot < count - 1)
            {
              std::array<Complex, 412> weighted {};
              float const scale = 0.5f / std::sqrt (float (count - slot - 1));
              for (int s = 0; s < 103; ++s)
                {
                  if (s % 33 < 4)
                    {
                      int const k = tones[s/33][s%33];
                      weighted[4*s+k] = c[4*s+k];
                      continue;
                    }
                  auto w = sum.data () + 4*s;
                  float const peak = *std::max_element (w, w + 4);
                  float total = 0.f;
                  for (int i = 0; i < 4; ++i)
                    {
                      float const p = std::exp ((w[i] - peak) * scale);
                      weighted[4*s+gray[i]] = p * c[4*s+gray[i]];
                      total += p;
                    }
                  for (int k = 0; k < 4; ++k) weighted[4*s+k] /= total;
                }
              float peakPower = 0.f;
              for (auto const& shift : timingGrid)
                {
                  std::array<Complex, 103> pilot {};
                  for (int s = 0; s < 103; ++s)
                    for (int k = 0; k < 4; ++k) pilot[s] += weighted[4*s+k] * shift[k];
                  Complex phase {}, delta {};
                  float const power = ft2_fit_pilot (pilot, false, phase, delta, 64);
                  if (power > peakPower)
                    {
                      peakPower = power;
                      r = phase;
                      d = delta;
                      jointTiming = shift;
                    }
                }
            }
          for (int s = 0; s < 103; ++s, r *= d)
            for (int i = 0; i < 4; ++i)
              refined[4*s+i] += gain * std::real (c[4*s+gray[i]] * jointTiming[gray[i]] * r);
        }
      for (int s = 0; s < 103; ++s, rot *= step)
        for (int i = 0; i < 4; ++i)
          sum[4*s+i] += gain * std::real (c[4*s+gray[i]] * timing[gray[i]] * rot);
    }
  ftx_ft2_bicm_c (sum.data (), noPrior.data (), llr);
  if (joint) ftx_ft2_bicm_c (refined.data (), noPrior.data (), joint);
  if (scores) std::copy (refined.begin (), refined.end (), scores);
}

extern "C" void ftx_ft2_joint_accum_c (Complex const* cs, float const* beta, int count,
                                       float* llr, float* previous, float* joint, float* priorJoint)
{
  ftx_ft2_joint_scores_c (cs, beta, count, llr, previous, joint, priorJoint, nullptr, nullptr);
}

extern "C" void ftx_ft2_aligned_accum_c (Complex const* cs, float const* beta, int count,
                                         float* llr, float* previous)
{
  ftx_ft2_joint_accum_c (cs, beta, count, llr, previous, nullptr, nullptr);
}

extern "C" void ftx_ft2_phase_weights_c (Complex const* cs, float const* beta, int count,
                                       float* llr, float* previous, float* weighted, float* previousWeighted)
{
  constexpr int tones[4][4] = {{0,1,3,2},{1,0,2,3},{2,3,1,0},{3,2,0,1}};
  constexpr int gray[4] = {0,1,3,2};
  std::array<float, 103 * 4> scores {};
  std::array<float, 103 * 4> combined {};
  std::array<float, 174> const noPrior {};
  // Oldest first. Snapshot the historical sum before adding the current
  // burst so the stale-message check uses exactly the same demodulator.
  for (int slot = count - 1; slot >= 0; --slot)
    {
      if (slot == 0) ftx_ft2_bicm_c (scores.data (), noPrior.data (), previous);
      if (slot == 0 && previousWeighted) ftx_ft2_bicm_c (combined.data (), noPrior.data (), previousWeighted);
      auto const* c = cs + slot * 103 * 4;
      std::array<Complex, 103> pilot {};
      for (int s = 0; s < 103; ++s)
        {
          auto w = c + 4*s;
          pilot[s] = s % 33 < 4 ? w[tones[s/33][s%33]] : 0.25f * (w[0]+w[1]+w[2]+w[3]);
        }
      Complex rot {}, step {};
      if (!ft2_fit_pilot (pilot, false, rot, step)) continue;
      float const gain = std::sqrt (8.f * beta[slot]);
      // Estimate alignment from the pilot alone, independently per slot.
      Complex sum {}, r = rot;
      float energy = 0.f;
      for (auto sample : pilot)
        {
          sum += sample * r;
          energy += std::norm (sample);
          r *= step;
        }
      // Coherent power divided by total energy is about one for a
      // random phase at a fixed frequency. Saturate at 12 and retain
      // a tenth of each usable burst even when the fit is weak.
      if (!(energy > 0.f)) continue;
      float const weight = std::clamp (std::norm (sum) / (energy * 12.f), 0.1f, 1.f);
      for (int s = 0; s < 103; ++s, rot *= step)
        for (int i = 0; i < 4; ++i)
          {
            float const value = gain * std::real (c[4*s+gray[i]] * rot);
            scores[4*s+i] += value;
            combined[4*s+i] += weight * value;
          }
    }
  ftx_ft2_bicm_c (scores.data (), noPrior.data (), llr);
  if (weighted) ftx_ft2_bicm_c (combined.data (), noPrior.data (), weighted);
}

extern "C" void ftx_ft2_phase_accum_c (Complex const* cs, float const* beta, int count,
                                       float* llr, float* previous)
{
  ftx_ft2_phase_weights_c (cs, beta, count, llr, previous, nullptr, nullptr);
}

extern "C" void ftx_ft2_symbol_spectra_c (Complex const* cd, Complex* cs_out, float* beta_out)
{
  constexpr int NN = 103;
  constexpr int NSS = 32;
  std::array<std::array<float, 4>, NN> pwr {};
  for (int k = 0; k < NN; ++k)
    {
      std::array<Complex, 4> tones {};
      std::array<float, 4> mags {};
      std::array<float, 4> power {};
      fft_symbol_4tones (cd + k * NSS, tones, mags, &power);
      for (int j = 0; j < 4; ++j)
        {
          cs_out[k * 4 + j] = tones[static_cast<size_t> (j)];
        }
      pwr[static_cast<size_t> (k)] = power;
    }
  float const noise_var = ft2_legacy_base_noise_var (pwr);
  *beta_out = clamp_value (0.5f / noise_var, 0.01f, 50.0f);
}

// Bit-metrics dalla SOMMA di piu' slot. Stesse ipotesi a 1, 2 e 4 simboli del
// demodulatore (run_ft2_bitmetrics_impl, ramo non equalizzato), ma l'energia
// di ogni ipotesi e' sommata sugli slot, ciascuno col proprio beta: la somma
// coerente resta DENTRO lo slot (fase continua fra simboli vicini), fra slot
// diversi si sommano le energie (fase indipendente). E' la combinazione
// quadratica classica; il Monte Carlo (lab/tools/slot_accumulo.py) la da'
// entro 0,05 dB dalla verosimiglianza esatta. Con nslot = 1 riproduce il
// ramo base. cs = [nslot][103*4], beta = [nslot].
extern "C" void ftx_ft2_bitmetrics_accum_c (Complex const* cs, float const* beta, int nslot,
                                            float* bitmetrics)
{
  static std::array<int, 4> const graymap {{0, 1, 3, 2}};
  constexpr int NN = 103;
  constexpr int rows = 2 * NN;
  std::fill (bitmetrics, bitmetrics + rows * 3, 0.0f);
  if (!cs || !beta || nslot <= 0)
    {
      return;
    }

  FtxLseWorkspace lse_work;
  for (int nseq = 1; nseq <= 3; ++nseq)
    {
      int const nsym = (nseq == 1 ? 1 : (nseq == 2 ? 2 : 4));
      int const nt = 1 << (2 * nsym);
      int const ibmax = (nsym == 1 ? 1 : (nsym == 2 ? 3 : 7));
      std::array<Complex, 256> sums {};
      std::array<float, 256> sp {};
      for (int ks = 1; ks <= NN - nsym + 1; ks += nsym)
        {
          std::fill_n (sp.begin (), nt, 0.0f);
          for (int s = 0; s < nslot; ++s)
            {
              Complex const* c = cs + static_cast<size_t> (s) * NN * 4;
              ftx_build_group_sums (
                  4, nsym,
                  [c, ks] (int symbol, int value) {
                    return c[(ks - 1 + symbol) * 4 + graymap[static_cast<size_t> (value)]];
                  },
                  sums.data ());
              for (int i = 0; i < nt; ++i)
                {
                  sp[static_cast<size_t> (i)] +=
                      (beta[s] / static_cast<float> (nsym)) * abs2 (sums[static_cast<size_t> (i)]);
                }
            }

          std::array<float, 8> group_metric {};
          ftx_group_bit_lse (sp.data (), nt, ibmax + 1, group_metric.data (), lse_work);

          int const ipt = 1 + (ks - 1) * 2;
          for (int ib = 0; ib <= ibmax; ++ib)
            {
              if (ipt + ib > rows)
                {
                  continue;
                }
              bm_at (bitmetrics, rows, ipt + ib - 1, nseq - 1) =
                  group_metric[static_cast<size_t> (ibmax - ib)];
            }
        }
    }

  normalizebmet_cpp (bitmetrics + rows * 0, rows);
  finalize_ft2_bitmetric_columns (bitmetrics, rows);
}

extern "C" void ftx_ft2_channel_est_c (Complex const* cd, Complex* cd_eq, float* ch_snr)
{
  if (!cd || !cd_eq || !ch_snr)
    {
      return;
    }

  ft2_channel_est_cpp (cd, cd_eq, ch_snr);
}

extern "C" void ftx_ft2_bitmetrics_diag_c (Complex const* cd,
                                           float* bitmetrics_final,
                                           float* bitmetrics_base,
                                           float* bmet_eq_raw,
                                           float* bmet_eq,
                                           Complex* cd_eq,
                                           float* ch_snr,
                                           int* badsync,
                                           int* use_cheq,
                                           float* snr_min,
                                           float* snr_max,
                                           float* snr_mean,
                                           float* fading_depth,
                                           float* noise_var,
                                           float* noise_var_eq)
{
  run_ft2_bitmetrics_impl (cd, bitmetrics_final, badsync,
                           true,
                           bitmetrics_base, bmet_eq_raw, bmet_eq, cd_eq, ch_snr, use_cheq,
                           snr_min, snr_max, snr_mean, fading_depth, noise_var, noise_var_eq);
}

// Fading tracker for FT4 and FT2: forward-backward over the strength, the
// residual frequency and the phase of the carrier.
//
// Both modes send 103 symbols of 4-GFSK with h = 1, so the transmitted tone of
// every symbol carries the same carrier phase. The metrics above add up four
// symbols at most and then forget the phase. The tracker carries it through the
// whole frame, unknown symbols included, and through a fade:
//
//   strength   three levels, visited as on a Rayleigh channel: every symbol
//              weighs as much as the signal is strong there
//   frequency  steps of exactly one phase bin per symbol, 1.3 Hz in FT4 and
//              2.6 Hz in FT2: turning the phase is a plain rotation of the bins.
//              With finer steps the rounding would blur the phase more than the
//              channel does, because these symbols are so short
//   phase      16 bins; it moves faster at the bottom of a fade
//
// The sync search leaves errors that matter here: a delay of one sample turns
// tone t by t * 11.25 degrees. ftx_short_fading_align_c finds the timing and the
// fraction of a frequency step that explain the whole frame best.
//
// The likelihood of the frame also tells a right word from a wrong one, see
// ftx_short_fading_information_c. Detector/FtxShortFading.hpp puts tracker and
// corrector together.
namespace
{

constexpr int kShortSymbols = 103;
constexpr int kShortPhases = 16;            // the innermost index of every loop
constexpr int kShortFreqs = 5;              // -2..2 phase bins per symbol
constexpr int kShortLevelStates = kShortFreqs * kShortPhases;
constexpr int kShortSpread = 2;             // bins, farthest phase step of the channel in one symbol
constexpr float kShortFreqWalk = 0.02f;     // to either neighbouring frequency, per symbol

using ShortSpectra = std::array<Complex, kShortSymbols * 4>;
using ShortPhases = std::array<float, kShortPhases>;

template<int Levels>
struct ShortFadeModel
{
  std::array<float, Levels> gain {};                         // amplitude over the RMS amplitude
  std::array<float, Levels> start {};                        // probability of each level
  std::array<std::array<float, Levels>, Levels> step {};     // [from][to], per symbol
  std::array<std::array<float, kShortSpread + 1>, Levels> spread {};   // of the phase, by distance in bins
};

template<int Levels>
ShortFadeModel<Levels> make_short_fade_model (std::array<float, Levels> const& gain,
                                              std::array<float, Levels> const& start,
                                              std::array<std::array<float, Levels>, Levels> const& step,
                                              std::array<float, Levels> const& sigma_deg)
{
  ShortFadeModel<Levels> model;
  model.gain = gain;
  model.start = start;
  model.step = step;
  for (size_t a = 0; a < Levels; ++a)
    {
      // Mass of a normal distribution in each phase bin.
      float const unit = 360.0f / (kShortPhases * sigma_deg[a] * 1.41421356f);
      float sum = 0.0f;
      for (int j = 0; j <= kShortSpread; ++j)
        {
          float const x = static_cast<float> (j) * unit;
          float const w = std::erf (x + 0.5f * unit) - std::erf (x - 0.5f * unit);
          model.spread[a][static_cast<size_t> (j)] = w;
          sum += j ? 2.0f * w : w;
        }
      for (float& w : model.spread[a]) w /= sum;
    }
  return model;
}

// One strength is enough to choose timing and frequency.
ShortFadeModel<1> const& short_steady_model ()
{
  static ShortFadeModel<1> const model = make_short_fade_model<1> ({1.0f}, {1.0f}, {{{1.0f}}}, {8.0f});
  return model;
}

ShortFadeModel<3> const& short_fading_model ()
{
  static ShortFadeModel<3> const model = make_short_fade_model<3> (
      {0.40f, 0.85f, 1.40f}, {0.26f, 0.44f, 0.30f},
      {{{0.9214f, 0.0786f, 0.0f}, {0.0464f, 0.9f, 0.0536f}, {0.0f, 0.0786f, 0.9214f}}},
      {15.0f, 8.0f, 5.0f});
  return model;
}

int short_pilot_tone (int symbol)
{
  static int const sync[4][4] = {{0, 1, 3, 2}, {1, 0, 2, 3}, {2, 3, 1, 0}, {3, 2, 0, 1}};
  int const place = symbol % 33;
  return place < 4 ? sync[symbol / 33][place] : -1;
}

struct ShortFadePower
{
  std::array<float, 4> noise {};   // of each tone
  float mean_noise {};
  float signal {};                 // mean over the frame
};

// Es/N0 kept where tracking makes sense.
void short_fade_limit_signal (ShortFadePower& power)
{
  power.signal = clamp_value (power.signal, 0.25f * power.mean_noise, 40.0f * power.mean_noise);
}

// From the 16 pilots. The noise is measured tone by tone, because a neighbour in
// frequency raises some of them only, and pulled towards the mean of all.
bool short_fade_pilot_power (ShortSpectra const& cs, ShortFadePower& power)
{
  constexpr double kMeanWeight = 20.0;     // against 12 readings of each tone
  std::array<double, 4> off_tone {};
  double on_tone = 0.0;
  for (int k = 0; k < kShortSymbols; ++k)
    {
      int const pilot = short_pilot_tone (k);
      if (pilot < 0) continue;
      for (int t = 0; t < 4; ++t)
        (t == pilot ? on_tone : off_tone[static_cast<size_t> (t)]) += std::norm (cs[static_cast<size_t> (k * 4 + t)]);
    }
  double noise = 0.0;
  for (double v : off_tone) noise += v / 48.0;
  for (size_t t = 0; t < 4; ++t)
    power.noise[t] = static_cast<float> ((kMeanWeight * noise + off_tone[t]) / (kMeanWeight + 12.0));
  power.mean_noise = static_cast<float> (noise);
  power.signal = static_cast<float> (on_tone / 16.0 - noise);
  return noise > 0.0 && std::isfinite (noise) && std::isfinite (on_tone);
}

// Added in pairs, which does not wait for one addition after the other.
inline float sum_of_phases (ShortPhases const& v)
{
  std::array<float, 8> half;
  for (size_t i = 0; i < 8; ++i) half[i] = v[i] + v[i + 8];
  return ((half[0] + half[4]) + (half[1] + half[5])) + ((half[2] + half[6]) + (half[3] + half[7]));
}

// Forward-backward over strength x residual frequency x phase.
// Returns the log-likelihood of the frame against noise alone, or -infinity
// when it cannot be computed.
// la: decoder feedback, natural log odds of a 1. tones: [103], -1 where unknown;
// without them the pilots are known and the data are not. raw: [174] LLR, or
// nullptr when only the likelihood is wanted.
// power: with `refine`, replaced by what the posterior says of the whole frame
// (one step of EM); 16 pilots alone measure it with an error of 1 dB and more.
template<int Levels>
double short_fade_trellis (ShortFadeModel<Levels> const& model, ShortSpectra const& cs, ShortFadePower& power,
                           float const* la, int const* tones, float* raw, bool refine)
{
  constexpr int NN = kShortSymbols;
  constexpr int NP = kShortPhases;
  constexpr int NF = kShortFreqs;
  constexpr int kStates = Levels * kShortLevelStates;
  constexpr double kFailed = -std::numeric_limits<double>::infinity ();
  // A strong signal would push the products below the normal range of a float,
  // where some processors are very slow.
  constexpr float kFloor = 1.0e-10f;
  constexpr float kLeast = -35.0f;
  static int const graymap[4] = {0, 1, 3, 2};
  struct Circle { ShortPhases c {}, s {}; };
  static Circle const circle = [] {
    Circle v;
    for (size_t p = 0; p < NP; ++p)
      {
        double const angle = 6.283185307179586 * static_cast<double> (p) / NP;
        v.c[p] = static_cast<float> (std::cos (angle));
        v.s[p] = static_cast<float> (std::sin (angle));
      }
    return v;
  } ();

  DECODIUM_THREAD_OBJECT (std::vector<float>, tone_store, {});
  DECODIUM_THREAD_OBJECT (std::vector<float>, symbol_store, {});
  DECODIUM_THREAD_OBJECT (std::vector<float>, alpha_store, {});
  tone_store.resize (static_cast<size_t> (NN) * Levels * 4 * NP);
  symbol_store.resize (static_cast<size_t> (NN) * Levels * NP);
  alpha_store.resize (static_cast<size_t> (NN) * kStates);
  float* const tone_like = tone_store.data ();       // [symbol][level][tone][phase]
  float* const symbol_like = symbol_store.data ();   // [symbol][level][phase]
  float* const alpha = alpha_store.data ();          // [symbol][level][frequency][phase]
  auto const data_symbol = [] (int k) { return static_cast<size_t> (k - 4 * (1 + k / 33)); };

  std::array<std::array<float, 4>, 87> tone_prior;
  std::array<std::array<float, 2>, 87> bit_odds;
  for (size_t d = 0; d < 87; ++d)
    {
      for (size_t ib = 0; ib < 2; ++ib)
        bit_odds[d][ib] = la ? decodium::ftx_expf (clamp_value (la[2 * d + ib], -20.0f, 20.0f)) : 1.0f;
      float const inv = 1.0f / ((1.0f + bit_odds[d][0]) * (1.0f + bit_odds[d][1]));
      for (int i = 0; i < 4; ++i)
        tone_prior[d][static_cast<size_t> (graymap[i])] =
            inv * (i & 2 ? bit_odds[d][0] : 1.0f) * (i & 1 ? bit_odds[d][1] : 1.0f);
    }

  // Log-likelihood ratio of a reading y on the carrier: slope * Re (y / carrier) - base.
  std::array<std::array<float, 4>, Levels> slope, base;
  std::array<float, 4> limit;
  for (size_t t = 0; t < 4; ++t)
    {
      float strongest = 0.0f;
      for (size_t a = 0; a < Levels; ++a)
        {
          float const amplitude = std::sqrt (power.signal) * model.gain[a];
          slope[a][t] = 2.0f * amplitude / power.noise[t];
          base[a][t] = amplitude * amplitude / power.noise[t];
          strongest = std::max (strongest, amplitude);
        }
      // A bin louder than the signal can be holds somebody else.
      limit[t] = strongest + 2.0f * std::sqrt (power.noise[t]);
    }

  double loglik = 0.0;
  for (int k = 0; k < NN; ++k)
    {
      int const pilot = short_pilot_tone (k);
      int const known = tones ? tones[k] : pilot;
      size_t const first = static_cast<size_t> (known >= 0 ? known : 0);
      size_t const last = static_cast<size_t> (known >= 0 ? known : 3);
      std::array<Complex, 4> bins {};
      float top = -std::numeric_limits<float>::infinity ();
      for (size_t t = first; t <= last; ++t)
        {
          Complex z = cs[static_cast<size_t> (k) * 4 + t];
          float level = std::sqrt (std::norm (z));
          if (level > limit[t])
            {
              z *= limit[t] / level;
              level = limit[t];
            }
          bins[t] = z;
          for (size_t a = 0; a < Levels; ++a) top = std::max (top, slope[a][t] * level - base[a][t]);
        }
      loglik += top;
      for (size_t a = 0; a < Levels; ++a)
        {
          float* const likes = tone_like + (static_cast<size_t> (k) * Levels + a) * 4 * NP;
          float* const sum = symbol_like + (static_cast<size_t> (k) * Levels + a) * NP;
          std::fill_n (sum, NP, kTiny);
          for (size_t t = first; t <= last; ++t)
            {
              float const re = slope[a][t] * bins[t].real ();
              float const im = slope[a][t] * bins[t].imag ();
              float const down = base[a][t] + top;
              float const prior = known >= 0 ? 1.0f : pilot >= 0 ? 0.25f : tone_prior[data_symbol (k)][t];
              float* const out = likes + t * NP;
              for (size_t p = 0; p < NP; ++p)
                {
                  // Never above 1.
                  float const x = re * circle.c[p] + im * circle.s[p] - down;
                  float const like = decodium::ftx_expf (x < kLeast ? kLeast : x);
                  out[p] = like;
                  sum[p] += prior * like;
                }
            }
        }
    }

  // One level, [frequency][phase]. The frequency walk is symmetric, so it serves both passes.
  auto const drift = [] (float const* in, float* out) {
    constexpr float w = kShortFreqWalk;
    for (int p = 0; p < NP; ++p) out[p] = (1.0f - w) * in[p] + w * in[p + NP];
    for (int i = NP; i < kShortLevelStates - NP; ++i) out[i] = (1.0f - 2.0f * w) * in[i] + w * (in[i - NP] + in[i + NP]);
    for (int i = kShortLevelStates - NP; i < kShortLevelStates; ++i) out[i] = (1.0f - w) * in[i] + w * in[i - NP];
  };
  // Rotation by the step of each frequency and spread. side: +1 forward, -1 backward.
  auto const turn = [] (float const* in, std::array<float, kShortSpread + 1> const& spread, int side, float* out) {
    constexpr int kMargin = NF / 2 + kShortSpread;
    std::array<float, NP + 2 * kMargin> ring;      // both ends repeated: a rotation is a shifted read
    float const w0 = spread[0], w1 = spread[1], w2 = spread[2];
    for (int f = 0; f < NF; ++f, in += NP, out += NP)
      {
        std::copy_n (in, NP, ring.data () + kMargin);
        std::copy_n (in + NP - kMargin, kMargin, ring.data ());
        std::copy_n (in, kMargin, ring.data () + kMargin + NP);
        float const* const from = ring.data () + kMargin - side * (f - NF / 2);
        for (int p = 0; p < NP; ++p)
          out[p] = w0 * from[p] + w1 * (from[p - 1] + from[p + 1]) + w2 * (from[p - 2] + from[p + 2]);
      }
  };
  auto const weigh = [] (float const* in, float const* like, float* out) {
    for (int f = 0; f < NF; ++f)
      for (int p = 0; p < NP; ++p) out[f * NP + p] = in[f * NP + p] * like[p];
  };
  auto const total = [] (float const* in) {
    ShortPhases sum {};
    for (int i = 0; i < kStates; i += NP)
      for (int p = 0; p < NP; ++p) sum[static_cast<size_t> (p)] += in[i + p];
    return sum_of_phases (sum);
  };

  using LevelStates = std::array<float, kShortLevelStates>;
  std::array<float, kStates> work;
  for (size_t a = 0; a < Levels; ++a)
    std::fill_n (alpha + a * kShortLevelStates, kShortLevelStates, model.start[a] / kShortLevelStates);
  for (int k = 0; k + 1 < NN; ++k)
    {
      float const* const now = alpha + static_cast<size_t> (k) * kStates;
      float* const next = alpha + static_cast<size_t> (k + 1) * kStates;
      float const* const like = symbol_like + static_cast<size_t> (k) * Levels * NP;
      std::fill_n (next, kStates, 0.0f);
      for (size_t a = 0; a < Levels; ++a)
        {
          LevelStates weighed, drifted, moved;
          weigh (now + a * kShortLevelStates, like + a * NP, weighed.data ());
          drift (weighed.data (), drifted.data ());
          turn (drifted.data (), model.spread[a], 1, moved.data ());
          for (size_t b = 0; b < Levels; ++b)
            {
              float const w = model.step[a][b];
              if (!(w > 0.0f)) continue;
              float* const to = next + b * kShortLevelStates;
              for (size_t i = 0; i < kShortLevelStates; ++i) to[i] += w * moved[i];
            }
        }
      float const sum = total (next);
      if (!(sum > 0.0f) || !std::isfinite (sum)) return kFailed;
      float const inv = 1.0f / sum;
      for (int i = 0; i < kStates; ++i) next[i] = next[i] * inv + kFloor;
      loglik += std::log (sum);
    }

  std::array<float, kStates> beta;
  beta.fill (1.0f);
  double energy = 0.0, on = 0.0, weight = 0.0;                      // for `refine`: sums over the frame of
  std::array<double, 4> tone_energy {}, tone_on {}, tone_weight {};   // |y|^2, gain * Re (y / carrier), gain^2
  for (int k = NN - 1; k >= 0; --k)
    {
      float const* const now = alpha + static_cast<size_t> (k) * kStates;
      float const* const like = symbol_like + static_cast<size_t> (k) * Levels * NP;
      for (size_t a = 0; a < Levels; ++a)
        weigh (beta.data () + a * kShortLevelStates, like + a * NP, work.data () + a * kShortLevelStates);
      if (k == NN - 1)
        {
          std::array<float, kStates> joint;
          for (size_t i = 0; i < kStates; ++i) joint[i] = now[i] * work[i];
          float const sum = total (joint.data ());
          if (!(sum > 0.0f) || !std::isfinite (sum)) return kFailed;
          loglik += std::log (sum);
          if (!raw && !refine) return loglik;
        }
      int const pilot = short_pilot_tone (k);
      if (pilot < 0 || refine)
        {
          // Posterior of level and phase, the symbol itself left out.
          std::array<ShortPhases, Levels> around {};
          for (size_t a = 0; a < Levels; ++a)
            for (size_t f = 0; f < NF; ++f)
              {
                size_t const at = (a * NF + f) * NP;
                for (size_t p = 0; p < NP; ++p) around[a][p] += now[at + p] * beta[at + p];
              }
          float const* const likes = tone_like + static_cast<size_t> (k) * Levels * 4 * NP;
          std::array<float, 4> app {};
          for (size_t t = 0; t < 4; ++t)
            {
              if (pilot >= 0 && static_cast<int> (t) != pilot) continue;
              ShortPhases sum {};
              for (size_t a = 0; a < Levels; ++a)
                for (size_t p = 0; p < NP; ++p) sum[p] += around[a][p] * likes[(a * 4 + t) * NP + p];
              app[t] = sum_of_phases (sum);
            }
          if (refine)
            {
              std::array<float, 4> prior {{1.0f, 1.0f, 1.0f, 1.0f}};
              if (pilot < 0) prior = tone_prior[data_symbol (k)];
              double const mass = static_cast<double> (app[0]) * prior[0] + static_cast<double> (app[1]) * prior[1]
                                + static_cast<double> (app[2]) * prior[2] + static_cast<double> (app[3]) * prior[3];
              if (!(mass > 0.0) || !std::isfinite (mass)) return kFailed;
              for (size_t t = 0; t < 4; ++t)
                {
                  Complex const y = cs[static_cast<size_t> (k) * 4 + t];
                  tone_energy[t] += std::norm (y);
                  if (pilot >= 0 && static_cast<int> (t) != pilot) continue;
                  ShortPhases along {}, squares {};
                  for (size_t a = 0; a < Levels; ++a)
                    {
                      float const gain = model.gain[a];
                      for (size_t p = 0; p < NP; ++p)
                        {
                          float const w = gain * around[a][p] * likes[(a * 4 + t) * NP + p];
                          along[p] += w * (y.real () * circle.c[p] + y.imag () * circle.s[p]);
                          squares[p] += w * gain;
                        }
                    }
                  double const scale = prior[t] / mass;
                  tone_on[t] += scale * sum_of_phases (along);
                  tone_weight[t] += scale * sum_of_phases (squares);
                }
            }
          if (raw && pilot < 0)
            {
              size_t const d = data_symbol (k);
              float const odds0 = bit_odds[d][0], odds1 = bit_odds[d][1];
              // app is ordered by tone, the bits by the Gray map: 00 01 11 10.
              raw[2 * d] = std::log (kTiny + app[3] + odds1 * app[2]) - std::log (kTiny + app[0] + odds1 * app[1]);
              raw[2 * d + 1] = std::log (kTiny + app[1] + odds0 * app[2]) - std::log (kTiny + app[0] + odds0 * app[3]);
            }
        }
      if (k == 0) break;
      for (size_t a = 0; a < Levels; ++a)
        {
          LevelStates ahead {}, turned;
          for (size_t b = 0; b < Levels; ++b)
            {
              float const w = model.step[a][b];
              if (!(w > 0.0f)) continue;
              float const* const from = work.data () + b * kShortLevelStates;
              for (size_t i = 0; i < kShortLevelStates; ++i) ahead[i] += w * from[i];
            }
          turn (ahead.data (), model.spread[a], -1, turned.data ());
          drift (turned.data (), beta.data () + a * kShortLevelStates);
        }
      float const sum = total (beta.data ());
      if (!(sum > 0.0f) || !std::isfinite (sum)) return kFailed;
      float const inv = static_cast<float> (kStates) / sum;
      for (float& v : beta) v = v * inv + kFloor;
    }

  if (refine)
    {
      constexpr double kMeanWeight = 60.0;     // against 103 readings of each tone
      for (size_t t = 0; t < 4; ++t)
        {
          energy += tone_energy[t];
          on += tone_on[t];
          weight += tone_weight[t];
        }
      double const root = std::max (0.0, on / weight);
      auto const residual = [root] (double all, double along, double squares) {
        return all - 2.0 * root * along + root * root * squares;
      };
      power.signal = static_cast<float> (root * root);
      power.mean_noise = static_cast<float> (residual (energy, on, weight) / (4.0 * NN));
      for (size_t t = 0; t < 4; ++t)
        power.noise[t] = static_cast<float> (
            (kMeanWeight * power.mean_noise + residual (tone_energy[t], tone_on[t], tone_weight[t])) / (kMeanWeight + NN));
      short_fade_limit_signal (power);
    }
  return loglik;
}

ShortFadePower short_fade_power_from (float const* values)
{
  ShortFadePower power;
  std::copy_n (values, 4, power.noise.begin ());
  power.mean_noise = values[4];
  power.signal = values[5];
  return power;
}

// Of the 103 symbols that start at sample `first`; samples outside count as zero.
ShortSpectra short_fade_spectra (Complex const* samples, int count, int first)
{
  ShortSpectra result;
  for (int k = 0; k < kShortSymbols; ++k)
    {
      std::array<Complex, 32> symbol {};
      int const at = first + 32 * k;
      for (int n = std::max (0, -at); n < std::min (32, count - at); ++n) symbol[static_cast<size_t> (n)] = samples[at + n];
      std::array<Complex, 4> bins {};
      std::array<float, 4> unused {};
      fft_symbol_4tones (symbol.data (), bins, unused);
      std::copy (bins.begin (), bins.end (), result.begin () + 4 * k);
    }
  return result;
}

}

// Symbol spectra at the timing and the frequency that explain the frame best.
// samples: `count` samples of complex baseband, 32 per symbol, tone 0 at 0 Hz;
// the first symbol starts near `start`, samples outside count as zero.
// cs: [103][4]. power: [6], noise of each tone, their mean, signal. Both are
// for the functions below. info: [0] Es/N0, [1] timing correction in samples,
// [2] log-likelihood of the frame against noise alone, with a steady carrier.
// Returns 0 when there is no signal to speak of: most candidates are noise, and
// the first look, a tenth of the work, is enough for most of them.
extern "C" int ftx_short_fading_align_c (Complex const* samples, int count, int start,
                                         Complex* cs, float* power_out, float* info)
{
  constexpr int kReach = 4;
  constexpr double kFirstLook = 10.0;      // nats, before any correction
  constexpr double kSecondLook = 20.0;     // with timing and frequency corrected
  std::array<ShortSpectra, 2 * kReach + 1> tried;
  std::array<double, 2 * kReach + 1> score;
  score.fill (-std::numeric_limits<double>::infinity ());
  ShortFadePower power;
  auto const measure = [&] (int shift) {
    size_t const slot = static_cast<size_t> (shift + kReach);
    ShortSpectra& here = tried[slot];
    here = short_fade_spectra (samples, count, start + shift);
    if (shift == 0)
      {
        if (!short_fade_pilot_power (here, power)) return;
        short_fade_limit_signal (power);
      }
    // The search errors spread about 2 samples.
    score[slot] = short_fade_trellis (short_steady_model (), here, power, nullptr, nullptr, nullptr, false)
                - 0.05 * shift * shift;
  };

  std::fill_n (info, 3, 0.0f);
  measure (0);
  if (!(score[kReach] >= kFirstLook)) return 0;
  measure (-1);
  measure (1);
  // The score has one peak: go on only while it rises.
  int const way = score[kReach + 1] >= score[kReach - 1] ? 1 : -1;
  auto const at_shift = [&score] (int shift) { return score[static_cast<size_t> (shift + kReach)]; };
  for (int i = 1; i < kReach && at_shift (way * i) > at_shift (way * (i - 1)); ++i) measure (way * (i + 1));
  size_t const best = static_cast<size_t> (std::max_element (score.begin (), score.end ()) - score.begin ());
  float delay = 0.0f;
  if (best > 0 && best < 2 * kReach && std::isfinite (score[best - 1]) && std::isfinite (score[best + 1]))
    {
      double const bend = score[best - 1] - 2.0 * score[best] + score[best + 1];
      if (bend < -1.0e-6)
        delay = static_cast<float> (clamp_value (0.5 * (score[best - 1] - score[best + 1]) / bend, -0.5, 0.5));
    }
  // The rest of the delay is below one sample: only the turn of each tone.
  constexpr float kTwoPi = 6.28318530717958647692f;
  std::array<Complex, 4> late {};
  for (size_t t = 0; t < 4; ++t) late[t] = std::polar (1.0f, kTwoPi / 32.0f * delay * static_cast<float> (t));
  ShortSpectra& spectra = tried[best];
  for (size_t i = 0; i < spectra.size (); ++i) spectra[i] *= late[i % 4];
  if (!short_fade_pilot_power (spectra, power)) return 0;
  short_fade_limit_signal (power);

  // Frequency, in fractions of the step between two states. The score repeats
  // at every step, so three of them, a third of a step apart, tell the peak.
  auto const detuned = [&spectra] (float fraction) {
    ShortSpectra result;
    for (int k = 0; k < kShortSymbols; ++k)
      {
        Complex const back = std::polar (1.0f, -kTwoPi / kShortPhases * fraction * static_cast<float> (k - kShortSymbols / 2));
        for (size_t t = 0; t < 4; ++t)
          result[static_cast<size_t> (k) * 4 + t] = back * spectra[static_cast<size_t> (k) * 4 + t];
      }
    return result;
  };
  double across = 0.0, along = 0.0, highest = 0.0;
  for (int i = -1; i <= 1; ++i)
    {
      double const angle = 2.0943951023931955 * i;
      double const value = short_fade_trellis (short_steady_model (), detuned (static_cast<float> (i) / 3.0f), power,
                                               nullptr, nullptr, nullptr, false);
      if (!std::isfinite (value)) return 0;
      along += value * std::cos (angle);
      across += value * std::sin (angle);
      highest = std::max (highest, value);
    }
  if (highest < kSecondLook) return 0;
  ShortSpectra const result = detuned (static_cast<float> (std::atan2 (across, along)) / kTwoPi);

  if (!std::isfinite (short_fade_trellis (short_fading_model (), result, power, nullptr, nullptr, nullptr, true))) return 0;
  std::copy (result.begin (), result.end (), cs);
  std::copy (power.noise.begin (), power.noise.end (), power_out);
  power_out[4] = power.mean_noise;
  power_out[5] = power.signal;
  info[0] = power.signal / power.mean_noise;
  info[1] = static_cast<float> (best) - kReach + delay;
  info[2] = static_cast<float> (highest);
  return 1;
}

// Only the first look of ftx_short_fading_align_c: nats of the frame at exactly this place against
// noise alone, with a steady carrier. Below 10 there is nothing to decode.
extern "C" float ftx_short_fading_glance_c (Complex const* samples, int count, int start)
{
  ShortSpectra const spectra = short_fade_spectra (samples, count, start);
  ShortFadePower power;
  if (!short_fade_pilot_power (spectra, power)) return -std::numeric_limits<float>::infinity ();
  short_fade_limit_signal (power);
  return static_cast<float> (short_fade_trellis (short_steady_model (), spectra, power, nullptr, nullptr, nullptr, false));
}

// Bit metrics on the spectra from ftx_short_fading_align_c.
// la (optional, [174]): extrinsic information of the corrector, natural log
// odds of a 1. It enters twice, as in the trellis for FT8: the symbols the
// corrector is sure of hold the phase of the others, and each bit sees the
// other bit of its symbol. llr: [174], scale times the natural log odds of a
// 1, without la. info (optional): [0] mean information per bit, 0..1,
// [1] log-likelihood of the frame.
extern "C" int ftx_short_fading_metrics_c (Complex const* cs, float const* power_in, float scale, float const* la,
                                           float* llr, float* info)
{
  std::fill_n (llr, 174, 0.0f);
  ShortSpectra spectra;
  std::copy_n (cs, spectra.size (), spectra.begin ());
  ShortFadePower power = short_fade_power_from (power_in);
  std::array<float, 174> raw {};
  double const loglik = short_fade_trellis (short_fading_model (), spectra, power, la, nullptr, raw.data (), false);
  if (!std::isfinite (loglik)) return 0;
  double bits = 0.0;
  for (size_t i = 0; i < raw.size (); ++i)
    {
      llr[i] = scale * raw[i];
      double const wrong = 1.0 / (1.0 + std::exp (std::min (30.0, std::fabs (static_cast<double> (raw[i])))));
      bits += 1.0 + wrong * std::log2 (wrong) + (1.0 - wrong) * std::log2 (1.0 - wrong);
    }
  if (info)
    {
      info[0] = static_cast<float> (bits / 174.0);
      info[1] = static_cast<float> (loglik);
    }
  return 1;
}

// How much better (nats) this codeword explains the frame than unknown data
// symbols do; `unknown` is info[1] of ftx_short_fading_metrics_c without la.
// One of the 2^77 messages must earn 53.4 nats before it is likelier than all
// the others together. In 24000 windows of noise no word earned more than 51.
// At a station the danger is a neighbour of the word that was sent, with most
// of its symbols: one in about a thousand messages passes 54, the best earned 62.
extern "C" float ftx_short_fading_information_c (Complex const* cs, float const* power_in, signed char const* codeword,
                                                 float unknown)
{
  static int const graymap[4] = {0, 1, 3, 2};
  std::array<int, kShortSymbols> tones {};
  for (int k = 0; k < kShortSymbols; ++k)
    {
      int const pilot = short_pilot_tone (k);
      signed char const* const bits = codeword + (pilot >= 0 ? 0 : 2 * (k - 4 * (1 + k / 33)));
      tones[static_cast<size_t> (k)] = pilot >= 0 ? pilot : graymap[2 * (bits[0] != 0) + (bits[1] != 0)];
    }
  ShortSpectra spectra;
  std::copy_n (cs, spectra.size (), spectra.begin ());
  ShortFadePower power = short_fade_power_from (power_in);
  double const known = short_fade_trellis (short_fading_model (), spectra, power, nullptr, tones.data (), nullptr, false);
  return std::isfinite (known) ? static_cast<float> (known) - unknown : 0.0f;
}

// How much better (nats) the 16 pilots explain their symbols than unknown tones
// do; `unknown` as above.
extern "C" float ftx_short_fading_sync_c (Complex const* cs, float const* power_in, float unknown)
{
  std::array<int, kShortSymbols> tones {};
  tones.fill (-1);
  ShortSpectra spectra;
  std::copy_n (cs, spectra.size (), spectra.begin ());
  ShortFadePower power = short_fade_power_from (power_in);
  double const free = short_fade_trellis (short_fading_model (), spectra, power, nullptr, tones.data (), nullptr, false);
  return std::isfinite (free) ? unknown - static_cast<float> (free) : 0.0f;
}

// Phase-tracking bit metrics for FT8: forward-backward (BCJR) over a
// quantised carrier-phase x residual-frequency trellis.
//
// FT8 is continuous-phase 8-GFSK with h = 1: in the symbol-spaced spectra
// cs[79][8] the transmitted tone of every symbol carries the SAME carrier
// phase, up to the slowly varying channel phase and a residual frequency
// error. The blind metrics throw that away (|sum| over 1..3 symbols); the
// Costas-anchored coherent metrics interpolate the phase between three
// anchors only. Here the phase is a hidden Markov state:
//
//   phase[k+1] = phase[k] + 2*pi*df[k]*Tsym + w,   w ~ N(0, sigma^2)
//   df[k+1]    = df[k] or a neighbouring frequency state (prob. freq_walk)
//
// with NP phase states and NF frequency states kDfHz apart, i.e. the residual
// frequency error left by the 0.5 Hz sync grid (and a slow drift) is tracked
// inside the trellis instead of being searched beforehand. The 21 Costas
// symbols are pilots (tone known), data symbols have a uniform tone prior.
// Amplitude and noise variance are estimated from the data: noise from the
// 147 off-tone bins of the Costas symbols, amplitude from the Costas tones,
// then optionally re-estimated from the posteriors (em_rounds).
//
// Like the coherent and BICM metrics this is an EXTRA attempt, never a
// replacement of the blind ones.
//
// cs: [79][8] symbol spectra from ftx_ft8_bitmetrics_capture_c (not tone
// equalised). llr: [174], Decodium convention (positive = bit 1), RMS
// normalised and multiplied by `scale` like the other FT8 metrics.
// info (optional, 4 floats): RMS of the unnormalised LLRs, mean residual
// frequency (Hz), estimated Es/N0 (linear), log-likelihood of the frame.
// min_esn0: the attempt is skipped (return 0) when the pilot estimate of
// Es/N0 is below this value; most sync candidates are noise and stop here.
// Returns 1 on success, 0 when skipped or no usable estimate exists (llr zeroed).
//
// la (optional, [174], LLR units, positive = bit 1): extrinsic information
// from the decoder (BICM-ID on top of the trellis, DECODIUM_FT8_BICM_V2_TRELLIS).
// It enters twice: as the tone prior of every data symbol in the phase
// recursion, so that the symbols the decoder is already sure of act as soft
// pilots, and in the bit marginalisation, where each bit sees the prior of
// the OTHER two bits of its symbol only (the output stays extrinsic).
// la = nullptr is the plain demodulator, bit for bit.
namespace
{

int ft8_bitmetrics_trellis_impl (Complex const* cs, float scale,
                                 float sigma_deg, float freq_walk,
                                 int em_rounds, float min_esn0,
                                 float const* la, float* llr, float* info)
{
  constexpr int NN = 79;
  constexpr int NP = 16;
  constexpr int NF = 15;
  constexpr int kMaxTaps = 24;
  constexpr float kDfHz = 0.11f;
  constexpr float kTsym = 0.16f;
  constexpr float kTwoPi = 6.28318530717958647692f;
  static int const icos7[7] = {3, 1, 4, 0, 6, 5, 2};
  static int const graymap[8] = {0, 1, 3, 2, 5, 6, 4, 7};
  static std::array<float, NP> const cos_p = [] {
    std::array<float, NP> v {};
    for (int p = 0; p < NP; ++p) v[static_cast<size_t> (p)] = std::cos (kTwoPi * static_cast<float> (p) / NP);
    return v;
  }();
  static std::array<float, NP> const sin_p = [] {
    std::array<float, NP> v {};
    for (int p = 0; p < NP; ++p) v[static_cast<size_t> (p)] = std::sin (kTwoPi * static_cast<float> (p) / NP);
    return v;
  }();

  std::fill_n (llr, 174, 0.0f);
  if (info) std::fill_n (info, 4, 0.0f);

  std::array<int, NN> pilot;
  pilot.fill (-1);
  for (int k = 0; k < 7; ++k)
    {
      pilot[static_cast<size_t> (k)] = icos7[k];
      pilot[static_cast<size_t> (k + 36)] = icos7[k];
      pilot[static_cast<size_t> (k + 72)] = icos7[k];
    }

  // First estimates from the pilots alone.
  double noise_sum = 0.0;
  double pilot_sum = 0.0;
  double total_sum = 0.0;
  for (int k = 0; k < NN; ++k)
    {
      for (int t = 0; t < 8; ++t)
        {
          double const pw = std::norm (cs[k * 8 + t]);
          total_sum += pw;
          if (pilot[static_cast<size_t> (k)] < 0) continue;
          if (t == pilot[static_cast<size_t> (k)]) pilot_sum += pw;
          else noise_sum += pw;
        }
    }
  float sigma2 = static_cast<float> (noise_sum / 147.0);
  if (!(sigma2 > 0.0f) || !std::isfinite (sigma2))
    {
      return 0;
    }
  float amp2 = static_cast<float> (pilot_sum / 21.0) - sigma2;
  if (amp2 < min_esn0 * sigma2)
    {
      return 0;           // cheap gate: the pilots show no usable signal
    }

  // Transition kernels: for each frequency state the probability mass of
  // N(advance, sigma^2) falling in each phase bin.
  // sigma is clamped to 1..60 degrees: the widest kernel then spans 19 phase
  // bins, inside kMaxTaps and inside the +-NP reach of convolve().
  float const sigma_bins = std::min (std::max (std::isfinite (sigma_deg) ? sigma_deg : 10.0f, 1.0f), 60.0f) * NP / 360.0f;
  std::array<std::array<float, kMaxTaps>, NF> taps {};
  std::array<int, NF> tap_lo {};
  std::array<int, NF> tap_n {};
  for (int f = 0; f < NF; ++f)
    {
      float const adv = static_cast<float> (f - NF / 2) * kDfHz * kTsym * NP;   // bins per symbol
      int const lo = static_cast<int> (std::floor (adv - 2.5f * sigma_bins));
      int const hi = static_cast<int> (std::ceil (adv + 2.5f * sigma_bins));
      if (lo < -NP || hi > NP || hi - lo + 1 > kMaxTaps)
        {
          return 0;       // cannot happen with the clamp above
        }
      int const n = hi - lo + 1;
      float sum = 0.0f;
      for (int j = 0; j < n; ++j)
        {
          float const a = (static_cast<float> (lo + j) - 0.5f - adv) / (sigma_bins * 1.41421356f);
          float const b = (static_cast<float> (lo + j) + 0.5f - adv) / (sigma_bins * 1.41421356f);
          float const w = 0.5f * (std::erf (b) - std::erf (a));
          taps[static_cast<size_t> (f)][static_cast<size_t> (j)] = w;
          sum += w;
        }
      for (int j = 0; j < n; ++j) taps[static_cast<size_t> (f)][static_cast<size_t> (j)] /= sum;
      tap_lo[static_cast<size_t> (f)] = lo;
      tap_n[static_cast<size_t> (f)] = n;
    }
  float const eps = std::max (0.0f, std::min (freq_walk, 0.3f));
  auto stay = [eps] (int f) {
    return 1.0f - eps * ((f > 0 ? 1.0f : 0.0f) + (f < NF - 1 ? 1.0f : 0.0f));
  };

  DECODIUM_THREAD_OBJECT (std::vector<float>, e_store, {});
  DECODIUM_THREAD_OBJECT (std::vector<float>, lk_store, {});
  DECODIUM_THREAD_OBJECT (std::vector<float>, alpha_store, {});
  e_store.resize (static_cast<size_t> (NN) * NP * 8);
  lk_store.resize (static_cast<size_t> (NN) * NP);
  alpha_store.resize (static_cast<size_t> (NN) * NF * NP);
  float* const e = e_store.data ();
  float* const lk = lk_store.data ();
  float* const alpha = alpha_store.data ();

  // Priors from the decoder: per data symbol the tone prior (indexed by
  // tone) and exp(la) of its three bits.
  std::array<std::array<float, 8>, 58> tone_prior {};
  std::array<std::array<float, 3>, 58> bit_odds {};
  if (la)
    {
      for (int d = 0; d < 58; ++d)
        {
          for (int ib = 0; ib < 3; ++ib)
            bit_odds[static_cast<size_t> (d)][static_cast<size_t> (ib)] =
                decodium::ftx_expf (std::max (-20.0f, std::min (la[3 * d + ib], 20.0f)));
          float sum = 0.0f;
          for (int i = 0; i < 8; ++i)
            {
              float v = 1.0f;
              for (int ib = 0; ib < 3; ++ib)
                if ((i >> (2 - ib)) & 1) v *= bit_odds[static_cast<size_t> (d)][static_cast<size_t> (ib)];
              tone_prior[static_cast<size_t> (d)][static_cast<size_t> (graymap[i])] = v;
              sum += v;
            }
          for (float& v : tone_prior[static_cast<size_t> (d)]) v /= sum;
        }
    }

  std::array<float, 174> raw {};
  double loglik = 0.0;
  double freq_mean = 0.0;
  for (int round = 0; round <= std::max (0, em_rounds); ++round)
    {
      // Es/N0 kept inside a sane window: below -6 dB there is nothing to
      // track, above 16 dB the blind metrics do not need help.
      amp2 = std::max (0.25f * sigma2, std::min (amp2, 40.0f * sigma2));
      float const amp = std::sqrt (amp2);
      float const c = 2.0f * amp / sigma2;

      loglik = 0.0;
      for (int k = 0; k < NN; ++k)
        {
          int const pt = pilot[static_cast<size_t> (k)];
          float ref = 0.0f;
          if (pt >= 0) ref = std::abs (cs[k * 8 + pt]);
          else
            for (int t = 0; t < 8; ++t) ref = std::max (ref, std::abs (cs[k * 8 + t]));
          float const offset = c * ref;
          loglik += offset;
          float* const ek = e + static_cast<size_t> (k) * NP * 8;
          float* const lkk = lk + static_cast<size_t> (k) * NP;
          std::fill_n (lkk, NP, 1.0e-30f);
          for (int t = 0; t < 8; ++t)
            {
              float const yr = c * cs[k * 8 + t].real ();
              float const yi = c * cs[k * 8 + t].imag ();
              float* const et = ek + t * NP;
              for (int p = 0; p < NP; ++p)
                {
                  float const x = yr * cos_p[static_cast<size_t> (p)] + yi * sin_p[static_cast<size_t> (p)] - offset;
                  et[p] = decodium::ftx_expf (std::min (x, 80.0f));
                }
              if (pt < 0 && la)
                {
                  float const w = tone_prior[static_cast<size_t> (k < 36 ? k - 7 : k - 14)][static_cast<size_t> (t)];
                  for (int p = 0; p < NP; ++p) lkk[p] += w * et[p];
                }
              else if (pt < 0)
                for (int p = 0; p < NP; ++p) lkk[p] += 0.125f * et[p];
              else if (t == pt)
                for (int p = 0; p < NP; ++p) lkk[p] += et[p];
            }
        }

      // Forward pass.
      std::array<std::array<float, NP>, NF> conv {};
      std::array<float, 3 * NP> ext {};
      auto convolve = [&] (float const* in, int f, bool forward, float* out) {
        for (int p = 0; p < NP; ++p)
          {
            ext[static_cast<size_t> (p)] = in[p];
            ext[static_cast<size_t> (p + NP)] = in[p];
            ext[static_cast<size_t> (p + 2 * NP)] = in[p];
          }
        int const lo = tap_lo[static_cast<size_t> (f)];
        int const n = tap_n[static_cast<size_t> (f)];
        float const* w = taps[static_cast<size_t> (f)].data ();
        // forward: out[p] = sum_j w[j] * in[p - (lo + j)]
        // backward: out[p] = sum_j w[j] * in[p + (lo + j)]
        std::fill_n (out, NP, 0.0f);
        for (int j = 0; j < n; ++j)
          {
            float const* const src = ext.data () + (forward ? NP - lo - j : NP + lo + j);
            float const wj = w[j];
            for (int p = 0; p < NP; ++p) out[p] += wj * src[p];
          }
      };
      for (int i = 0; i < NF * NP; ++i) alpha[i] = 1.0f / static_cast<float> (NF * NP);
      bool ok = true;
      for (int k = 0; k + 1 < NN && ok; ++k)
        {
          float const* const ak = alpha + static_cast<size_t> (k) * NF * NP;
          float* const an = alpha + static_cast<size_t> (k + 1) * NF * NP;
          float const* const lkk = lk + static_cast<size_t> (k) * NP;
          std::array<float, NP> g {};
          for (int f = 0; f < NF; ++f)
            {
              for (int p = 0; p < NP; ++p) g[static_cast<size_t> (p)] = ak[f * NP + p] * lkk[p];
              convolve (g.data (), f, true, conv[static_cast<size_t> (f)].data ());
            }
          float sum = 0.0f;
          for (int f = 0; f < NF; ++f)
            {
              float const s0 = stay (f);
              for (int p = 0; p < NP; ++p)
                {
                  float v = s0 * conv[static_cast<size_t> (f)][static_cast<size_t> (p)];
                  if (f > 0) v += eps * conv[static_cast<size_t> (f - 1)][static_cast<size_t> (p)];
                  if (f < NF - 1) v += eps * conv[static_cast<size_t> (f + 1)][static_cast<size_t> (p)];
                  an[f * NP + p] = v;
                  sum += v;
                }
            }
          if (!(sum > 0.0f) || !std::isfinite (sum)) { ok = false; break; }
          float const inv = 1.0f / sum;
          for (int i = 0; i < NF * NP; ++i) an[i] *= inv;
          loglik += std::log (sum);
        }
      if (!ok)
        {
          return 0;
        }

      // Backward pass, posteriors and bit metrics on the way.
      std::array<std::array<float, NP>, NF> beta {};
      std::array<std::array<float, NP>, NF> hmix {};
      for (auto& row : beta) row.fill (1.0f);
      double em_num = 0.0;
      freq_mean = 0.0;
      for (int k = NN - 1; k >= 0; --k)
        {
          float const* const ak = alpha + static_cast<size_t> (k) * NF * NP;
          float const* const ek = e + static_cast<size_t> (k) * NP * 8;
          float const* const lkk = lk + static_cast<size_t> (k) * NP;
          int const pt = pilot[static_cast<size_t> (k)];
          std::array<float, NP> wp {};
          float fnum = 0.0f;
          float fden = 0.0f;
          for (int f = 0; f < NF; ++f)
            {
              float fs = 0.0f;
              for (int p = 0; p < NP; ++p)
                {
                  float const v = ak[f * NP + p] * beta[static_cast<size_t> (f)][static_cast<size_t> (p)];
                  wp[static_cast<size_t> (p)] += v;
                  fs += v * lkk[p];
                }
              fnum += fs * static_cast<float> (f - NF / 2);
              fden += fs;
            }
          if (!(fden > 0.0f) || !std::isfinite (fden))
            {
              return 0;
            }
          if (k == NN - 1) loglik += std::log (fden);
          freq_mean += static_cast<double> (kDfHz * fnum / fden) / NN;

          std::array<float, 8> app {};
          float app_sum = 0.0f;
          float proj = 0.0f;
          for (int t = 0; t < 8; ++t)
            {
              if (pt >= 0 && t != pt) continue;
              float const yr = cs[k * 8 + t].real ();
              float const yi = cs[k * 8 + t].imag ();
              float const* const et = ek + t * NP;
              float v = 0.0f;
              float pr = 0.0f;
              for (int p = 0; p < NP; ++p)
                {
                  float const w = wp[static_cast<size_t> (p)] * et[p];
                  v += w;
                  pr += w * (yr * cos_p[static_cast<size_t> (p)] + yi * sin_p[static_cast<size_t> (p)]);
                }
              app[static_cast<size_t> (t)] = v;
              app_sum += v;
              proj += pr;
            }
          if (app_sum > 0.0f) em_num += static_cast<double> (proj / app_sum);

          if (pt < 0)
            {
              int const data_index = k < 36 ? k - 7 : k - 14;       // 0..57
              for (int ib = 0; ib < 3; ++ib)
                {
                  float p1 = 1.0e-30f;
                  float p0 = 1.0e-30f;
                  for (int i = 0; i < 8; ++i)
                    {
                      float v = app[static_cast<size_t> (graymap[i])];
                      if (la)
                        for (int jb = 0; jb < 3; ++jb)
                          if (jb != ib && ((i >> (2 - jb)) & 1))
                            v *= bit_odds[static_cast<size_t> (data_index)][static_cast<size_t> (jb)];
                      if ((i >> (2 - ib)) & 1) p1 += v;
                      else p0 += v;
                    }
                  raw[static_cast<size_t> (3 * data_index + ib)] = std::log (p1) - std::log (p0);
                }
            }

          if (k == 0) break;
          for (int f = 0; f < NF; ++f)
            for (int p = 0; p < NP; ++p)
              hmix[static_cast<size_t> (f)][static_cast<size_t> (p)] =
                  lkk[p] * beta[static_cast<size_t> (f)][static_cast<size_t> (p)];
          float sum = 0.0f;
          for (int f = 0; f < NF; ++f)
            {
              float const s0 = stay (f);
              std::array<float, NP> mixed {};
              for (int p = 0; p < NP; ++p)
                {
                  float v = s0 * hmix[static_cast<size_t> (f)][static_cast<size_t> (p)];
                  if (f > 0) v += eps * hmix[static_cast<size_t> (f - 1)][static_cast<size_t> (p)];
                  if (f < NF - 1) v += eps * hmix[static_cast<size_t> (f + 1)][static_cast<size_t> (p)];
                  mixed[static_cast<size_t> (p)] = v;
                }
              convolve (mixed.data (), f, false, beta[static_cast<size_t> (f)].data ());
              for (int p = 0; p < NP; ++p) sum += beta[static_cast<size_t> (f)][static_cast<size_t> (p)];
            }
          if (!(sum > 0.0f) || !std::isfinite (sum))
            {
              return 0;
            }
          float const inv = static_cast<float> (NF * NP) / sum;
          for (auto& row : beta)
            for (float& v : row) v *= inv;
        }

      if (round < em_rounds)
        {
          // Re-estimate amplitude and noise from the posteriors.
          float const amp_new = static_cast<float> (em_num / NN);
          amp2 = amp_new > 0.0f ? amp_new * amp_new : 0.0f;
          sigma2 = std::max (static_cast<float> ((total_sum - NN * static_cast<double> (amp2)) / (NN * 8.0)),
                             0.25f * sigma2);
        }
    }

  double sum2 = 0.0;
  for (float v : raw) sum2 += static_cast<double> (v) * v;
  float const rms = static_cast<float> (std::sqrt (sum2 / 174.0));
  if (!(rms > 0.0f) || !std::isfinite (rms))
    {
      return 0;
    }
  for (int i = 0; i < 174; ++i) llr[i] = scale * raw[static_cast<size_t> (i)] / rms;
  if (info)
    {
      info[0] = rms;
      info[1] = static_cast<float> (freq_mean);
      info[2] = amp2 / sigma2;
      info[3] = static_cast<float> (loglik);
    }
  return 1;
}

}

extern "C" int ftx_ft8_bitmetrics_trellis_c (Complex const* cs, float scale,
                                             float sigma_deg, float freq_walk,
                                             int em_rounds, float min_esn0,
                                             float* llr, float* info)
{
  return ft8_bitmetrics_trellis_impl (cs, scale, sigma_deg, freq_walk, em_rounds, min_esn0,
                                      nullptr, llr, info);
}

extern "C" int ftx_ft8_bitmetrics_trellis_prior_c (Complex const* cs, float scale,
                                                   float sigma_deg, float freq_walk,
                                                   int em_rounds, float min_esn0,
                                                   float const* la, float* llr, float* info)
{
  return ft8_bitmetrics_trellis_impl (cs, scale, sigma_deg, freq_walk, em_rounds, min_esn0,
                                      la, llr, info);
}

// Fading tracker for FT8: the phase trellis above with the amplitude as a third
// state, run at the best symbol timing.
//
// Two things break the constant-amplitude trellis on weak signals:
//
//  - Timing. The sync search is 5..15 ms off at the decoding threshold. With
//    h = 1 a delay turns tone t by 2*pi * 6.25 Hz * t * delay: at 10 ms tone 7
//    is 157 degrees away from tone 0, far more than the phase walk allows.
//    The timing kept is the one that explains the whole frame best, unknown
//    data symbols included.
//  - Fading. With a single amplitude the symbols lost in a fade count as much
//    as the others. Three levels weigh each symbol by the strength the signal
//    has there, and the phase moves faster at the bottom of a fade, as it does
//    on a Rayleigh channel.
//
// The likelihood of the frame also tells a right word from a wrong one, see
// ftx_ft8_fading_information_c.
namespace
{

constexpr int kFadeSymbols = 79;
constexpr int kFadePhases = 16;
constexpr int kFadeFreqs = 8;             // the innermost index of every loop: two SSE registers
constexpr float kFadeDfHz = 0.20f;
constexpr float kFadeFreqWalk = 0.015f;   // to either neighbouring frequency, per symbol
constexpr int kFadeTurn = kFadePhases / 2;   // farthest phase step in one symbol

static_assert (kFadeFreqs == 8, "the sums below go eight by eight");

using FadeSpectra = std::array<Complex, kFadeSymbols * 8>;

// Phase step from one symbol to the next, for each residual frequency.
struct FadeKernel
{
  int reach {};
  std::array<std::array<float, kFadeFreqs>, 2 * kFadeTurn + 1> weight {};   // [step + reach]
};

template<int Levels>
struct FadeModel
{
  std::array<float, Levels> gain {};                        // amplitude over the RMS amplitude
  std::array<float, Levels> start {};                       // probability of each level
  std::array<std::array<float, Levels>, Levels> step {};    // [from][to], per symbol
  std::array<FadeKernel, Levels> walk {};                   // of the phase, leaving a level
};

template<int Levels>
FadeModel<Levels> make_fade_model (std::array<float, Levels> const& gain,
                                   std::array<float, Levels> const& start,
                                   std::array<std::array<float, Levels>, Levels> const& step,
                                   std::array<float, Levels> const& sigma_deg)
{
  FadeModel<Levels> model;
  model.gain = gain;
  model.start = start;
  model.step = step;
  float const bins_per_hz = 0.16f * kFadePhases;
  for (size_t a = 0; a < Levels; ++a)
    {
      FadeKernel& k = model.walk[a];
      float const sigma = sigma_deg[a] * kFadePhases / 360.0f;
      float const unit = 1.0f / (sigma * 1.41421356f);
      k.reach = std::min (kFadeTurn, static_cast<int> (std::ceil (2.5f * sigma + 0.5f * kFadeFreqs * kFadeDfHz * bins_per_hz)));
      for (size_t f = 0; f < kFadeFreqs; ++f)
        {
          // Mass of N(advance, sigma^2) in each phase bin.
          float const advance = (static_cast<float> (f) - 0.5f * (kFadeFreqs - 1)) * kFadeDfHz * bins_per_hz;
          float sum = 0.0f;
          for (int j = 0; j <= 2 * k.reach; ++j)
            {
              float const x = (static_cast<float> (j - k.reach) - advance) * unit;
              float const w = std::erf (x + 0.5f * unit) - std::erf (x - 0.5f * unit);
              k.weight[static_cast<size_t> (j)][f] = w;
              sum += w;
            }
          for (auto& weight : k.weight) weight[f] /= sum;
        }
    }
  return model;
}

// One amplitude is enough to choose the timing.
FadeModel<1> const& ft8_steady_model ()
{
  static FadeModel<1> const model = make_fade_model<1> ({1.0f}, {1.0f}, {{{1.0f}}}, {20.0f});
  return model;
}

FadeModel<3> const& ft8_fading_model ()
{
  static FadeModel<3> const model = make_fade_model<3> (
      {0.40f, 0.85f, 1.40f}, {0.26f, 0.44f, 0.30f},
      {{{0.82f, 0.18f, 0.0f}, {0.106f, 0.772f, 0.122f}, {0.0f, 0.18f, 0.82f}}},
      {45.0f, 25.0f, 15.0f});
  return model;
}

int ft8_pilot_tone (int symbol)
{
  static int const icos7[7] = {3, 1, 4, 0, 6, 5, 2};
  if (symbol < 7) return icos7[symbol];
  if (symbol >= 36 && symbol < 43) return icos7[symbol - 36];
  return symbol >= 72 ? icos7[symbol - 72] : -1;
}

struct FadePower
{
  std::array<float, 8> noise {};   // of each tone
  float mean_noise {};
  float signal {};                 // mean over the frame
  bool valid {};
};

// From the 21 pilots. The noise is measured tone by tone, because a neighbour in
// frequency raises a few of them only, and pulled towards the mean of all.
FadePower ft8_fade_power (FadeSpectra const& cs)
{
  constexpr double kMeanWeight = 20.0;     // against 18 readings of each tone
  FadePower result;
  std::array<double, 8> off_tone {};
  double on_tone = 0.0;
  for (int k = 0; k < kFadeSymbols; ++k)
    {
      int const pilot = ft8_pilot_tone (k);
      if (pilot < 0) continue;
      for (int t = 0; t < 8; ++t)
        (t == pilot ? on_tone : off_tone[static_cast<size_t> (t)]) += std::norm (cs[static_cast<size_t> (k * 8 + t)]);
    }
  double noise = 0.0;
  for (double v : off_tone) noise += v / 147.0;
  // Each tone is a pilot three times, but tone 7 never is.
  for (size_t t = 0; t < 8; ++t)
    result.noise[t] = static_cast<float> ((kMeanWeight * noise + off_tone[t]) / (kMeanWeight + (t == 7 ? 21.0 : 18.0)));
  result.mean_noise = static_cast<float> (noise);
  result.signal = static_cast<float> (on_tone / 21.0 - noise);
  result.valid = noise > 0.0 && std::isfinite (noise) && std::isfinite (on_tone);
  return result;
}

// Added in pairs, which does not wait for one addition after the other.
inline float sum_of_8 (float const* v)
{
  return ((v[0] + v[4]) + (v[1] + v[5])) + ((v[2] + v[6]) + (v[3] + v[7]));
}

inline float inner_product_of_8 (float const* a, float const* b)
{
  std::array<float, 8> product;
  for (size_t i = 0; i < 8; ++i) product[i] = a[i] * b[i];
  return sum_of_8 (product.data ());
}

// Forward-backward over amplitude level x residual frequency x phase.
// Returns the log-likelihood of the frame against noise alone, or -infinity
// when it cannot be computed.
// la: decoder feedback, as in the trellis above. tones: all 79 tones when the
// frame is known. raw: [174] LLR, or nullptr when only the likelihood is wanted.
template<int Levels>
double ft8_fade_trellis (FadeModel<Levels> const& model, FadeSpectra const& cs, FadePower const& power,
                         float const* la, int const* tones, float* raw)
{
  constexpr int NN = kFadeSymbols;
  constexpr int NP = kFadePhases;
  constexpr int NF = kFadeFreqs;
  constexpr int kLevelStates = NF * NP;
  constexpr int kStates = Levels * kLevelStates;
  constexpr double kFailed = -std::numeric_limits<double>::infinity ();
  static int const graymap[8] = {0, 1, 3, 2, 5, 6, 4, 7};
  struct Circle { std::array<float, NP> c {}, s {}; };
  static Circle const circle = [] {
    Circle v;
    for (size_t p = 0; p < NP; ++p)
      {
        double const angle = 6.283185307179586 * static_cast<double> (p) / NP;
        v.c[p] = static_cast<float> (std::cos (angle));
        v.s[p] = static_cast<float> (std::sin (angle));
      }
    return v;
  } ();

  DECODIUM_THREAD_OBJECT (std::vector<float>, tone_store, {});
  DECODIUM_THREAD_OBJECT (std::vector<float>, symbol_store, {});
  DECODIUM_THREAD_OBJECT (std::vector<float>, alpha_store, {});
  tone_store.resize (static_cast<size_t> (NN) * Levels * 8 * NP);
  symbol_store.resize (static_cast<size_t> (NN) * Levels * NP);
  alpha_store.resize (static_cast<size_t> (NN) * kStates);
  float* const tone_like = tone_store.data ();       // [symbol][level][phase][tone]
  float* const symbol_like = symbol_store.data ();   // [symbol][level][phase]
  float* const alpha = alpha_store.data ();          // [symbol][level][phase][frequency]
  auto const data_symbol = [] (int k) { return k < 36 ? k - 7 : k - 14; };

  std::array<std::array<float, 8>, 58> tone_prior {};
  std::array<std::array<float, 3>, 58> bit_odds {};
  if (la)
    for (size_t d = 0; d < 58; ++d)
      {
        for (size_t ib = 0; ib < 3; ++ib)
          bit_odds[d][ib] = decodium::ftx_expf (std::max (-20.0f, std::min (la[3 * d + ib], 20.0f)));
        float sum = 0.0f;
        for (int i = 0; i < 8; ++i)
          {
            float v = 1.0f;
            for (int ib = 0; ib < 3; ++ib)
              if ((i >> (2 - ib)) & 1) v *= bit_odds[d][static_cast<size_t> (ib)];
            tone_prior[d][static_cast<size_t> (graymap[i])] = v;
            sum += v;
          }
        for (float& v : tone_prior[d]) v /= sum;
      }

  std::array<float, Levels> amplitude {};
  for (size_t a = 0; a < Levels; ++a) amplitude[a] = std::sqrt (power.signal) * model.gain[a];
  // A bin louder than the signal can be holds somebody else.
  float const strongest = *std::max_element (amplitude.begin (), amplitude.end ());
  std::array<float, 8> limit {};
  for (size_t t = 0; t < 8; ++t) limit[t] = strongest + 2.0f * std::sqrt (power.noise[t]);

  // None is above 1.
  auto const exponential = [] (float x) { return decodium::ftx_expf_in_range (x < -80.0f ? -80.0f : x); };
  double loglik = 0.0;
  for (int k = 0; k < NN; ++k)
    {
      int const pilot = ft8_pilot_tone (k);
      int const known = pilot >= 0 ? pilot : tones ? tones[k] : -1;
      int const first = known >= 0 ? known : 0;
      int const last = known >= 0 ? known : 7;
      std::array<Complex, 8> bins {};
      float top = -std::numeric_limits<float>::infinity ();
      for (int t = first; t <= last; ++t)
        {
          size_t const tone = static_cast<size_t> (t);
          Complex z = cs[static_cast<size_t> (k * 8 + t)];
          float level = std::sqrt (std::norm (z));
          if (level > limit[tone])
            {
              z *= limit[tone] / level;
              level = limit[tone];
            }
          bins[tone] = z;
          for (float amp : amplitude) top = std::max (top, amp * (2.0f * level - amp) / power.noise[tone]);
        }
      loglik += top;
      for (int a = 0; a < Levels; ++a)
        {
          float const amp = amplitude[static_cast<size_t> (a)];
          std::array<float, 8> re {}, im {}, base {}, prior {};
          for (int t = first; t <= last; ++t)
            {
              size_t const tone = static_cast<size_t> (t);
              float const slope = 2.0f * amp / power.noise[tone];
              re[tone] = slope * bins[tone].real ();
              im[tone] = slope * bins[tone].imag ();
              base[tone] = amp * amp / power.noise[tone] + top;
              prior[tone] = known >= 0 ? 1.0f : la ? tone_prior[static_cast<size_t> (data_symbol (k))][tone] : 0.125f;
            }
          float* const sum = symbol_like + static_cast<size_t> (k * Levels + a) * NP;
          if (known >= 0)
            {
              size_t const t = static_cast<size_t> (known);
              for (size_t p = 0; p < NP; ++p)
                sum[p] = 1.0e-30f + exponential (re[t] * circle.c[p] + im[t] * circle.s[p] - base[t]);
              continue;
            }
          std::array<float, NP * 8> power_of_e;
          for (size_t p = 0; p < NP; ++p)
            for (size_t t = 0; t < 8; ++t)
              power_of_e[p * 8 + t] = re[t] * circle.c[p] + im[t] * circle.s[p] - base[t];
          float* const out = tone_like + static_cast<size_t> (k * Levels + a) * NP * 8;
          for (size_t i = 0; i < NP * 8; ++i) out[i] = exponential (power_of_e[i]);
          for (size_t p = 0; p < NP; ++p) sum[p] = 1.0e-30f + inner_product_of_8 (prior.data (), out + p * 8);
        }
    }

  // in, out: [phase][frequency]. side: +1 forward, -1 backward.
  auto const turn = [] (float const* in, FadeKernel const& kernel, int side, float* out) {
    std::array<float, 3 * kLevelStates> ring;
    for (int i = 0; i < 3; ++i) std::copy_n (in, kLevelStates, ring.begin () + i * kLevelStates);
    float const* const here = ring.data () + kLevelStates;
    std::array<float, NF> const* const weight = kernel.weight.data () + kernel.reach;
    std::array<float, NF> const stay = weight[0];
    for (int p = 0; p < NP; ++p)
      for (int f = 0; f < NF; ++f) out[p * NF + f] = stay[static_cast<size_t> (f)] * here[p * NF + f];
    for (int j = 1; j <= kernel.reach; ++j)
      {
        std::array<float, NF> const up = weight[j];
        std::array<float, NF> const down = weight[-j];
        float const* const before = here - side * j * NF;
        float const* const after = here + side * j * NF;
        for (int p = 0; p < NP; ++p)
          for (int f = 0; f < NF; ++f)
            out[p * NF + f] += up[static_cast<size_t> (f)] * before[p * NF + f] + down[static_cast<size_t> (f)] * after[p * NF + f];
      }
  };
  // Symmetric, so it serves both passes.
  auto const drift = [] (float const* in, float* out) {
    for (int i = 1; i + 1 < kLevelStates; ++i)
      out[i] = (1.0f - 2.0f * kFadeFreqWalk) * in[i] + kFadeFreqWalk * (in[i - 1] + in[i + 1]);
    // The first and the last frequency have one neighbour only.
    for (int i = 0; i < kLevelStates; i += NF)
      {
        out[i] = (1.0f - kFadeFreqWalk) * in[i] + kFadeFreqWalk * in[i + 1];
        out[i + NF - 1] = (1.0f - kFadeFreqWalk) * in[i + NF - 1] + kFadeFreqWalk * in[i + NF - 2];
      }
  };
  auto const weigh = [] (float const* in, float const* like, float* out) {
    for (int p = 0; p < NP; ++p)
      for (int f = 0; f < NF; ++f) out[p * NF + f] = in[p * NF + f] * like[p];
  };
  auto const total = [] (float const* in) {
    std::array<float, NF> sum {};
    for (int i = 0; i < kStates; i += NF)
      for (int f = 0; f < NF; ++f) sum[static_cast<size_t> (f)] += in[i + f];
    return sum_of_8 (sum.data ());
  };

  std::array<float, kStates> work;
  std::array<float, kStates> mixed;
  for (int a = 0; a < Levels; ++a)
    std::fill_n (alpha + a * kLevelStates, kLevelStates, model.start[static_cast<size_t> (a)] / kLevelStates);
  for (int k = 0; k + 1 < NN; ++k)
    {
      float const* const now = alpha + static_cast<size_t> (k) * kStates;
      float* const next = alpha + static_cast<size_t> (k + 1) * kStates;
      float const* const like = symbol_like + static_cast<size_t> (k) * Levels * NP;
      mixed.fill (0.0f);
      for (int a = 0; a < Levels; ++a)
        {
          std::array<float, kLevelStates> moved;
          weigh (now + a * kLevelStates, like + a * NP, work.data ());
          turn (work.data (), model.walk[static_cast<size_t> (a)], 1, moved.data ());
          for (int b = 0; b < Levels; ++b)
            {
              float const w = model.step[static_cast<size_t> (a)][static_cast<size_t> (b)];
              if (!(w > 0.0f)) continue;
              float* const to = mixed.data () + b * kLevelStates;
              for (int i = 0; i < kLevelStates; ++i) to[i] += w * moved[static_cast<size_t> (i)];
            }
        }
      for (int b = 0; b < Levels; ++b) drift (mixed.data () + b * kLevelStates, next + b * kLevelStates);
      float const sum = total (next);
      if (!(sum > 0.0f) || !std::isfinite (sum)) return kFailed;
      float const inv = 1.0f / sum;
      for (int i = 0; i < kStates; ++i) next[i] *= inv;
      loglik += std::log (sum);
    }

  std::array<float, kStates> beta;
  beta.fill (1.0f);
  for (int k = NN - 1; k >= 0; --k)
    {
      float const* const now = alpha + static_cast<size_t> (k) * kStates;
      float const* const like = symbol_like + static_cast<size_t> (k) * Levels * NP;
      for (int a = 0; a < Levels; ++a) weigh (beta.data () + a * kLevelStates, like + a * NP, work.data () + a * kLevelStates);
      if (k == NN - 1)
        {
          for (int i = 0; i < kStates; ++i) mixed[static_cast<size_t> (i)] = now[i] * work[static_cast<size_t> (i)];
          float const sum = total (mixed.data ());
          if (!(sum > 0.0f) || !std::isfinite (sum)) return kFailed;
          loglik += std::log (sum);
          if (!raw) return loglik;
        }
      if (ft8_pilot_tone (k) < 0)
        {
          std::array<float, 8> app {};
          for (int a = 0; a < Levels; ++a)
            for (int p = 0; p < NP; ++p)
              {
                int const at = (a * NP + p) * NF;
                float const phase = inner_product_of_8 (now + at, beta.data () + at);
                float const* const likes = tone_like + (static_cast<size_t> (k * Levels + a) * NP + static_cast<size_t> (p)) * 8;
                for (size_t t = 0; t < 8; ++t) app[t] += phase * likes[t];
              }
          size_t const d = static_cast<size_t> (data_symbol (k));
          for (int ib = 0; ib < 3; ++ib)
            {
              float one = 1.0e-30f;
              float zero = 1.0e-30f;
              for (int i = 0; i < 8; ++i)
                {
                  float v = app[static_cast<size_t> (graymap[i])];
                  if (la)
                    for (int jb = 0; jb < 3; ++jb)
                      if (jb != ib && ((i >> (2 - jb)) & 1)) v *= bit_odds[d][static_cast<size_t> (jb)];
                  ((i >> (2 - ib)) & 1 ? one : zero) += v;
                }
              raw[3 * d + static_cast<size_t> (ib)] = std::log (one) - std::log (zero);
            }
        }
      if (k == 0) break;
      for (int a = 0; a < Levels; ++a) drift (work.data () + a * kLevelStates, mixed.data () + a * kLevelStates);
      for (int a = 0; a < Levels; ++a)
        {
          std::array<float, kLevelStates> ahead {};
          for (int b = 0; b < Levels; ++b)
            {
              float const w = model.step[static_cast<size_t> (a)][static_cast<size_t> (b)];
              if (!(w > 0.0f)) continue;
              float const* const from = mixed.data () + b * kLevelStates;
              for (int i = 0; i < kLevelStates; ++i) ahead[static_cast<size_t> (i)] += w * from[i];
            }
          turn (ahead.data (), model.walk[static_cast<size_t> (a)], -1, beta.data () + a * kLevelStates);
        }
      float const sum = total (beta.data ());
      if (!(sum > 0.0f) || !std::isfinite (sum)) return kFailed;
      float const inv = static_cast<float> (kStates) / sum;
      for (float& v : beta) v *= inv;
    }
  return loglik;
}

// Es/N0 kept where tracking makes sense, as in the trellis above.
bool ft8_fade_power_ready (FadePower& power)
{
  if (!power.valid) return false;
  power.signal = std::max (0.25f * power.mean_noise, std::min (power.signal, 40.0f * power.mean_noise));
  return true;
}

}

// Symbol spectra at the timing, near ibest, that explains the frame best.
// cs: [79][8]. info: [0] Es/N0, [1] timing correction (ms).
// Returns 0 when the pilots show less than min_esn0 (most candidates are noise).
extern "C" int ftx_ft8_fading_align_c (Complex const* cd0, int np2, int ibest, float min_esn0,
                                       Complex* cs, float* info)
{
  constexpr int kReach = 3;                  // samples of the 200 Hz baseband, 5 ms each
  constexpr float kStepMs = 5.0f;
  std::array<FadeSpectra, 2 * kReach + 1> tried {};
  std::array<double, 2 * kReach + 1> score {};
  score.fill (-std::numeric_limits<double>::infinity ());
  FadePower power;
  auto const measure = [&] (int shift) {
    size_t const slot = static_cast<size_t> (shift + kReach);
    FadeSpectra& here = tried[slot];
    for (int k = 0; k < kFadeSymbols; ++k)
      {
        std::array<Complex, 32> samples {};
        int const at = ibest + shift + 32 * k;
        if (at >= 0 && at + 31 < np2) std::copy_n (cd0 + at, 32, samples.begin ());
        std::array<Complex, 8> bins {};
        std::array<float, 8> unused {};
        fft_symbol_8tones_ft8 (samples.data (), bins, unused);
        for (int t = 0; t < 8; ++t) here[static_cast<size_t> (8 * k + t)] = bins[static_cast<size_t> (t)] / 1.0e3f;
      }
    if (shift == 0)
      {
        power = ft8_fade_power (here);
        if (!power.valid || power.signal < min_esn0 * power.mean_noise || !ft8_fade_power_ready (power)) return;
      }
    // The search errors spread about 10 ms.
    score[slot] = ft8_fade_trellis (ft8_steady_model (), here, power, nullptr, nullptr, nullptr) - 0.125 * shift * shift;
  };

  std::fill_n (info, 2, 0.0f);
  measure (0);
  if (!std::isfinite (score[kReach])) return 0;
  measure (-1);
  measure (1);
  // The score has one peak: go on only while it rises.
  int const way = score[kReach + 1] >= score[kReach - 1] ? 1 : -1;
  for (int i = 1; i < kReach && score[static_cast<size_t> (kReach + way * i)] > score[static_cast<size_t> (kReach + way * (i - 1))]; ++i)
    measure (way * (i + 1));
  size_t const best = static_cast<size_t> (std::max_element (score.begin (), score.end ()) - score.begin ());
  float fraction = 0.0f;
  if (best > 0 && best < 2 * kReach && std::isfinite (score[best - 1]) && std::isfinite (score[best + 1]))
    {
      double const bend = score[best - 1] - 2.0 * score[best] + score[best + 1];
      if (bend < -1.0e-6)
        fraction = static_cast<float> (std::max (-0.5, std::min (0.5 * (score[best - 1] - score[best + 1]) / bend, 0.5)));
    }
  // The rest of the delay is below one sample: only the turn of each tone.
  std::array<Complex, 8> turn {};
  for (size_t t = 0; t < 8; ++t)
    turn[t] = std::polar (1.0f, 6.2831853f * 6.25e-3f * kStepMs * fraction * static_cast<float> (t));
  for (size_t i = 0; i < tried[best].size (); ++i) cs[i] = tried[best][i] * turn[i % 8];
  info[0] = power.signal / power.mean_noise;
  info[1] = kStepMs * (static_cast<float> (best) - kReach + fraction);
  return 1;
}

// Bit metrics on the spectra from ftx_ft8_fading_align_c; la, llr and scale as
// for the trellis above. info (optional): [0] RMS of the unnormalised LLRs,
// [1] mean information per bit, 0..1, [2] log-likelihood of the frame.
extern "C" int ftx_ft8_fading_metrics_c (Complex const* cs, float scale, float const* la,
                                         float* llr, float* info)
{
  std::fill_n (llr, 174, 0.0f);
  FadeSpectra spectra;
  std::copy_n (cs, spectra.size (), spectra.begin ());
  FadePower power = ft8_fade_power (spectra);
  std::array<float, 174> raw {};
  if (!ft8_fade_power_ready (power)) return 0;
  double const loglik = ft8_fade_trellis (ft8_fading_model (), spectra, power, la, nullptr, raw.data ());
  if (!std::isfinite (loglik)) return 0;
  double sum = 0.0;
  double bits = 0.0;
  for (float v : raw)
    {
      sum += static_cast<double> (v) * v;
      double const wrong = 1.0 / (1.0 + std::exp (std::min (30.0, std::fabs (static_cast<double> (v)))));
      bits += 1.0 + wrong * std::log2 (wrong) + (1.0 - wrong) * std::log2 (1.0 - wrong);
    }
  float const rms = static_cast<float> (std::sqrt (sum / 174.0));
  if (!(rms > 0.0f) || !std::isfinite (rms)) return 0;
  for (size_t i = 0; i < raw.size (); ++i) llr[i] = scale * raw[i] / rms;
  if (info)
    {
      info[0] = rms;
      info[1] = static_cast<float> (bits / 174.0);
      info[2] = static_cast<float> (loglik);
    }
  return 1;
}

// How much better (nats) this codeword explains the frame than unknown data
// symbols do; `unknown` is info[2] of ftx_ft8_fading_metrics_c without feedback.
// One of the 2^77 messages must earn 53.4 nats before it is likelier than all
// the others together: right words do, words that only happen to satisfy the
// CRC stay well below.
extern "C" float ftx_ft8_fading_information_c (Complex const* cs, signed char const* codeword, float unknown)
{
  static int const graymap[8] = {0, 1, 3, 2, 5, 6, 4, 7};
  std::array<int, kFadeSymbols> tones {};
  for (int k = 0; k < kFadeSymbols; ++k)
    {
      int const pilot = ft8_pilot_tone (k);
      signed char const* const bits = codeword + 3 * std::max (0, k < 36 ? k - 7 : std::min (k - 14, 57));
      tones[static_cast<size_t> (k)] = pilot >= 0 ? pilot
          : graymap[4 * (bits[0] != 0) + 2 * (bits[1] != 0) + (bits[2] != 0)];
    }
  FadeSpectra spectra;
  std::copy_n (cs, spectra.size (), spectra.begin ());
  FadePower power = ft8_fade_power (spectra);
  if (!ft8_fade_power_ready (power)) return 0.0f;
  double const known = ft8_fade_trellis (ft8_fading_model (), spectra, power, nullptr, tones.data (), nullptr);
  return std::isfinite (known) ? static_cast<float> (known) - unknown : 0.0f;
}

extern "C" void ftx_ft8_bitmetrics_c (Complex const* cd0, int np2, int ibest, int imetric,
                                      float* s8_out, int* nsync_out,
                                      float* llra, float* llrb, float* llrc,
                                      float* llrd, float* llre)
{
  run_ft8_bitmetrics (cd0, np2, ibest, imetric, 3.2f, false, false,
                      nullptr, nullptr,
                      s8_out, nsync_out, llra, llrb, llrc, llrd, llre);
}

extern "C" void ftx_ft8_bitmetrics_scaled_c (Complex const* cd0, int np2, int ibest, int imetric,
                                             float scale,
                                             float* s8_out, int* nsync_out,
                                             float* llra, float* llrb, float* llrc,
                                             float* llrd, float* llre)
{
  run_ft8_bitmetrics (cd0, np2, ibest, imetric, scale, false, false,
                      nullptr, nullptr,
                      s8_out, nsync_out, llra, llrb, llrc, llrd, llre);
}

extern "C" void ftx_ft8_bitmetrics_deep_c (Complex const* cd0, int np2, int ibest, int imetric,
                                            float scale,
                                            float* s8_out, int* nsync_out,
                                            float* llra, float* llrb, float* llrc,
                                            float* llrd, float* llre)
{
  run_ft8_bitmetrics (cd0, np2, ibest, imetric, scale, true, false,
                      nullptr, nullptr,
                      s8_out, nsync_out, llra, llrb, llrc, llrd, llre);
}

extern "C" void ftx_ft8_bitmetrics_equalized_c (Complex const* cd0, int np2, int ibest, int imetric,
                                                float scale,
                                                float* s8_out, int* nsync_out,
                                                float* llra, float* llrb, float* llrc,
                                                float* llrd, float* llre)
{
  run_ft8_bitmetrics (cd0, np2, ibest, imetric, scale, false, true,
                      nullptr, nullptr,
                      s8_out, nsync_out, llra, llrb, llrc, llrd, llre);
}

extern "C" void ftx_ft8_bitmetrics_deep_equalized_c (Complex const* cd0, int np2, int ibest,
                                                     int imetric, float scale,
                                                     float* s8_out, int* nsync_out,
                                                     float* llra, float* llrb,
                                                     float* llrc, float* llrd,
                                                     float* llre)
{
  run_ft8_bitmetrics (cd0, np2, ibest, imetric, scale, true, true,
                      nullptr, nullptr,
                      s8_out, nsync_out, llra, llrb, llrc, llrd, llre);
}

extern "C" void ftx_ft8_bitmetrics_capture_c (Complex const* cd0, int np2, int ibest,
                                               int imetric, float scale,
                                               int weak_deep, int equalize_tone_power,
                                               Complex const* history_cs,
                                               Complex* current_cs_out,
                                               float* s8_out, int* nsync_out,
                                               float* llra, float* llrb,
                                               float* llrc, float* llrd,
                                               float* llre)
{
  run_ft8_bitmetrics (cd0, np2, ibest, imetric, scale,
                      weak_deep != 0, equalize_tone_power != 0,
                      history_cs, current_cs_out,
                      s8_out, nsync_out, llra, llrb, llrc, llrd, llre);
}

extern "C" void ftx_ft8_a8_score_c (Complex const* cd, int nzz, float tbest, int const* itone_best,
                                    float* plog, int* nhard, float* sigobig)
{
  if (!cd || !itone_best || !plog || !nhard || !sigobig)
    {
      return;
    }

  constexpr int NN = 79;
  constexpr int NSS = 32;

  float plog_value = 0.0f;
  int nhard_value = 0;
  int nsum = 0;
  float sum_sync = 0.0f;
  float sum_sig = 0.0f;
  float sum_big = 0.0f;
  int const offset = static_cast<int> (std::lround ((tbest + 0.5f) / 0.005f));

  for (int k = 0; k < NN; ++k)
    {
      int const i0 = NSS * k + offset;
      std::array<Complex, NSS> csymb {};
      for (int i = 0; i < NSS; ++i)
        {
          int const index = i0 + i;
          if (index >= 0 && index < nzz)
            {
              csymb[static_cast<size_t> (i)] = cd[index];
            }
        }

      std::array<Complex, 8> tones {};
      std::array<float, 8> mags {};
      fft_symbol_8tones_ft8 (csymb.data (), tones, mags);

      std::array<float, 8> power {};
      float sum = 0.0f;
      for (int tone = 0; tone < 8; ++tone)
        {
          power[static_cast<size_t> (tone)] = mags[static_cast<size_t> (tone)] * mags[static_cast<size_t> (tone)];
          sum += power[static_cast<size_t> (tone)];
        }

      int const target_tone = std::max (0, std::min (itone_best[k], 7));
      if (sum > 0.0f)
        {
          float const p = power[static_cast<size_t> (target_tone)] / sum;
          plog_value += std::log (std::max (p, kTiny));
          ++nsum;
        }

      int const ipk = static_cast<int> (std::max_element (power.begin (), power.end ()) - power.begin ());
      if (ipk != target_tone)
        {
          ++nhard_value;
        }

      if (k <= 6 || (k >= 36 && k <= 42) || k >= 72)
        {
          sum_sync += power[static_cast<size_t> (target_tone)];
        }
      else
        {
          sum_sig += power[static_cast<size_t> (target_tone)];
        }
      sum_big += power[static_cast<size_t> (ipk)];
    }

  if (nsum < NN)
    {
      plog_value += static_cast<float> (NN - nsum) * std::log (0.125f);
    }

  *plog = plog_value;
  *nhard = nhard_value;
  *sigobig = sum_big > 0.0f ? (sum_sync + sum_sig) / sum_big : 0.0f;
}
