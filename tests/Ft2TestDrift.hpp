#pragma once
#include <cmath>
#include <complex>
#include <vector>
#include <fftw3.h>

namespace ft2test {
  // One smooth fade per frame, with a specified peak-to-trough depth.
  // Preserve the actual energy of each waveform so SNR stays comparable.
  template<class Samples>
  void apply_fade (Samples& wave, float depth_db, int trial)
  {
    if (depth_db <= 0.f || wave.empty ()) return;
    double const floor = std::pow (10., -depth_db / 20.);
    double before = 0., after = 0.;
    int i = 0;
    for (auto& sample : wave)
      {
        double const phase = 6.283185307179586 * (double (i++) / wave.size () + (trial % 8) / 8.);
        before += sample * sample;
        sample *= floor + (1.-floor) * (1.+std::cos (phase)) * 0.5;
        after += sample * sample;
      }
    if (after > 0.)
      {
        float const scale = static_cast<float> (std::sqrt (before / after));
        for (auto& sample : wave) sample *= scale;
      }
  }
  // Deriva di frequenza lineare DENTRO la cornice del burst: 0 Hz all'inizio,
  // drift_hz alla fine (rampa, non un gradino). Serve a misurare se il
  // raggio di ricerca del sincronismo (ft2_sync_freq_radius_hz, default
  // +-12 Hz) perde davvero decodifiche per via della deriva vera durante lo
  // slot -- un problema diverso da quello (gia' risolto) della deriva FRA
  // due slot del tipo 8.
  //
  // Metodo: segnale analitico via trasformata di Hilbert (FFT, azzera le
  // frequenze negative, raddoppia le positive), poi si moltiplica per una
  // rampa di fase pi*drift_rate*t^2 (integrale di uno spostamento di
  // frequenza lineare in t) e si tiene la sola parte reale.
  template<class Samples>
  void apply_linear_drift (Samples& wave, float drift_hz, float sample_rate, float phase0 = 0.f)
  {
    if ((drift_hz == 0.0f && phase0 == 0.f) || wave.empty ())
      {
        return;
      }
    constexpr float kPi = 3.14159265358979323846f;
    int const n = static_cast<int> (wave.size ());
    std::vector<std::complex<float>> buf (static_cast<size_t> (n));
    for (int i = 0; i < n; ++i)
      {
        buf[static_cast<size_t> (i)] = std::complex<float> (wave[static_cast<size_t> (i)], 0.0f);
      }

    fftwf_plan const fwd = fftwf_plan_dft_1d (
        n, reinterpret_cast<fftwf_complex*> (buf.data ()),
        reinterpret_cast<fftwf_complex*> (buf.data ()), FFTW_FORWARD, FFTW_ESTIMATE);
    fftwf_execute (fwd);
    fftwf_destroy_plan (fwd);

    int const half = n / 2;
    for (int i = 1; i < half; ++i)
      {
        buf[static_cast<size_t> (i)] *= 2.0f;
      }
    for (int i = half; i < n; ++i)
      {
        buf[static_cast<size_t> (i)] = std::complex<float> (0.0f, 0.0f);
      }

    fftwf_plan const inv = fftwf_plan_dft_1d (
        n, reinterpret_cast<fftwf_complex*> (buf.data ()),
        reinterpret_cast<fftwf_complex*> (buf.data ()), FFTW_BACKWARD, FFTW_ESTIMATE);
    fftwf_execute (inv);
    fftwf_destroy_plan (inv);
    float const inv_n = 1.0f / static_cast<float> (n);

    double const duration_s = static_cast<double> (n) / static_cast<double> (sample_rate);
    double const drift_rate = static_cast<double> (drift_hz) / duration_s;
    for (int i = 0; i < n; ++i)
      {
        double const t = static_cast<double> (i) / static_cast<double> (sample_rate);
        double const phase = phase0 + static_cast<double> (kPi) * drift_rate * t * t;
        std::complex<float> const rot (static_cast<float> (std::cos (phase)),
                                       static_cast<float> (std::sin (phase)));
        wave[static_cast<size_t> (i)] = (buf[static_cast<size_t> (i)] * inv_n * rot).real ();
      }
  }
}
