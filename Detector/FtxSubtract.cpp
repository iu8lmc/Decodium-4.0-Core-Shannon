#include "ThreadObject.hpp"
#include "PrimeProfile.hpp"
#include "PrimeSic.hpp"
#include <cstdio>
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdlib>
#include <vector>

#include <fftw3.h>

#include "Detector/FftCompat.hpp"

namespace
{

using Complex = std::complex<float>;

constexpr int kFt8NMax = 15 * 12000;
constexpr int kFt8NFrame = 1920 * 79;
constexpr int kFt8NFilt = 6000;
constexpr float kFt8SampleRate = 12000.0f;
constexpr int kFt2NMax = 45000;
constexpr int kFt2Ntone = 103;
constexpr int kFt2Nsps = 288;
constexpr int kFt2NFrame = (kFt2Ntone + 2) * kFt2Nsps;
constexpr int kFt2NFilt = 700;
constexpr float kFt2SampleRate = 12000.0f;
constexpr int kFt4NMax = 21 * 3456;
constexpr int kFt4Ntone = 103;
constexpr int kFt4Nsps = 576;
constexpr int kFt4NFrame = (kFt4Ntone + 2) * kFt4Nsps;
constexpr int kFt4NFilt = 1400;
constexpr float kFt4SampleRate = 12000.0f;
constexpr float kBt = 2.0f;
constexpr int kNtone = 79;
constexpr int kNsps = 1920;
constexpr int kNTab = 65536;
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

float gfsk_pulse (float bt, float t)
{
  float const c = 0.5f * kTwoPi * std::sqrt (2.0f / std::log (2.0f));
  return 0.5f * (std::erff (c * bt * (t + 0.5f)) - std::erff (c * bt * (t - 0.5f)));
}

float wrap_phase (float phase)
{
  // Caso di gran lunga piu' frequente: la fase e' avanzata di meno di un giro.
  // In [2pi, 4pi) la sottrazione e' esatta e coincide con fmod, che qui costava
  // una chiamata di libreria per ogni campione della forma d'onda di riferimento.
  if (phase >= 0.0f && phase < kTwoPi)
    {
      return phase;
    }
  if (phase >= kTwoPi && phase < 2.0f * kTwoPi)
    {
      return phase - kTwoPi;
    }
  phase = std::fmod (phase, kTwoPi);
  if (phase < 0.0f)
    {
      phase += kTwoPi;
    }
  return phase;
}

struct Ft8ComplexFft
{
  Ft8ComplexFft ()
    : data (reinterpret_cast<fftwf_complex*> (fftwf_malloc (sizeof (fftwf_complex) * kFt8NMax))),
      forward (nullptr),
      inverse (nullptr)
  {
    if (data)
      {
        forward = decodium::fft_compat::plan_dft_1d (kFt8NMax, data, data, FFTW_FORWARD, FFTW_ESTIMATE);
        inverse = decodium::fft_compat::plan_dft_1d (kFt8NMax, data, data, FFTW_BACKWARD, FFTW_ESTIMATE);
      }
  }

  ~Ft8ComplexFft ()
  {
    if (forward)
      {
        decodium::fft_compat::destroy_plan (forward);
      }
    if (inverse)
      {
        decodium::fft_compat::destroy_plan (inverse);
      }
    if (data)
      {
        fftwf_free (data);
      }
  }

  bool valid () const
  {
    return data && forward && inverse;
  }

  Complex* values ()
  {
    return reinterpret_cast<Complex*> (data);
  }

  fftwf_complex* data;
  fftwf_plan forward;
  fftwf_plan inverse;
};

struct Ft8RealFft
{
  Ft8RealFft ()
    : in (static_cast<float*> (fftwf_malloc (sizeof (float) * kFt8NMax))),
      out (reinterpret_cast<fftwf_complex*> (fftwf_malloc (sizeof (fftwf_complex) * (kFt8NMax / 2 + 1)))),
      plan (nullptr)
  {
    if (in && out)
      {
        plan = decodium::fft_compat::plan_dft_r2c_1d (kFt8NMax, in, out, FFTW_ESTIMATE);
      }
  }

  ~Ft8RealFft ()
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

  float* in;
  fftwf_complex* out;
  fftwf_plan plan;
};

struct Ft2ComplexFft
{
  Ft2ComplexFft ()
    : data (reinterpret_cast<fftwf_complex*> (fftwf_malloc (sizeof (fftwf_complex) * kFt2NMax))),
      forward (nullptr),
      inverse (nullptr)
  {
    if (data)
      {
        forward = decodium::fft_compat::plan_dft_1d (kFt2NMax, data, data, FFTW_FORWARD, FFTW_ESTIMATE);
        inverse = decodium::fft_compat::plan_dft_1d (kFt2NMax, data, data, FFTW_BACKWARD, FFTW_ESTIMATE);
      }
  }

  ~Ft2ComplexFft ()
  {
    if (forward)
      {
        decodium::fft_compat::destroy_plan (forward);
      }
    if (inverse)
      {
        decodium::fft_compat::destroy_plan (inverse);
      }
    if (data)
      {
        fftwf_free (data);
      }
  }

  bool valid () const
  {
    return data && forward && inverse;
  }

  Complex* values ()
  {
    return reinterpret_cast<Complex*> (data);
  }

  fftwf_complex* data;
  fftwf_plan forward;
  fftwf_plan inverse;
};

struct Ft4ComplexFft
{
  Ft4ComplexFft ()
    : data (reinterpret_cast<fftwf_complex*> (fftwf_malloc (sizeof (fftwf_complex) * kFt4NMax))),
      forward (nullptr),
      inverse (nullptr)
  {
    if (data)
      {
        forward = decodium::fft_compat::plan_dft_1d (kFt4NMax, data, data, FFTW_FORWARD, FFTW_ESTIMATE);
        inverse = decodium::fft_compat::plan_dft_1d (kFt4NMax, data, data, FFTW_BACKWARD, FFTW_ESTIMATE);
      }
  }

  ~Ft4ComplexFft ()
  {
    if (forward)
      {
        decodium::fft_compat::destroy_plan (forward);
      }
    if (inverse)
      {
        decodium::fft_compat::destroy_plan (inverse);
      }
    if (data)
      {
        fftwf_free (data);
      }
  }

  bool valid () const
  {
    return data && forward && inverse;
  }

  Complex* values ()
  {
    return reinterpret_cast<Complex*> (data);
  }

  fftwf_complex* data;
  fftwf_plan forward;
  fftwf_plan inverse;
};

Ft8ComplexFft& complex_fft ()
{
  DECODIUM_THREAD_OBJECT (Ft8ComplexFft, fft, {});
  return fft;
}

Ft8RealFft& real_fft ()
{
  DECODIUM_THREAD_OBJECT (Ft8RealFft, fft, {});
  return fft;
}

Ft2ComplexFft& ft2_complex_fft ()
{
  DECODIUM_THREAD_OBJECT (Ft2ComplexFft, fft, {});
  return fft;
}

Ft4ComplexFft& ft4_complex_fft ()
{
  DECODIUM_THREAD_OBJECT (Ft4ComplexFft, fft, {});
  return fft;
}

struct Ft8SubtractWorkspace
{
  std::vector<Complex> cref = std::vector<Complex> (static_cast<size_t> (kFt8NFrame));
  std::vector<float> dd = std::vector<float> (static_cast<size_t> (kFt8NMax));
};

// Su Linux lo spazio viene rilasciato con il thread; sulle altre piattaforme
// resta la durata precedente per i problemi di teardown descritti in
// FtxDownsample.cpp.
Ft8SubtractWorkspace& workspace ()
{
#if defined(__linux__)
  thread_local Ft8SubtractWorkspace state;
  return state;
#else
  thread_local Ft8SubtractWorkspace* state = new Ft8SubtractWorkspace;
  return *state;
#endif
}

struct Ft2SubtractWorkspace
{
  std::vector<Complex> cref = std::vector<Complex> (static_cast<size_t> (kFt2NFrame));
  std::vector<float> dd = std::vector<float> (static_cast<size_t> (kFt2NMax));
};

Ft2SubtractWorkspace& ft2_workspace ()
{
  DECODIUM_THREAD_OBJECT (Ft2SubtractWorkspace, state, {});
  return state;
}

struct Ft4SubtractWorkspace
{
  std::vector<Complex> cref = std::vector<Complex> (static_cast<size_t> (kFt4NFrame));
};

Ft4SubtractWorkspace& ft4_workspace ()
{
  DECODIUM_THREAD_OBJECT (Ft4SubtractWorkspace, state, {});
  return state;
}

std::array<Complex, kNTab> const& ctab ()
{
  static std::array<Complex, kNTab> table = [] {
    std::array<Complex, kNTab> value {};
    for (int i = 0; i < kNTab; ++i)
      {
        float const phase = static_cast<float> (i) * kTwoPi / static_cast<float> (kNTab);
        value[static_cast<size_t> (i)] = Complex (std::cos (phase), std::sin (phase));
      }
    return value;
  }();
  return table;
}

struct Ft8SubtractFilter
{
  std::array<Complex, kFt8NMax> spectrum {};
  std::array<float, kFt8NFilt / 2 + 1> endcorrection {};
  bool ready {false};
};

Ft8SubtractFilter& subtract_filter ()
{
  thread_local Ft8SubtractFilter filter;
  if (!filter.ready)
    {
      auto& fft = complex_fft ();
      if (!fft.valid ())
        {
          return filter;
        }

      std::array<float, kFt8NFilt + 1> window {};
      float sumw = 0.0f;
      for (int j = -kFt8NFilt / 2; j <= kFt8NFilt / 2; ++j)
        {
          float const value = std::pow (std::cos (kPi * static_cast<float> (j)
                                                  / static_cast<float> (kFt8NFilt)), 2.0f);
          window[static_cast<size_t> (j + kFt8NFilt / 2)] = value;
          sumw += value;
        }

      Complex* cw = fft.values ();
      std::fill (cw, cw + kFt8NMax, Complex {});
      for (int i = 0; i <= kFt8NFilt; ++i)
        {
          cw[i] = Complex (window[static_cast<size_t> (i)] / sumw, 0.0f);
        }
      std::rotate (cw, cw + (kFt8NFilt / 2 + 1), cw + kFt8NMax);
      fftwf_execute (fft.forward);

      float const fac = 1.0f / static_cast<float> (kFt8NMax);
      for (int i = 0; i < kFt8NMax; ++i)
        {
          filter.spectrum[static_cast<size_t> (i)] = cw[i] * fac;
        }

      std::array<float, kFt8NFilt + 2> suffix {};
      suffix[kFt8NFilt + 1] = 0.0f;
      for (int i = kFt8NFilt; i >= 0; --i)
        {
          suffix[static_cast<size_t> (i)] = suffix[static_cast<size_t> (i + 1)] + window[static_cast<size_t> (i)];
        }
      for (int j = 0; j <= kFt8NFilt / 2; ++j)
        {
          float const tail = suffix[static_cast<size_t> (kFt8NFilt / 2 + j)];
          filter.endcorrection[static_cast<size_t> (j)] = 1.0f / (1.0f - tail / sumw);
        }

      filter.ready = true;
    }
  return filter;
}

struct Ft2SubtractFilter
{
  std::array<Complex, kFt2NMax> spectrum {};
  std::vector<float> endcorrection;   // vuoto = nessuna correzione ai bordi
  int nfilt {kFt2NFilt};
  bool ready {false};
};

// FT2 asincrono F4: lunghezza del filtro che stima ampiezza e fase del
// segnale da sottrarre. I 700 campioni classici (58 ms, ~17 Hz di banda) si
// portano via anche un debole vicino: sottraendo un forte 10 dB sopra, il
// debole a 5-50 Hz resta sporco a -8,7 dB della sua energia; con 2000
// campioni (167 ms, come FT8 in proporzione) a -12,9 dB. Al banco genpair (149
// deboli accanto a un forte) il decode asincrono passa da 78 a 95 deboli
// presi (da soli 111), soglia -12,9 -> -13,8 dB; scena L1 e rumore invariati.
// Il prezzo e' la tolleranza alla variazione di frequenza del forte: residuo -28,6 -> -27,9 dB
// a 1 Hz/s, -28,3 -> -23,1 dB a 2 Hz/s. DECODIUM_FT2_SUB_NFILT=700 torna al
// filtro classico (senza correzione ai bordi).
constexpr int kFt2NFiltDefault = 2000;

int ft2_subtract_nfilt ()
{
  static int const value = [] {
    char const* e = std::getenv ("DECODIUM_FT2_SUB_NFILT");
    int const v = e ? std::atoi (e) : kFt2NFiltDefault;
    return v >= 100 && v <= 8000 ? (v / 2) * 2 : kFt2NFiltDefault;
  }();
  return value;
}

Ft2SubtractFilter& ft2_subtract_filter ()
{
  thread_local Ft2SubtractFilter filter;
  if (!filter.ready)
    {
      auto& fft = ft2_complex_fft ();
      if (!fft.valid ())
        {
          return filter;
        }

      int const nfilt = ft2_subtract_nfilt ();
      filter.nfilt = nfilt;
      std::vector<float> window (static_cast<size_t> (nfilt + 1));
      float sumw = 0.0f;
      for (int j = -nfilt / 2; j <= nfilt / 2; ++j)
        {
          float const value = std::pow (std::cos (kPi * static_cast<float> (j)
                                                  / static_cast<float> (nfilt)), 2.0f);
          window[static_cast<size_t> (j + nfilt / 2)] = value;
          sumw += value;
        }

      Complex* cw = fft.values ();
      std::fill (cw, cw + kFt2NMax, Complex {});
      for (int i = 0; i <= nfilt; ++i)
        {
          cw[i] = Complex (window[static_cast<size_t> (i)] / sumw, 0.0f);
        }
      std::rotate (cw, cw + (nfilt / 2 + 1), cw + kFt2NMax);

      // Correzione ai bordi del frame (come in FT8), solo con un filtro diverso
      // dal classico: vicino ai bordi la media vede zeri e sottostima.
      if (nfilt != kFt2NFilt)
        {
          std::vector<float> suffix (static_cast<size_t> (nfilt + 2), 0.0f);
          for (int i = nfilt; i >= 0; --i)
            suffix[static_cast<size_t> (i)] = suffix[static_cast<size_t> (i + 1)] + window[static_cast<size_t> (i)];
          filter.endcorrection.assign (static_cast<size_t> (nfilt / 2 + 1), 1.0f);
          for (int j = 0; j <= nfilt / 2; ++j)
            filter.endcorrection[static_cast<size_t> (j)] =
                1.0f / (1.0f - suffix[static_cast<size_t> (nfilt / 2 + j)] / sumw);
        }
      fftwf_execute (fft.forward);

      float const fac = 1.0f / static_cast<float> (kFt2NMax);
      for (int i = 0; i < kFt2NMax; ++i)
        {
          filter.spectrum[static_cast<size_t> (i)] = cw[i] * fac;
        }

      filter.ready = true;
    }
  return filter;
}

struct Ft4SubtractFilter
{
  std::array<Complex, kFt4NMax> spectrum {};
  bool ready {false};
};

Ft4SubtractFilter& ft4_subtract_filter ()
{
  thread_local Ft4SubtractFilter filter;
  if (!filter.ready)
    {
      auto& fft = ft4_complex_fft ();
      if (!fft.valid ())
        {
          return filter;
        }

      std::array<float, kFt4NFilt + 1> window {};
      float sumw = 0.0f;
      for (int j = -kFt4NFilt / 2; j <= kFt4NFilt / 2; ++j)
        {
          float const value = std::pow (std::cos (kPi * static_cast<float> (j)
                                                  / static_cast<float> (kFt4NFilt)), 2.0f);
          window[static_cast<size_t> (j + kFt4NFilt / 2)] = value;
          sumw += value;
        }

      Complex* cw = fft.values ();
      std::fill (cw, cw + kFt4NMax, Complex {});
      for (int i = 0; i <= kFt4NFilt; ++i)
        {
          cw[i] = Complex (window[static_cast<size_t> (i)] / sumw, 0.0f);
        }
      std::rotate (cw, cw + (kFt4NFilt / 2 + 1), cw + kFt4NMax);
      fftwf_execute (fft.forward);

      float const fac = 1.0f / static_cast<float> (kFt4NMax);
      for (int i = 0; i < kFt4NMax; ++i)
        {
          filter.spectrum[static_cast<size_t> (i)] = cw[i] * fac;
        }

      filter.ready = true;
    }
  return filter;
}

void generate_ft8_reference (int const* itone, float f0, Complex* out)
{
  if (!itone || !out || !std::isfinite (f0))
    {
      return;
    }

  // L'impulso GFSK non dipende dal segnale: si calcola una volta sola invece di
  // 11520 erff a ogni sottrazione.
  static std::array<float, 3 * kNsps> const pulse = [] {
    std::array<float, 3 * kNsps> values {};
    for (int i = 0; i < 3 * kNsps; ++i)
      {
        float const tt = (static_cast<float> (i + 1) - 1.5f * static_cast<float> (kNsps))
          / static_cast<float> (kNsps);
        values[static_cast<size_t> (i)] = gfsk_pulse (kBt, tt);
      }
    return values;
  }();
  std::vector<float> dphi (static_cast<size_t> ((kNtone + 2) * kNsps), 0.0f);

  float const dphi_peak = kTwoPi / static_cast<float> (kNsps);
  for (int j = 0; j < kNtone; ++j)
    {
      int const ib = j * kNsps;
      int const tone = std::max (0, std::min (7, itone[j]));
      for (int i = 0; i < 3 * kNsps; ++i)
        {
          dphi[static_cast<size_t> (ib + i)] += dphi_peak * pulse[static_cast<size_t> (i)]
            * static_cast<float> (tone);
        }
    }

  int const first_tone = std::max (0, std::min (7, itone[0]));
  int const last_tone = std::max (0, std::min (7, itone[kNtone - 1]));
  for (int i = 0; i < 2 * kNsps; ++i)
    {
      dphi[static_cast<size_t> (i)] += dphi_peak * static_cast<float> (first_tone)
        * pulse[static_cast<size_t> (kNsps + i)];
      dphi[static_cast<size_t> (kNtone * kNsps + i)] += dphi_peak
        * static_cast<float> (last_tone) * pulse[static_cast<size_t> (i)];
    }

  float const carrier_step = kTwoPi * f0 / kFt8SampleRate;
  auto const& table = ctab ();
  float phi = 0.0f;
  for (int j = kNsps, k = 0; j < kNsps + kFt8NFrame; ++j, ++k)
    {
      int const index = std::max (0, std::min (kNTab - 1,
                                              static_cast<int> (phi * static_cast<float> (kNTab) / kTwoPi)));
      out[k] = table[static_cast<size_t> (index)];
      phi = wrap_phase (phi + dphi[static_cast<size_t> (j)] + carrier_step);
    }

  int const nramp = static_cast<int> (std::lround (static_cast<float> (kNsps) / 8.0f));
  for (int i = 0; i < nramp; ++i)
    {
      float const env = 0.5f * (1.0f - std::cos (kTwoPi * static_cast<float> (i)
                                                 / (2.0f * static_cast<float> (nramp))));
      out[i] *= env;
    }
  int const tail_start = kNtone * kNsps - nramp;
  for (int i = 0; i < nramp; ++i)
    {
      float const env = 0.5f * (1.0f + std::cos (kTwoPi * static_cast<float> (i)
                                                 / (2.0f * static_cast<float> (nramp))));
      out[tail_start + i] *= env;
    }
}

void generate_ft2_reference (int const* itone, float f0, Complex* out)
{
  if (!itone || !out || !std::isfinite (f0))
    {
      return;
    }

  static std::array<float, 3 * kFt2Nsps> const pulse = [] {
    std::array<float, 3 * kFt2Nsps> value {};
    for (int i = 0; i < 3 * kFt2Nsps; ++i)
      {
        float const tt = (static_cast<float> (i + 1) - 1.5f * static_cast<float> (kFt2Nsps))
          / static_cast<float> (kFt2Nsps);
        value[static_cast<size_t> (i)] = gfsk_pulse (1.0f, tt);
      }
    return value;
  }();

  std::array<float, kFt2NFrame> dphi {};
  float const dphi_peak = kTwoPi / static_cast<float> (kFt2Nsps);
  for (int j = 0; j < kFt2Ntone; ++j)
    {
      int const ib = j * kFt2Nsps;
      for (int i = 0; i < 3 * kFt2Nsps; ++i)
        {
          dphi[static_cast<size_t> (ib + i)] += dphi_peak * pulse[static_cast<size_t> (i)]
            * static_cast<float> (itone[j]);
        }
    }

  float const carrier_step = kTwoPi * f0 / kFt2SampleRate;
  float phi = 0.0f;
  for (int j = 0; j < kFt2NFrame; ++j)
    {
      out[j] = Complex (std::cos (phi), std::sin (phi));
      phi = wrap_phase (phi + dphi[static_cast<size_t> (j)] + carrier_step);
    }

  for (int i = 0; i < kFt2Nsps; ++i)
    {
      float const env = 0.5f * (1.0f - std::cos (kTwoPi * static_cast<float> (i)
                                                 / (2.0f * static_cast<float> (kFt2Nsps))));
      out[i] *= env;
    }

  int const tail_start = (kFt2Ntone + 1) * kFt2Nsps;
  for (int i = 0; i < kFt2Nsps; ++i)
    {
      float const env = 0.5f * (1.0f + std::cos (kTwoPi * static_cast<float> (i)
                                                 / (2.0f * static_cast<float> (kFt2Nsps))));
      out[tail_start + i] *= env;
    }
}

void generate_ft4_reference (int const* itone, float f0, Complex* out)
{
  if (!itone || !out || !std::isfinite (f0))
    {
      return;
    }

  static std::array<float, 3 * kFt4Nsps> const pulse = [] {
    std::array<float, 3 * kFt4Nsps> value {};
    for (int i = 0; i < 3 * kFt4Nsps; ++i)
      {
        float const tt = (static_cast<float> (i + 1) - 1.5f * static_cast<float> (kFt4Nsps))
          / static_cast<float> (kFt4Nsps);
        value[static_cast<size_t> (i)] = gfsk_pulse (1.0f, tt);
      }
    return value;
  }();

  std::array<float, kFt4NFrame> dphi {};
  float const dphi_peak = kTwoPi / static_cast<float> (kFt4Nsps);
  for (int j = 0; j < kFt4Ntone; ++j)
    {
      int const ib = j * kFt4Nsps;
      for (int i = 0; i < 3 * kFt4Nsps; ++i)
        {
          dphi[static_cast<size_t> (ib + i)] += dphi_peak * pulse[static_cast<size_t> (i)]
            * static_cast<float> (itone[j]);
        }
    }

  float const carrier_step = kTwoPi * f0 / kFt4SampleRate;
  float phi = 0.0f;
  for (int j = 0; j < kFt4NFrame; ++j)
    {
      out[j] = Complex (std::cos (phi), std::sin (phi));
      phi = wrap_phase (phi + dphi[static_cast<size_t> (j)] + carrier_step);
    }

  for (int i = 0; i < kFt4Nsps; ++i)
    {
      float const env = 0.5f * (1.0f - std::cos (kTwoPi * static_cast<float> (i)
                                                 / (2.0f * static_cast<float> (kFt4Nsps))));
      out[i] *= env;
    }

  int const tail_start = (kFt4Ntone + 1) * kFt4Nsps;
  for (int i = 0; i < kFt4Nsps; ++i)
    {
      float const env = 0.5f * (1.0f + std::cos (kTwoPi * static_cast<float> (i)
                                                 / (2.0f * static_cast<float> (kFt4Nsps))));
      out[tail_start + i] *= env;
    }
}

float ft8_subtract_band_energy (Ft8RealFft& rfft, float f0)
{
  fftwf_execute (rfft.plan);
  float const df = kFt8SampleRate / static_cast<float> (kFt8NMax);
  int ia = static_cast<int> ((f0 - 1.5f * 6.25f) / df);
  int ib = static_cast<int> ((f0 + 8.5f * 6.25f) / df);
  ia = std::max (0, std::min (ia, kFt8NMax / 2));
  ib = std::max (0, std::min (ib, kFt8NMax / 2));
  if (ib < ia)
    {
      return 0.0f;
    }

  float sqq = 0.0f;
  for (int i = ia; i <= ib; ++i)
    {
      float const re = rfft.out[i][0];
      float const im = rfft.out[i][1];
      sqq += re * re + im * im;
    }
  return sqq;
}

float evaluate_subtract_metric (float const* source,
                                Complex const* cref,
                                int nstart,
                                float f0,
                                bool refine_metric,
                                Complex const* cw,
                                float const* endcorrection,
                                int nfilt,
                                float* destination)
{
  auto& cfft = complex_fft ();
  auto& rfft = real_fft ();
  if (!cfft.valid () || !rfft.valid ())
    {
      return 0.0f;
    }

  Complex* cfilt = cfft.values ();
  std::copy (source, source + kFt8NMax, destination);

  for (int i = 0; i < kFt8NFrame; ++i)
    {
      int const sample_index = nstart - 1 + i;
      if (sample_index >= 0 && sample_index < kFt8NMax)
        {
          cfilt[i] = Complex (source[sample_index], 0.0f) * std::conj (cref[i]);
        }
      else
        {
          cfilt[i] = Complex {};
        }
    }
  std::fill (cfilt + kFt8NFrame, cfilt + kFt8NMax, Complex {});

  fftwf_execute (cfft.forward);
  for (int i = 0; i < kFt8NMax; ++i)
    {
      cfilt[i] *= cw[i];
    }
  fftwf_execute (cfft.inverse);

  for (int i = 0; i <= nfilt / 2; ++i)
    {
      cfilt[i] *= endcorrection[i];
      cfilt[kFt8NFrame - 1 - i] *= endcorrection[i];
    }

  std::fill (rfft.in, rfft.in + kFt8NMax, 0.0f);
  for (int i = 0; i < kFt8NFrame; ++i)
    {
      int const sample_index = nstart - 1 + i;
      if (sample_index >= 0 && sample_index < kFt8NMax)
        {
          Complex const z = cfilt[i] * cref[i];
          destination[sample_index] -= 2.0f * z.real ();
          rfft.in[i] = destination[sample_index];
        }
    }

  if (!refine_metric)
    {
      return 0.0f;
    }

  return ft8_subtract_band_energy (rfft, f0);
}

}

extern "C" void ftx_subtract_ft8_c (float* dd0, int const* itone, float f0, float dt, int lrefinedt)
{
  if (!dd0 || !itone || !std::isfinite (f0) || !std::isfinite (dt))
    {
      return;
    }

  auto& filter = subtract_filter ();
  if (!filter.ready)
    {
      return;
    }

  auto& state = workspace ();
  if (state.cref.size () != static_cast<size_t> (kFt8NFrame)
      || state.dd.size () != static_cast<size_t> (kFt8NMax))
    {
      return;
    }
  generate_ft8_reference (itone, f0, state.cref.data ());

  auto do_subtract = [&] (int idt, bool refine_metric, float* destination) {
    int const nstart = static_cast<int> (dt * kFt8SampleRate) + 1 + idt;
    return evaluate_subtract_metric (dd0, state.cref.data (), nstart, f0, refine_metric,
                                     filter.spectrum.data (), filter.endcorrection.data (),
                                     kFt8NFilt, destination);
  };

  if (lrefinedt != 0)
    {
      float sqa = do_subtract (-90, true, state.dd.data ());
      float sqb = do_subtract (90, true, state.dd.data ());
      float sq0 = do_subtract (0, true, state.dd.data ());
      float const b = sqb - sqa;
      float const c = sqb + sqa - 2.0f * sq0;
      static bool const check_endpoints = [] {
        char const* setting = std::getenv ("DECODIUM_FT8_SUBTRACT_ENDPOINTS");
        return !setting || (setting[0] == '1' && setting[1] == '\0');
      } ();
      // A concave or unresolved fit has no trustworthy interior minimum.
      // Compare measured endpoints and the centre, then require a measured
      // power reduction against the original audio at precisely that offset.
      if (check_endpoints && !(c >= 1.0e-30f && std::abs (b) <= 2.0f * c))
        {
          if (!std::isfinite (sqa) || !std::isfinite (sqb) || !std::isfinite (sq0))
            return;
          int offset = 0;
          float best = sq0;
          if (sqa < best) { offset = -90; best = sqa; }
          if (sqb < best) { offset = 90; best = sqb; }
          auto& rfft = real_fft ();
          if (!rfft.valid () || !complex_fft ().valid ()) return;
          int const start = static_cast<int> (dt * kFt8SampleRate) + offset;
          int const first = std::max (0, -start);
          int const end = std::min (kFt8NFrame, kFt8NMax - start);
          if (first >= end) return;
          std::fill_n (rfft.in, kFt8NMax, 0.0f);
          std::copy (dd0 + (start + first), dd0 + (start + end), rfft.in + first);
          float const original = ft8_subtract_band_energy (rfft, f0);
          if (!std::isfinite (original) || !(best < 0.9f * original)) return;
          // The last residual in state.dd is the centre measurement.
          if (offset != 0) do_subtract (offset, false, state.dd.data ());
          std::copy (state.dd.begin (), state.dd.end (), dd0);
          return;
        }
      if (std::abs (c) < 1.0e-30f)
        {
          return;
        }
      float const dx = -b / (2.0f * c);
      if (std::abs (dx) > 1.0f)
        {
          return;
        }
      int const i2 = static_cast<int> (std::lround (90.0f * dx));
      do_subtract (i2, false, state.dd.data ());
      std::copy (state.dd.begin (), state.dd.end (), dd0);
      return;
    }

  do_subtract (0, false, state.dd.data ());
  std::copy (state.dd.begin (), state.dd.end (), dd0);
}

extern "C" void ftx_gen_ft8_refsig_c (int const* itone, float f0, fftwf_complex* cref_out)
{
  if (!itone || !cref_out)
    {
      return;
    }

  generate_ft8_reference (itone, f0, reinterpret_cast<Complex*> (cref_out));
}

extern "C" void genft8refsig_ (int* itone, fftwf_complex* cref_out, float* f0)
{
  if (!f0)
    {
      return;
    }
  ftx_gen_ft8_refsig_c (itone, *f0, cref_out);
}

extern "C" void subtractft8_ (float* dd0, int* itone, float* f0, float* dt, int* lrefinedt)
{
  if (!f0 || !dt)
    {
      return;
    }

  int const refine = (lrefinedt && *lrefinedt != 0) ? 1 : 0;
  ftx_subtract_ft8_c (dd0, itone, *f0, *dt, refine);
}

extern "C" void ftx_subtract_ft8var_c (float* dd8, int const* itone, float f0, float dt,
                                       int nfilt, fftwf_complex const* cw,
                                       float const* endcorrection)
{
  if (!dd8 || !itone || !cw || !endcorrection || nfilt <= 0)
    {
      return;
    }

  auto& state = workspace ();
  if (state.cref.size () != static_cast<size_t> (kFt8NFrame))
    {
      return;
    }
  generate_ft8_reference (itone, f0, state.cref.data ());
  int const nstart = static_cast<int> (dt * kFt8SampleRate) + 1;
  evaluate_subtract_metric (dd8, state.cref.data (), nstart, f0, false,
                            reinterpret_cast<Complex const*> (cw), endcorrection,
                            nfilt, dd8);
}

// PrimeSync: fit a single stable decoded carrier across the full frame. Do not
// follow a second station's symbol envelope with a short tracking filter.
static bool prime29Subtract (float* data, int size, Complex const* ref, int n,
                             int origin, int nsps, int const* tones, Complex* fitted = nullptr)
{
  bool const eight = nsps == kNsps;
  if (origin < 0 || origin > size-n) { if (prime_sic::flag ("DECODIUM_PRIMESIC_TRACE")) std::fprintf(stderr,"SICreject origin\n"); return bool(0); }
  constexpr int blocks = 32;
  std::array<Complex,blocks> best {};
  int start = origin;
  float score = 0;
  auto evaluate = [&] (int pos) {
    if (pos < 0 || pos > size-n) return;
    std::array<Complex,blocks> sums {};
    float power = 0;
    for (int k=0; k<blocks; ++k)
      {
        Complex sum {};
        for (int i=k*n/blocks; i<(k+1)*n/blocks; ++i)
          sum += data[pos+i] * std::conj (ref[i]);
        sums[k]=sum;
        power += std::norm (sum);
      }
    if (power > score) { score=power; best=sums; start=pos; }
  };
  for (int k=-4; k<=4; ++k) evaluate (origin + k*nsps/32);
  int coarse = start;
  for (int k=-3; k<=3; ++k) if (k) evaluate (coarse + k*nsps/128);
  if (!(score > 0)) { if (prime_sic::flag ("DECODIUM_PRIMESIC_TRACE")) std::fprintf(stderr,"SICreject score\n"); return bool(0); }
  float peak = 0, cycles = 0;
  for (int j=-96; j<=96; ++j)
    {
      Complex turn = std::polar (1.f, -kTwoPi*j/(16.f*blocks)), sum {};
      for (int k=blocks-1; k>=0; --k) sum = sum*turn + best[k];
      if (std::norm (sum)>peak) { peak=std::norm (sum); cycles=j/16.f; }
    }
  if (prime_sic::flag ("DECODIUM_PRIMESIC_TRACE")) std::fprintf(stderr,"SICcoherence %.4f\n",peak/(blocks*score));
  // V2: estimate the complex channel at each symbol after carrier correction.
  if (eight && fitted && n==kFt8NFrame && nsps==kNsps &&
      prime_profile::flag("DECODIUM_PRIMESIC357_V3") && peak<.98f*blocks*score) {
    constexpr int N=79;
    std::array<Complex,N> obs{},bestFit{};
    Complex turn=std::polar(1.f,kTwoPi*cycles/n);
    float total=0;
    for(int k=0;k<N;++k) {
      Complex phase=std::polar(1.f,kTwoPi*cycles*k/N);
      for(int j=0;j<nsps;++j,phase*=turn) {
        int i=k*nsps+j;
        obs[k]+=data[start+i]*std::conj(ref[i]*phase);
      }
      obs[k]*=2.f/nsps;
      total+=std::norm(obs[k]);
    }
    // Local quadratic regression. Omit the target symbol during prediction.
    // Residualize the shared Costas pattern so the weaker sync survives.
    float limit=.20f*total;
    int selected=0;
    for(int width:{7,11,17}) {
      std::array<Complex,N> fit{};
      std::array<float,N> pilot{};
      Complex bias{};
      float weight=0;
      for(int k=0;k<N;++k) {
        int first=std::clamp(k-width/2,0,N-width);
        double a=0,b=0,c=0,d=0,e=0;
        for(int j=first;j<first+width;++j) if(j!=k) {
          double x=j-k;
          a++;b+=x;c+=x*x;d+=x*x*x;e+=x*x*x*x;
        }
        double A=c*e-d*d,B=c*d-b*e,C=b*d-c*c;
        for(int j=first;j<first+width;++j) if(j!=k) {
          double x=j-k;
          float w=float((A+B*x+C*x*x)/(a*A+b*B+c*C));
          fit[k]+=w*obs[j];
          if(j%36<7) pilot[k]+=w;
        }
        float r=float(k%36<7)-pilot[k];
        bias+=r*(obs[k]-fit[k]); weight+=r*r;
      }
      bias/=weight;
      if(std::norm(bias)>.09f*total/N) continue;
      float loss=0;
      for(int k=0;k<N;++k) {
        fit[k]-=pilot[k]*bias;
        loss+=std::norm(obs[k]-fit[k]-(k%36<7?bias:Complex{}));
      }
      if(loss<limit) {limit=loss;bestFit=fit;selected=width;}
    }
    if(selected) {
      double input=0,model=0,dot=0;
      for(int k=0;k<N;++k) {
        Complex phase=std::polar(1.f,kTwoPi*cycles*k/N);
        for(int j=0;j<nsps;++j,phase*=turn) {
          int i=k*nsps+j;
          float u=(j+.5f)/nsps-.5f;
          int next=std::clamp(k+(u<0?-1:1),0,N-1);
          auto z=ref[i]*phase*(bestFit[k]+std::abs(u)*(bestFit[next]-bestFit[k]));
          fitted[start+i]=z;
          float y=data[start+i];
          input+=y*y;model+=z.real()*z.real();dot+=y*z.real();
        }
      }
      if(model>0 && dot>0 && dot*dot>.006*input*model) {
        for(int i=0;i<n;++i) data[start+i]-=fitted[start+i].real();
        return true;
      }
      std::fill_n(fitted+start,n,Complex{});
    }
  }
  // Fallback: choose a local envelope by leave-one-block-out prediction.
  if (eight && fitted && n==kFt8NFrame && prime_profile::flag("DECODIUM_PRIMESIC357_V3") && peak<0.98f*blocks*score)
    {
      constexpr int width=kFt8NFrame/blocks;
      std::array<Complex,blocks> base{}, envelope{};
      Complex mean{};
      for (int k=0;k<blocks;k++) {
        base[k]=best[k]*std::polar(1.f,-kTwoPi*cycles*(k+.5f)/blocks);
        mean+=base[k];
      }
      mean/=float(blocks);
      float err=0;
      for(auto z:base) err+=std::norm(z-mean);
      float limit=std::min(.2f*score,.8f*err);
      int selected=0;
      for(int span:{3,5,7}) {
        std::array<Complex,blocks> estimate{};
        float loss=0;
        for(int k=0;k<blocks;k++) {
          int first=std::clamp(k-span/2,0,blocks-span);
          for(int j=first;j<first+span;j++) if(j!=k) estimate[k]+=base[j];
          estimate[k]/=float(span-1);
          loss+=std::norm(estimate[k]-base[k]);
        }
        if(loss<limit) {selected=span;limit=loss;envelope=estimate;}
      }
      if(selected) {
        double power=0,model=0,dot=0;
        Complex phase{1,0}, turn=std::polar(1.f,kTwoPi*cycles/n);
        for(int i=0;i<n;i++,phase*=turn) {
          float u=(i+.5f)/width-.5f;
          int k=std::clamp(int(u),0,blocks-2);
          float w=std::clamp(u-k,0.f,1.f);
          auto z=ref[i]*phase*((1-w)*envelope[k]+w*envelope[k+1])*(2.f/width);
          fitted[start+i]=z;
          float y=data[start+i];
          power+=y*y;model+=z.real()*z.real();dot+=y*z.real();
        }
        if(model>0 && dot>0 && dot*dot>.006*power*model) {
          float gain=float(std::min(1.0,dot/model));
          for(int i=0;i<n;i++) data[start+i]-=gain*fitted[start+i].real();
          return true;
        }
        std::fill_n(fitted+start,n,Complex{});
      }
    }
  if (peak < 0.78f*blocks*score && eight && fitted && n==kFt8NFrame)
    {
      // Predict each block from its two neighbours, excluding its own samples.
      constexpr int width=kFt8NFrame/blocks;
      std::array<Complex,blocks> pred {};
      Complex cross {};
      float norm=0, observed=0;
      for(int k=1;k<blocks-1;++k)
        {
          pred[k]=(best[k-1]+best[k+1])*0.5f;
          cross+=best[k]*std::conj(pred[k]);
          norm+=std::norm(pred[k]);
          observed+=std::norm(best[k]);
        }
      if(!(norm>0 && observed>0)) return false;
      float coherence=std::norm(cross)/(norm*observed);
      if (prime_sic::flag ("DECODIUM_PRIMESIC_TRACE")) std::fprintf(stderr,"SICpredict coherence=%.4f shift=%d\n",coherence,start-origin);
      if(!(coherence>=0.78f && cross.real()>0)) return false;
      float inputPower=0, modelPower=0, prod=0;
      for(int i=0;i<n;++i)
        {
          float u=(i+0.5f)/width-0.5f;
          int k=std::clamp(int(u),0,blocks-2);
          float w=std::clamp(u-k,0.f,1.f);
          Complex z=ref[i]*((1.f-w)*pred[k]+w*pred[k+1])*(2.f/width);
          fitted[start+i]=z;
          float y=data[start+i];
          inputPower+=y*y;
          modelPower+=z.real()*z.real();
          prod+=z.real()*y;
        }
      if(!(modelPower>0 && prod>0 && prod*prod>0.006f*inputPower*modelPower)) return false;
      float gain=std::min(1.f,prod/modelPower);
      for(int i=0;i<n;++i) data[start+i]-=gain*fitted[start+i].real();
      if (prime_sic::flag ("DECODIUM_PRIMESIC_TRACE")) std::fprintf(stderr,"SICadaptive removed=%.5f\n",gain*(2*prod-gain*modelPower)/inputPower);
      return true;
    }
if (peak < 0.78f*blocks*score) { if (prime_sic::flag ("DECODIUM_PRIMESIC_TRACE")) std::fprintf(stderr,"SICreject coherence\n"); return bool(0); }
  Complex step=std::polar (1.f, kTwoPi*cycles/n), phase {1,0};
  Complex projection {};
  float energy=0, input=0;
  for (int i=0; i<n; ++i, phase*=step)
    {
      auto z=ref[i]*phase;
      projection += data[start+i]*std::conj (z);
      energy += std::norm (z);
      input += data[start+i]*data[start+i];
    }
  // Strong signals only. Weak or fading frames retain the standard path.
  float removed = 2.f*std::norm (projection);
  if (prime_sic::flag ("DECODIUM_PRIMESIC_TRACE")) std::fprintf(stderr,"SICpower %.6f\n",removed/(energy*input));
  if (!(energy>0 && removed>0.006f*energy*input && removed<=1.01f*energy*input)) { if (prime_sic::flag ("DECODIUM_PRIMESIC_TRACE")) std::fprintf(stderr,"SICreject power\n"); return bool(0); }
  auto gain=2.f*projection/energy;
  // Estimate the amplitude on data symbols only. Remove the common
  // component of the possible tones to reduce co-channel bias.
  Complex cross {}, model {};
  std::array<Complex,kNsps> weights {};
  Complex turn = std::polar (1.f, kTwoPi/nsps), unit {1,0};
  for (int j=0; j<nsps; ++j, unit*=turn)
    {
        weights[j] = 0.25f*(Complex {1,0}+unit)*(Complex {1,0}+unit*unit);
        if (eight) weights[j] *= 0.5f*(Complex {1,0}+unit*unit*unit*unit);
      }
  phase={1,0};
  for (int symbol=0; symbol<(eight ? 79 : 103); ++symbol)
    {
      if (eight ? symbol%36 < 7 : symbol%33 < 4) continue;
      int base=(symbol+(eight ? 0 : 1))*nsps;
      phase=std::polar (1.f,kTwoPi*cycles*base/n);
      auto delta=std::polar (1.f,-kTwoPi*tones[symbol]/nsps);
      Complex shift {1,0};
      for (int j=0; j<nsps; ++j, phase*=step, shift*=delta)
        {
          Complex z=ref[base+j]*phase;
          Complex kernel=std::conj (z*(Complex {1,0}-weights[j]*shift));
          cross += data[start+base+j]*kernel;
          model += z*kernel;
        }
    }
  if (std::abs (model)>0.4f*energy)
    {
      Complex clean=2.f*cross/model;
      if (std::abs (clean-gain)<0.20f*std::abs (gain)) gain=clean;
    }
  phase={1,0};
  for (int i=0; i<n; ++i, phase*=step)
    {
      if (fitted) fitted[start+i] = ref[i]*phase;
      data[start+i] -= (gain*ref[i]*phase).real ();
    }
  if (prime_profile::option("DECODIUM_PRIME_SHORT_TRACE", nullptr))
    std::fprintf (stderr,"PrimeSIC nsps=%d shift=%d cycles=%.3f coherence=%.3f\n",
                  nsps,start-origin,cycles,peak/(blocks*score));
  return true;
}

extern "C" bool prime30_ft8 (float* dd, int const* tones, float hz, float dt, Complex* fitted)
{
  if (!std::isfinite (dt) || !std::isfinite (hz) || dt<0 || dt>2.36f) { if (prime_sic::flag ("DECODIUM_PRIMESIC_TRACE")) std::fprintf(stderr,"SICreject dt\n"); return bool(0); }
  auto& state = workspace ();
  if (state.cref.size () != kFt8NFrame) { if (prime_sic::flag ("DECODIUM_PRIMESIC_TRACE")) std::fprintf(stderr,"SICreject workspace\n"); return bool(0); }
  generate_ft8_reference (tones, hz, state.cref.data ());
  return prime29Subtract (dd, kFt8NMax, state.cref.data (), kFt8NFrame,
                          int (dt*kFt8SampleRate), kNsps, tones, fitted);
}

extern "C" bool prime29_ft2 (float* dd, int const* tones, float hz, float dt)
{
  if (!std::isfinite (dt) || !std::isfinite (hz) || dt<0 || dt>6) return false;
  auto& state = ft2_workspace ();
  if (state.cref.size () != kFt2NFrame) return false;
  generate_ft2_reference (tones, hz, state.cref.data ());
  return prime29Subtract (dd, kFt2NMax, state.cref.data (), kFt2NFrame,
                          static_cast<int> (dt*kFt2SampleRate)-kFt2Nsps, kFt2Nsps, tones);
}

extern "C" bool prime29_ft4 (float* dd, int const* tones, float hz, float dt)
{
  if (!std::isfinite (dt) || !std::isfinite (hz) || dt<0 || dt>6) return false;
  auto& state = ft4_workspace ();
  if (state.cref.size () != kFt4NFrame) return false;
  generate_ft4_reference (tones, hz, state.cref.data ());
  return prime29Subtract (dd, kFt4NMax, state.cref.data (), kFt4NFrame,
                          static_cast<int> (dt*kFt4SampleRate)-kFt4Nsps, kFt4Nsps, tones);
}

// Use the same GFSK pulse and ramps as ordinary FT2 subtraction.
extern "C" void ftx_ft2_reference_iq_c (int const* tones, float freq, float* wave, float* quad)
{
  std::vector<Complex> ref (kFt2NFrame);
  generate_ft2_reference (tones, freq, ref.data ());
  for (int i = 0; i < kFt2NFrame; ++i)
    {
      wave[i] = ref[i].imag ();
      quad[i] = ref[i].real ();
    }
}

extern "C" void ftx_subtract_ft2_c (float* dd0, int const* itone, float f0, float dt)
{
  if (!dd0 || !itone || !std::isfinite (f0) || !std::isfinite (dt))
    {
      return;
    }

  auto& filter = ft2_subtract_filter ();
  if (!filter.ready)
    {
      return;
    }

  auto& state = ft2_workspace ();
  if (state.cref.size () != static_cast<size_t> (kFt2NFrame)
      || state.dd.size () != static_cast<size_t> (kFt2NMax))
    {
      return;
    }

  auto& fft = ft2_complex_fft ();
  if (!fft.valid ())
    {
      return;
    }

  generate_ft2_reference (itone, f0, state.cref.data ());
  std::copy (dd0, dd0 + kFt2NMax, state.dd.begin ());

  Complex* cfilt = fft.values ();
  std::fill (cfilt, cfilt + kFt2NMax, Complex {});

  int const nstart = static_cast<int> (dt * kFt2SampleRate) + 1 - kFt2Nsps;
  for (int i = 0; i < kFt2NFrame; ++i)
    {
      int const sample_index = nstart - 1 + i;
      if (sample_index >= 0 && sample_index < kFt2NMax)
        {
          cfilt[i] = Complex (dd0[sample_index], 0.0f) * std::conj (state.cref[static_cast<size_t> (i)]);
        }
    }

  fftwf_execute (fft.forward);
  for (int i = 0; i < kFt2NMax; ++i)
    {
      cfilt[i] *= filter.spectrum[static_cast<size_t> (i)];
    }
  fftwf_execute (fft.inverse);
  if (!filter.endcorrection.empty ())
    {
      int const nc = std::min (static_cast<int> (filter.endcorrection.size ()), kFt2NFrame / 2);
      for (int i = 0; i < nc; ++i)
        {
          cfilt[i] *= filter.endcorrection[static_cast<size_t> (i)];
          cfilt[kFt2NFrame - 1 - i] *= filter.endcorrection[static_cast<size_t> (i)];
        }
    }

  for (int i = 0; i < kFt2NFrame; ++i)
    {
      int const sample_index = nstart - 1 + i;
      if (sample_index >= 0 && sample_index < kFt2NMax)
        {
          Complex const z = cfilt[i] * state.cref[static_cast<size_t> (i)];
          state.dd[static_cast<size_t> (sample_index)] -= 2.0f * z.real ();
        }
    }

  std::copy (state.dd.begin (), state.dd.end (), dd0);
}

extern "C" void ftx_subtract_ft4_c (float* dd0, int const* itone, float f0, float dt)
{
  if (!dd0 || !itone || !std::isfinite (f0) || !std::isfinite (dt))
    {
      return;
    }

  auto& filter = ft4_subtract_filter ();
  if (!filter.ready)
    {
      return;
    }

  auto& state = ft4_workspace ();
  if (state.cref.size () != static_cast<size_t> (kFt4NFrame))
    {
      return;
    }

  auto& fft = ft4_complex_fft ();
  if (!fft.valid ())
    {
      return;
    }

  generate_ft4_reference (itone, f0, state.cref.data ());

  Complex* cfilt = fft.values ();
  std::fill (cfilt, cfilt + kFt4NMax, Complex {});

  int const nstart = static_cast<int> (dt * kFt4SampleRate) + 1 - kFt4Nsps;
  for (int i = 0; i < kFt4NFrame; ++i)
    {
      int const sample_index = nstart - 1 + i;
      if (sample_index >= 0 && sample_index < kFt4NMax)
        {
          cfilt[i] = Complex (dd0[sample_index], 0.0f) * std::conj (state.cref[static_cast<size_t> (i)]);
        }
    }

  fftwf_execute (fft.forward);
  for (int i = 0; i < kFt4NMax; ++i)
    {
      cfilt[i] *= filter.spectrum[static_cast<size_t> (i)];
    }
  fftwf_execute (fft.inverse);

  // The FFT input no longer depends on the original samples.
  for (int i = 0; i < kFt4NFrame; ++i)
    {
      int const sample_index = nstart - 1 + i;
      if (sample_index >= 0 && sample_index < kFt4NMax)
        {
          Complex const z = cfilt[i] * state.cref[static_cast<size_t> (i)];
          dd0[sample_index] -= 2.0f * z.real ();
        }
    }
}

extern "C" void subtractft2_ (float* dd0, int* itone, float* f0, float* dt)
{
  if (!f0 || !dt)
    {
      return;
    }

  ftx_subtract_ft2_c (dd0, itone, *f0, *dt);
}

extern "C" void subtractft4_ (float* dd0, int* itone, float* f0, float* dt)
{
  if (!f0 || !dt)
    {
      return;
    }

  ftx_subtract_ft4_c (dd0, itone, *f0, *dt);
}

// Report-only measurement on a separate SIC residual. Project the decoded
// waveform onto 79 symbol intervals. The orthogonal subinterval components
// measure local noise, independent of the coherent signal projection.
extern "C" bool prime_ft8_residual_snr (float const* audio, int const* tones,
                                        float hz, float dt, int* report, Complex const* fitted)
{
  bool const trace=prime_profile::option("DECODIUM_PRIME_SHORT_TRACE", nullptr)!=nullptr;
  auto reject=[&](char const* reason){
    if(trace) std::fprintf(stderr,"SNRreject hz=%.2f reason=%s\n",hz,reason);
    return false;
  };
  if (!fitted || !audio || !tones || !report || !std::isfinite (hz) || !std::isfinite (dt)
      || hz < 200.f || hz > 4800.f || dt < 0.f || dt > 2.36f) return reject("input");
  auto& state = workspace ();
  if (state.cref.size () != kFt8NFrame) return reject("workspace");
  generate_ft8_reference (tones, hz, state.cref.data ());
  constexpr int parts = 32, length = kNsps/parts;
  double peak=0;
  int slope=0;
  int origin = 0;
  double strongest = 0, variance = 0;
  // Resolve the 5 ms time quantization without changing the decoded DT.
  for (int delta=-60; delta<=60; delta+=15)
    {
      int start = int (std::lround (dt*kFt8SampleRate)) + delta;
      if (start<0 || start>kFt8NMax-kFt8NFrame) continue;
      std::array<Complex,kNtone> trial {};
      double signal = 0, total = 0;
      for (int s=0; s<kNtone; ++s)
        for (int j=0; j<parts; ++j)
          {
            Complex z {};
            int base=s*kNsps+j*length;
            for (int i=base; i<base+length; ++i)
              z += audio[start+i]*std::conj (state.cref[i]);
            trial[s] += z;
            total += std::norm (z);
          }
      for (auto z : trial) signal += std::norm (z);
      // Compare timing hypotheses coherently: power per symbol alone
      // cannot distinguish a small delay from a tone-dependent phase shift.
      for (int bin=-96; bin<=96; ++bin)
        {
          Complex turn=std::polar (1.f,-kTwoPi*bin/(16.f*kNtone)), sum {};
          // Horner in reverse order computes sum(trial[k] * turn^k).
          // Positive slope must advance the reference in the final projection.
          for (int k=kNtone-1; k>=0; --k) sum=sum*turn+trial[k];
          if (std::norm (sum)>peak)
            {
              peak=std::norm (sum);
              slope=bin;
              origin=start;
              strongest=signal;
              variance=(total-signal/parts)/(kNtone*(parts-1)*length);
            }
        }
    }
  if (!(variance>0) || !std::isfinite (variance)) return reject("variance");
  // For a varying channel, compare matched symbol energy with neighbouring
  // frequency bins. Exclude the shared Costas symbols and test both payloads.
  if (!(peak>0.45*kNtone*strongest))
    {
      if(trace) std::fprintf(stderr,"SNRfallback hz=%.2f global=%.3f\n",hz,peak/(kNtone*strongest));
      std::array<double,58*10> noise {};
      std::array<double,58> power {};
      int m=0, q=0;
      for(int s=0;s<kNtone;++s)
        {
          if(s%36<7) continue;
          std::array<Complex,parts> bins {};
          for(int j=0;j<parts;++j)
            for(int k=0;k<length;++k)
              {
                int i=s*kNsps+j*length+k;
                bins[j]+=audio[origin+i]*std::conj(state.cref[i]);
              }
          Complex z {};
          for(auto v:bins) z+=v;
          power[m++]=std::norm(z);
          for(int f=-7;f<=7;++f)
            {
              if(std::abs(f)<3) continue;
              Complex u {}, rot=std::polar(1.f,kTwoPi*f/parts);
              for(auto v:bins) u=u*rot+v;
              noise[q++]=std::norm(u);
            }
        }
      if(m!=58 || q!=580) return reject("layout");
      auto mid=noise.begin()+q/2;
      std::nth_element(noise.begin(),mid,noise.end());
      double floor=*mid/std::log(2.);
      if(!(floor>0 && std::isfinite(floor))) return reject("floor");
      double half[2]={};
      for(int i=0;i<58;++i) half[i/29]+=power[i]/(29*floor);
      if(!(half[0]>1.8 && half[1]>1.8 &&
           std::max(half[0],half[1])<4*std::min(half[0],half[1]))) return reject("payload");
      double db=10*std::log10(((half[0]+half[1])*0.5-1)*kFt8SampleRate/(2500.*kNsps));
      if(trace) std::fprintf(stderr,"SNRlocal hz=%.2f before=%d measured=%.3f halves=%.2f,%.2f\n",hz,*report,db,half[0],half[1]);
      if(!std::isfinite(db)||db < -25.5 || db > -10. || std::abs(db-*report)>4.) return reject("local_range");
      if(trace) std::fprintf(stderr,"SNRaccepted local hz=%.2f before=%d after=%d\n",hz,*report,int(std::lround(db)));
      *report=int(std::lround(db));
      return true;
    }

  // Remove the component shared by the two references. Otherwise the
  // cancelled carrier absorbs part of the weaker signal at coincident DT.
  std::complex<double> xy {}, a {}, b {};
  double xx=0, yy=0;
  Complex step=std::polar (1.f,kTwoPi*slope/(16.f*kFt8NFrame)), phase {1,0};
  for (int i=0; i<kFt8NFrame; ++i, phase*=step)
    {
      auto x=state.cref[i]*phase, y=fitted[origin+i];
      xx+=std::norm (x);
      yy+=std::norm (y);
      xy+=std::conj (x)*y;
      a+=std::conj (x)*audio[origin+i];
      b+=std::conj (y)*audio[origin+i];
    }
  if (!(yy>0)) return reject("reference");
  double norm=xx-std::norm (xy)/yy;
  if (!(norm>0.5*xx)) return reject("overlap");
  double ratio=(std::norm (a-xy*b/yy)/(variance*norm)-1.)*kFt8SampleRate/(2500.*norm);
  if (!(ratio>0) || !std::isfinite (ratio)) return reject("ratio");
  double db=10.*std::log10 (ratio);
  if (db < -25.5 || db > -10. || std::abs (db-*report)>4.) return reject("range");
  int measured=int (std::lround (db));
  if (prime_profile::option("DECODIUM_PRIME_SHORT_TRACE", nullptr))
    std::fprintf (stderr,"PrimeSNR hz=%.2f before=%d measured=%.3f after=%d\n",hz,*report,db,measured);
  *report=measured;
  return true;
}
