// test_ftx_weak_decode.cpp
//
// Regression test for weak-signal FT8/FT4/FT2 decode sensitivity.  The
// synthetic channel follows the WSJT simulator convention: S/N is referenced to
// a 2500 Hz bandwidth, with real AWGN over the 12 kHz sampled audio stream.

#include "Detector/Ft8PrimeCombine.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <complex>
#include <random>
#include <vector>

#include <fftw3.h>
#include "Ft2TestDrift.hpp"
#include "../Detector/Ft2Cochannel.hpp"

#include <QByteArray>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QtEndian>
#include <QMutexLocker>
#include <QString>
#include <QTextStream>
#include <QVector>

#include "Detector/FortranRuntimeGuard.hpp"
#include "Detector/FtxApStorico.hpp"
#include "Detector/FtxSyncShare.hpp"
#include "Modulator/FtxMessageEncoder.hpp"
#include "Modulator/FtxWaveformGenerator.hpp"

extern "C"
{
  void ftx_ft8_async_decode_stage4_c (short const* iwave, int* nqsoprogress, int* nfqso, int* nftx,
                                      int* nutc, int* nfa, int* nfb, int* nzhsym, int* ndepth,
                                      float* emedelay, int* ncontest, int* nagain,
                                      int* lft8apon, int* ltry_a8, int* lapcqonly, int* napwid,
                                      char const* mycall, char const* hiscall,
                                      char const* hisgrid, int* ldiskdat, float* syncs, int* snrs,
                                      float* dts, float* freqs, int* naps, float* quals,
                                      signed char* bits77, char* decodeds, int* nout);
  void ftx_ft8_stage4_reset_c ();
  float ftx_ft8_report_snr_c (float const* audio, int samples, float f0, float start,
                              int const* tones, float legacy);
  void ftx_ft8_stage4_set_cancel_c (int cancel);
  void ftx_ft8_stage4_set_deadline_ms_c (long long deadline_ms);
  void ftx_ft8_stage4_set_ldpc_osd_c (int maxosd, int norder);
  void ftx_ft8_stage4_set_supplemental_c (int supplemental);
  void ftx_ft8_stage4_set_ldpc_max_iter_c (int max_iter);
  void ftx_ft8_downsample_c (float const* dd, int* newdat, float f0, fftwf_complex* c1);
  void ftx_ft8_a7_search_initial_c (std::complex<float> const* cd0, int np2, float fs2,
                                    float xdt_in, int* ibest_out, float* delfbest_out);
  void ftx_ft8_a7_refine_search_c (std::complex<float> const* cd0, int np2, float fs2,
                                   int ibest_in, int* ibest_out, float* sync_out,
                                   float* xdt_out);
  void ftx_ft8_bitmetrics_scaled_c (std::complex<float> const* cd0, int np2, int ibest,
                                    int imetric, float scale, float* s8_out, int* nsync_out,
                                    float* llra, float* llrb, float* llrc, float* llrd,
                                    float* llre);
  void ftx_ft8_bitmetrics_deep_c (std::complex<float> const* cd0, int np2, int ibest,
                                  int imetric, float scale, float* s8_out, int* nsync_out,
                                  float* llra, float* llrb, float* llrc, float* llrd,
                                  float* llre);
  void ftx_prepare_ft8_ap_c (char const mycall[12], char const hiscall[12], int ncontest,
                             int* apsym, int* aph10);
  int ftx_ft8_prepare_decode_pass_c (int ipass, int nQSOProgress, int lapcqonly,
                                     int ncontest, int nfqso, int nftx, float f1,
                                     int napwid, int const* apsym, int const* aph10,
                                     float const* llra, float const* llrb, float const* llrc,
                                     float const* llrd, float const* llre, float* llrz,
                                     int* apmask, int* iaptype_out);
  void ftx_sync8_search_stage4_c (float const* dd, int npts, float nfa, float nfb,
                                  float syncmin, float nfqso, int maxcand, int ipass,
                                  int candidate_thin,
                                  float* candidate, int* ncand, float* sbase);
  void ftx_ft8_decode_candidate_stage4_c (
      float* dd0, int* newdat, int* nQSOProgress, int* nfqso, int* nftx, int* ndepth,
      int* nzhsym, int* lapon, int* lapcqonly, int* napwid, int* lsubtract,
      int* nagain, int* ncontest, int* imetric, char const* mycall12,
      char const* hiscall12, float const* candidate_values, float const* sbase,
      int* sbase_size, int const* apsym, int const* aph10, float* sync, float* f1,
      float* xdt, float* xbase, int* nharderrors, float* dmin, int* nbadcrc,
      int* ipass, int* iaptype, char* msg37, float* xsnr, int* itone,
      signed char* message77_out);
  int ftx_encode174_91_message77_c (signed char const* message77, signed char* codeword_out);
  int ftx_encode_ft8_candidate_c (char const* message37, char* msgsent_out,
                                  int* itone_out, signed char* codeword_out);
  void ftx_decode174_91_c (float const* llr_in, int Keff, int maxosd, int norder,
                           signed char const* apmask_in, signed char* message91_out,
                           signed char* cw_out, int* ntype_out, int* nharderror_out,
                           float* dmin_out);
  void ftx_osd174_91_c (float const* llr_in, int Keff, signed char const* apmask_in,
                        int norder, signed char* message91_out, signed char* cw_out,
                        int* nharderror_out, float* dmin_out);
  int legacy_pack77_unpack77bits_c (signed char const* message77, int received,
                                    char* msg37, int* quirky);
  int ftx_ft8sdvar_c (float const* s8, float srr, int const* itone_in, char const msgd[37],
                      char const mycall[12], int lcq, char msg37_out[37], int itone_out[79]);
  void ftx_ft8a7_measure_candidate_c (float const* s8, int rows, int cols,
                                      int const* itone, signed char const* cw,
                                      float const* llra, float const* llrb,
                                      float const* llrc, float const* llrd,
                                      float* pow_out, float* dmin_out,
                                      int* nharderrors_out);

  void ftx_ft4_decode_c (short const* iwave, int* nqsoprogress, int* nfqso, int* nfa, int* nfb,
                         int* ndepth, int* lapcqonly, int* ncontest,
                         char const* mycall, char const* hiscall,
                         float syncs[], int snrs[], float dts[], float freqs[],
                         int naps[], float quals[], signed char bits77[],
                         char decodeds[], int* nout,
                         size_t, size_t, size_t);

  void ft2_async_decode_ (short iwave[], int* nqsoprogress, int* nfqso, int* nfa, int* nfb,
                          int* ndepth, int* ncontest, char mycall[], char hiscall[],
                          int snrs[], float dts[], float freqs[], int naps[], float quals[],
                          signed char bits77[], char decodeds[], int* nout,
                          size_t, size_t, size_t);
  void ftx_ft2_stage7_clravg_c ();
  void ftx_ft2_set_async_ib_range_c (int lo, int hi);
  int ftx_ft2_costas_peak_c (std::complex<float> const*, int, int, int);
  void ftx_sync2d_c (std::complex<float> const*, int, int, std::complex<float> const*, int, float*);
  void ftx_sync2d_scan_c (std::complex<float> const*, int, int, int, int,
                          std::complex<float> const*, int, float*, int*);
  int ftx_ft2_remove_carrier_c (float*, int);
  int ftx_ft2_clean_carriers_c (float*, int);
  void superldpc_set_ft8_mode_c (int);
  void superldpc_set_ft2_max_hard_c (int);
  void superldpc_decode174_91_batch_c (int, float const*, signed char const*, int, int, int,
                                      signed char*, signed char*, int*, int*, float*);
  bool ftx_ft2_adaptive_carrier_c (float const*, float const*, float*);
  void ftx_ft2_phase_marginal_c (float const*, float const*, float, float*);
  void ftx_ft2_bicm_c (float const*, float const*, float*);
  void ftx_ft2_drift_llr_c (float const*, float const*, float*);
  void ftx_ft2_timing_llr_c (float const*, float const*, float, float*);
  void ftx_ft2_local_noise_llr_c (float const*, float const*, float*);
  void ftx_ft2_phase_accum_c (std::complex<float> const*, float const*, int, float*, float*);
  void ftx_ft2_phase_weights_c (std::complex<float> const*, float const*, int, float*, float*, float*, float*);
  void ftx_ft2_aligned_accum_c (std::complex<float> const*, float const*, int, float*, float*);
  void ftx_ft2_joint_scores_c (std::complex<float> const*, float const*, int, float*, float*, float*, float*, float*, float*);
  void ftx_ft2_set_accumulo_enabled_c (int on);
  int ftx_ft2_accumulo_successi_c ();
}

namespace
{
  constexpr int kSampleRate = 12000;
  constexpr int kMaxLines = 200;
  constexpr int kBitsPerMessage = 77;
  constexpr int kDecodedChars = 37;
  constexpr float kCarrierHz = 1500.0f;

  enum class Mode
  {
    Ft8,
    Ft4,
    Ft2
  };

  struct ModeConfig
  {
    Mode mode;
    char const* name;
    int frameSamples;
    int nsps;
    int offsetSamples;
    int searchLowHz;
    int searchHighHz;
    unsigned seed;
  };

  struct DecodeRow
  {
    QString text;
    int snr {};
    float dt {};
    float freq {};
  };

  QByteArray to_fortran_field (QByteArray value, int width)
  {
    value = value.left (width);
    if (value.size () < width)
      {
        value.append (QByteArray (width - value.size (), ' '));
      }
    return value;
  }

  QByteArray trim_fortran_field (char const* data, int width)
  {
    QByteArray field {data, width};
    while (!field.isEmpty () && (field.back () == ' ' || field.back () == '\0'))
      {
        field.chop (1);
      }
    return field;
  }

  QString canonical (QString const& value)
  {
    return value.simplified ().toUpper ();
  }

  QVector<float> make_wave (Mode mode, QString const& message, int nsps, float carrier)
  {
    decodium::txmsg::EncodedMessage encoded;
    switch (mode)
      {
      case Mode::Ft8:
        encoded = decodium::txmsg::encodeFt8 (message);
        break;
      case Mode::Ft4:
        encoded = decodium::txmsg::encodeFt4 (message);
        break;
      case Mode::Ft2:
        encoded = decodium::txmsg::encodeFt2 (message);
        break;
      }
    if (!encoded.ok || encoded.tones.isEmpty ())
      {
        return {};
      }

    switch (mode)
      {
      case Mode::Ft8:
        return decodium::txwave::generateFt8Wave (encoded.tones.constData (), encoded.tones.size (),
                                                  nsps, 2.0f, static_cast<float> (kSampleRate),
                                                  carrier);
      case Mode::Ft4:
        return decodium::txwave::generateFt4Wave (encoded.tones.constData (), encoded.tones.size (),
                                                  nsps, static_cast<float> (kSampleRate),
                                                  carrier);
      case Mode::Ft2:
        if (qEnvironmentVariableIsSet ("DECODIUM_FT2_TRACE_BITS") && encoded.tones.size () == 103)
          {
            QByteArray bits;
            for (int s = 0; s < 103; ++s)
              if (s % 33 >= 4)
                {
                  int const tone = encoded.tones[s];
                  int const label = tone ^ (tone >> 1);
                  bits.append (char ('0' + (label >> 1)));
                  bits.append (char ('0' + (label & 1)));
                }
            std::fprintf (stderr, "FT2TX %s\n", bits.constData ());
          }
        return decodium::txwave::generateFt2Wave (encoded.tones.constData (), encoded.tones.size (),
                                                  nsps, static_cast<float> (kSampleRate),
                                                  carrier);
      }
    return {};
  }

  // Diagnostic only. Integrate the four tones directly at the generator
  // boundaries. The generator starts with sin(0) and one ramp symbol.
  // At 1500 Hz each 24 ms symbol advances by exactly 36 carrier cycles.
  bool ft2_oracle (std::vector<short> const& pcm, ModeConfig const& cfg,
                   QString const& message, float snr, QTextStream& out)
  {
    constexpr int n = 288;
    if (cfg.nsps != n || kCarrierHz != 1500 || kSampleRate != 12000
        || qEnvironmentVariableIntValue ("FT2_BENCH_OFFSET_HZ")
        || qEnvironmentVariableIntValue ("FT2_BENCH_OFFSET_MS")
        || qgetenv ("FT2_BENCH_INTRA_DRIFT_HZ").toFloat () != 0.f
        || qEnvironmentVariableIntValue ("FT2_BENCH_NOISE_ONLY")
        || cfg.offsetSamples + 104*n > int (pcm.size ())) return false;
    auto const tx = decodium::txmsg::encodeFt2 (message);
    if (!tx.ok || tx.tones.size () != 103) return false;
    using C = std::complex<float>;
    static auto const basis = [] {
      std::array<C, 4*288> table {};
      for (int label = 0; label < 4; ++label)
        for (int i = 0; i < 288; ++i)
          {
            double const a = 6.283185307179586 * (36 + (label ^ (label >> 1))) * i / 288;
            table[label*288+i] = C (float (std::sin (a)), float (std::cos (a)));
          }
      return table;
    } ();
    std::array<C, 412> iq {};
    C pilot {};
    for (int s = 0; s < 103; ++s)
      {
        for (int k = 0; k < 4; ++k)
          for (int i = 0; i < n; ++i)
            iq[4*s+k] += float (pcm[cfg.offsetSamples + (s+1)*n+i]) * basis[k*n+i];
        if (s % 33 < 4)
          {
            int const tone = tx.tones[s]; // public Costas symbols only
            pilot += iq[4*s+(tone ^ (tone >> 1))];
          }
      }
    std::array<float, 348> llr {};
    std::array<float, 174> neutral {};
    float const gain = std::sqrt (5000.f / kSampleRate) * std::pow (10.f, snr / 20.f) / 100.f;
    for (int lane = 0; lane < 2; ++lane)
      {
        C const rot = lane == 0 ? std::polar (1.f, -std::arg (pilot)) : C (1, 0);
        std::array<float, 412> scores {};
        for (int i = 0; i < 412; ++i) scores[i] = gain * (iq[i] * rot).real ();
        ftx_ft2_bicm_c (scores.data (), neutral.data (), llr.data () + 174*lane);
      }
    std::array<signed char, 348> mask {}, cw {};
    std::array<signed char, 182> msg {};
    int type[2] {}, errors[2] {};
    float distance[2] {};
    superldpc_set_ft8_mode_c (0);
    // Isolate the last hard-error filter on the diagnostic lanes only.
    // These words never enter the receiver or its hit counters.
    superldpc_set_ft2_max_hard_c (174);
    superldpc_decode174_91_batch_c (2, llr.data (), mask.data (), 91, 3, 3,
                                   msg.data (), cw.data (), type, errors, distance);
    superldpc_set_ft2_max_hard_c (0);
    out << "oracle phase_deg=" << std::arg (pilot)*57.29578f;
    for (int lane = 0; lane < 2; ++lane)
      {
        int raw = 0, wrong = 0;
        for (int j = 0; j < 174; ++j)
          {
            int const tone = tx.tones[j/2 + 4*(1+j/58)];
            int const bit = ((tone ^ (tone >> 1)) >> (1-j%2)) & 1;
            raw += (llr[174*lane+j] >= 0) != bit;
            wrong += cw[174*lane+j] != bit;
          }
        out << (lane ? " known=" : " pilot=") << (errors[lane] < 0 ? 0 : wrong ? -1 : 1)
            << " raw=" << raw << " hard=" << errors[lane];
      }
    out << "\n";
    return true;
  }

  float target_snr_db ()
  {
    QByteArray const raw = qgetenv ("DECODIUM_WEAK_TEST_SNR");
    if (raw.isEmpty ())
      {
        return -15.0f;
      }
    bool ok = false;
    float const value = raw.toFloat (&ok);
    return ok ? value : -15.0f;
  }

  // FT2 level, when it has to differ from the common one. At -15 dB the FT2
  // decoder is on its threshold (one synthetic trial in three to five
  // decodes); at -14 dB it decodes every time.
  float target_ft2_snr_db (float common)
  {
    QByteArray const raw = qgetenv ("DECODIUM_WEAK_TEST_FT2_SNR");
    if (raw.isEmpty ())
      {
        return common;
      }
    bool ok = false;
    float const value = raw.toFloat (&ok);
    return ok ? value : common;
  }

  int target_trials ()
  {
    QByteArray const raw = qgetenv ("DECODIUM_WEAK_TEST_TRIALS");
    if (raw.isEmpty ())
      {
        return 1;
      }
    bool ok = false;
    int const value = raw.toInt (&ok);
    return ok ? std::max (1, value) : 1;
  }

  bool accept_decode_miss ()
  {
    QByteArray const raw = qgetenv ("DECODIUM_WEAK_TEST_ACCEPT_MISS").trimmed ().toLower ();
    return raw == "1" || raw == "true" || raw == "yes";
  }

  QString target_message ()
  {
    QString const raw = QString::fromLocal8Bit (qgetenv ("DECODIUM_WEAK_TEST_MESSAGE")).trimmed ();
    return raw.isEmpty () ? QStringLiteral ("CQ K1ABC FN42") : raw;
  }

  bool mode_enabled (Mode mode)
  {
    QByteArray const raw = qgetenv ("DECODIUM_WEAK_TEST_MODE").trimmed ().toUpper ();
    if (raw.isEmpty () || raw == "ALL")
      {
        return true;
      }
    switch (mode)
      {
      case Mode::Ft8:
        return raw == "FT8";
      case Mode::Ft4:
        return raw == "FT4";
      case Mode::Ft2:
        return raw == "FT2";
      }
    return true;
  }

  long long deadline_ms_from_now (int ms)
  {
    // The sanitizer build is many times slower.
    ms *= std::max (1, qEnvironmentVariableIntValue ("DECODIUM_TEST_TIME_SCALE"));
    using namespace std::chrono;
    return duration_cast<milliseconds> (steady_clock::now ().time_since_epoch ()).count () + ms;
  }

  bool ft2_interference ()
  {
    return qEnvironmentVariableIntValue ("DECODIUM_WEAK_TEST_BENCH") == 1
        && qEnvironmentVariableIsSet ("FT2_BENCH_INTERFERER_HZ")
        && !qEnvironmentVariableIntValue ("FT2_BENCH_NOISE_ONLY");
  }

// Gaussian noise. The standard library may draw its own in any way, and then a seed names
// different noise on every system: this is the one of libstdc++, where the seeds were chosen.
class SameNoise
{
public:
  float operator() (std::mt19937& rng)
  {
    if (m_ready) { m_ready = false; return m_saved; }
    auto const uniform = [&rng] { return std::min (static_cast<float> (rng ()) / 4294967296.f, 0x1.fffffep-1f); };
    float x, y, r2;
    do
      {
        x = 2.f * uniform () - 1.f;
        y = 2.f * uniform () - 1.f;
        r2 = x * x + y * y;
      }
    while (r2 > 1.f || r2 == 0.f);
    float const scale = std::sqrt (-2.f * std::log (r2) / r2);
    m_saved = x * scale;
    m_ready = true;
    return y * scale;
  }

private:
  float m_saved {};
  bool m_ready {};
};

  std::vector<short> synthesize_weak_frame (ModeConfig const& config, QString const& message,
                                            float snrDb, int trial, bool silent = false, int driftSteps = 0)
  {
    bool const drift = config.mode == Mode::Ft2
        && qEnvironmentVariableIntValue ("DECODIUM_WEAK_TEST_BENCH") == 1
        && qEnvironmentVariableIntValue ("FT2_BENCH_DRIFT") == 1;
    int const step = drift ? driftSteps : 0;
    int offsetHz = 0;
    if (qEnvironmentVariableIntValue ("DECODIUM_WEAK_TEST_BENCH") == 1)
      {
        if (config.mode == Mode::Ft2) offsetHz = qEnvironmentVariableIntValue ("FT2_BENCH_OFFSET_HZ");
        if (config.mode == Mode::Ft4) offsetHz = qEnvironmentVariableIntValue ("FT4_BENCH_OFFSET_HZ");
      }
    QVector<float> wave = make_wave (config.mode, message, config.nsps, kCarrierHz + step + offsetHz);
    if (config.mode == Mode::Ft2 && qEnvironmentVariableIntValue ("DECODIUM_WEAK_TEST_BENCH") == 1)
      {
        ft2test::apply_linear_drift (wave, qgetenv ("FT2_BENCH_INTRA_DRIFT_HZ").toFloat (), kSampleRate);
        ft2test::apply_fade (wave, qgetenv ("FT2_BENCH_FADE_DB").toFloat (), trial);
      }
    QVector<float> interferer;
    bool const qrm = config.mode == Mode::Ft2 && ft2_interference ();
    int const delay = (qrm || config.mode == Mode::Ft8)
        ? std::clamp (qEnvironmentVariableIntValue (qrm ? "FT2_BENCH_INTERFERER_MS"
                                                        : "DECODIUM_FT8_TEST_INTERFERER_MS"),
                      -500, 500) * (kSampleRate / 1000) : 0;
    if (qrm)
      {
        interferer = make_wave (config.mode, QStringLiteral ("CQ W9XYZ EN50"), config.nsps,
                                kCarrierHz + qgetenv ("FT2_BENCH_INTERFERER_HZ").toFloat ());
        if (interferer.isEmpty ()) return {};
        ft2test::apply_linear_drift (interferer, qgetenv ("FT2_BENCH_INTERFERER_DRIFT_HZ").toFloat (), kSampleRate,
            qgetenv ("FT2_BENCH_INTERFERER_PHASE_DEG").toFloat () * 0.01745329252f);
        ft2test::apply_fade (interferer, qgetenv ("FT2_BENCH_INTERFERER_FADE_DB").toFloat (), trial + 3);
      }
    if (config.mode == Mode::Ft8 && qEnvironmentVariableIsSet ("DECODIUM_FT8_TEST_INTERFERER_HZ"))
      interferer = make_wave (config.mode, QStringLiteral ("CQ W9XYZ EN50"), config.nsps,
                              kCarrierHz + qgetenv ("DECODIUM_FT8_TEST_INTERFERER_HZ").toFloat ());
    if (wave.isEmpty ())
      {
        return {};
      }

    std::vector<short> pcm (static_cast<size_t> (config.frameSamples), 0);
    float const bandwidthRatio = 2500.0f / (static_cast<float> (kSampleRate) / 2.0f);
    bool const noiseOnly = (config.mode == Mode::Ft4 && qEnvironmentVariableIntValue ("FT4_BENCH_NOISE_ONLY") == 1)
        || (config.mode == Mode::Ft8 && qEnvironmentVariableIsSet ("DECODIUM_FT8_TEST_NOISE_ONLY")) || (config.mode == Mode::Ft2
        && qEnvironmentVariableIntValue ("DECODIUM_WEAK_TEST_BENCH") == 1
        && qEnvironmentVariableIntValue ("FT2_BENCH_NOISE_ONLY") == 1);
    float const signalScale = (silent || noiseOnly) ? 0.0f : std::sqrt (2.0f * bandwidthRatio)
        * std::pow (10.0f, 0.05f * snrDb);
    unsigned const seedOffset = config.mode == Mode::Ft2
        && qEnvironmentVariableIntValue ("DECODIUM_WEAK_TEST_BENCH") == 1
        ? qEnvironmentVariableIntValue ("FT2_BENCH_SEED_OFFSET") : (config.mode == Mode::Ft8 ? qEnvironmentVariableIntValue ("DECODIUM_FT8_TEST_SEED_OFFSET") : qEnvironmentVariableIntValue ("FT4_BENCH_SEED_OFFSET"));
    std::mt19937 rng {config.seed + (static_cast<unsigned> (trial) + seedOffset) * 2654435761u};
    SameNoise noise;
    // Shift the waveform independently of the carrier and the noise seed.
    int const timingMs = config.mode == Mode::Ft2 && qEnvironmentVariableIntValue ("DECODIUM_WEAK_TEST_BENCH") == 1
        ? std::clamp (qEnvironmentVariableIntValue ("FT2_BENCH_OFFSET_MS"), -500, 500) : 0;
    int const startSample = config.offsetSamples + (step + timingMs) * (kSampleRate / 1000);
    // Alternate noise power over 250 ms, preserving unit mean variance
    // over a full period. Move bursts relative to the symbols each trial.
    bool const variableNoise = config.mode == Mode::Ft2
        && qEnvironmentVariableIntValue ("DECODIUM_WEAK_TEST_BENCH") == 1
        && qEnvironmentVariableIntValue ("FT2_BENCH_VARIABLE_NOISE") == 1;
    constexpr int period = kSampleRate / 4;
    int const phase = int (((trial + seedOffset) * 997u) % period);

    int const otherSnr = qEnvironmentVariableIntValue (qrm ? "FT2_BENCH_INTERFERER_SNR"
                                                          : "DECODIUM_FT8_TEST_INTERFERER_SNR");
    float const interfererScale = std::sqrt (2.0f * bandwidthRatio) * std::pow (10.0f, 0.05f * otherSnr);

    for (int i = 0; i < config.frameSamples; ++i)
      {
        float signal = 0.0f;
        int const waveIndex = i - startSample;
        if (waveIndex >= 0 && waveIndex < wave.size ())
          {
            signal = wave[waveIndex];
          }
        float const scale = !variableNoise ? 1.f :
            ((i + phase) % period < period/4 ? std::sqrt (2.5f) : std::sqrt (0.5f));
        int const j = waveIndex - delay;
        float const other = j >= 0 && j < interferer.size () ? interferer[j] : 0.0f;
        float const sample = 100.0f * (signalScale * signal + interfererScale * other + scale * noise (rng));
        float const clipped = std::max (-32767.0f, std::min (32767.0f, sample));
        pcm[static_cast<size_t> (i)] = static_cast<short> (std::lround (clipped));
      }
    return pcm;
  }

  QList<DecodeRow> decode_ft8 (std::vector<short> const& samples, int nutcValue = 0,
                               bool resetBefore = true, bool resetAfter = true, int nzhsym = 50,
                               int depth = 4)
  {
    std::array<int, kMaxLines> snrs {};
    std::array<float, kMaxLines> syncs {};
    std::array<float, kMaxLines> dts {};
    std::array<float, kMaxLines> freqs {};
    std::array<int, kMaxLines> naps {};
    std::array<float, kMaxLines> quals {};
    std::array<signed char, kMaxLines * kBitsPerMessage> bits77 {};
    std::array<char, kMaxLines * kDecodedChars> decodeds {};

    QByteArray mycall = to_fortran_field ("K1ABC", 12);
    QByteArray hiscall = to_fortran_field ("", 12);
    QByteArray hisgrid = to_fortran_field ("", 6);

    if (!qgetenv ("DECODIUM_WEAK_TEST_DEBUG").isEmpty ())
      {
        ftx_ft8_stage4_set_supplemental_c (1);
        ftx_ft8_stage4_set_ldpc_osd_c (3, 4);
        ftx_ft8_stage4_set_ldpc_max_iter_c (50);
        auto const encoded = decodium::txmsg::encodeFt8 (QStringLiteral ("CQ K1ABC FN42"));
        std::array<signed char, 77> true_message {};
        std::array<signed char, 174> true_codeword {};
        if (encoded.ok && encoded.msgbits.size () >= 77)
          {
            for (int i = 0; i < 77; ++i)
              {
                true_message[static_cast<size_t> (i)] =
                    encoded.msgbits.at (i) != 0 ? static_cast<signed char> (1)
                                                : static_cast<signed char> (0);
              }
            ftx_encode174_91_message77_c (true_message.data (), true_codeword.data ());
          }
        auto dump_decode_pass = [&true_codeword] (char const* label, float const* llr,
                                                  signed char const* apmask) {
          if (!llr || !apmask)
            {
              return;
            }
          int true_hard = 0;
          float true_distance = 0.0f;
          for (int i = 0; i < 174; ++i)
            {
              int const hard = llr[i] >= 0.0f ? 1 : 0;
              if (hard != true_codeword[static_cast<size_t> (i)])
                {
                  ++true_hard;
                  true_distance += std::fabs (llr[i]);
                }
            }
          std::cerr << "    llr " << label << " trueHard=" << true_hard
                    << " trueDist=" << true_distance << '\n';
          {
            std::array<signed char, 91> message91 {};
            std::array<signed char, 174> cw {};
            int nhard = -1;
            float dmin = 0.0f;
            ftx_osd174_91_c (llr, 91, apmask, 4, message91.data (), cw.data (), &nhard, &dmin);
            std::array<char, kDecodedChars> msg {};
            int quirky = 0;
            int unpack = legacy_pack77_unpack77bits_c (message91.data (), 1, msg.data (), &quirky);
            std::cerr << "      osd-best nhard=" << nhard
                      << " dmin=" << dmin
                      << " unpack=" << unpack
                      << " quirky=" << quirky
                      << " text=\"" << trim_fortran_field (msg.data (), kDecodedChars).constData ()
                      << "\"\n";
          }
          for (int order : {2, 3, 4})
            {
              std::array<signed char, 91> message91 {};
              std::array<signed char, 174> cw {};
              int ntype = 0;
              int nhard = -1;
              float dmin = 0.0f;
              ftx_decode174_91_c (llr, 91, 3, order, apmask, message91.data (), cw.data (),
                                  &ntype, &nhard, &dmin);
              int cw_true_hard = 0;
              for (int i = 0; i < 174; ++i)
                {
                  if (cw[static_cast<size_t> (i)] != true_codeword[static_cast<size_t> (i)])
                    {
                      ++cw_true_hard;
                    }
                }
              std::cerr << "      decode order=" << order
                        << " ntype=" << ntype
                        << " nhard=" << nhard
                        << " dmin=" << dmin
                        << " cwDiff=" << cw_true_hard << '\n';
            }
        };
        std::array<float, 180000> dd {};
        for (size_t i = 0; i < std::min (dd.size (), samples.size ()); ++i)
          {
            dd[i] = static_cast<float> (samples[i]);
          }
        std::array<int, 58> apsym {};
        std::array<int, 10> aph10 {};
        ftx_prepare_ft8_ap_c (mycall.constData (), hiscall.constData (), 0, apsym.data (), aph10.data ());
        for (int pass = 1; pass <= 4; ++pass)
          {
            auto pass_dd = dd;
            if (pass == 4)
              {
                auto original = pass_dd;
                for (size_t i = 0; i + 1 < pass_dd.size (); ++i)
                  {
                    pass_dd[i] = 0.5f * (original[i] + original[i + 1]);
                  }
              }
            std::array<float, 4 * 460> candidates {};
            std::array<float, 1920> sbase {};
            int ncand = 0;
            float const syncmin = pass >= 4 ? 0.6688f : (pass >= 3 ? 0.88f : 1.0f);
            ftx_sync8_search_stage4_c (pass_dd.data (), static_cast<int> (pass_dd.size ()),
                                       1450.0f,
                                       1550.0f,
                                       syncmin, kCarrierHz, 460, pass, 100,
                                       candidates.data (), &ncand, sbase.data ());
            std::cerr << "FT8 debug pass=" << pass << " ncand=" << ncand
                      << " syncmin=" << syncmin << '\n';
            int printed = 0;
            for (int i = 0; i < ncand && printed < 8; ++i)
              {
                float const freq = candidates[static_cast<size_t> (i * 4 + 0)];
                if (std::fabs (freq - kCarrierHz) > 60.0f && i > 16)
                  {
                    continue;
                  }
                std::cerr << "  cand " << i
                          << " f=" << freq
                          << " dt=" << candidates[static_cast<size_t> (i * 4 + 1)]
                          << " sync=" << candidates[static_cast<size_t> (i * 4 + 2)]
                          << " cq=" << candidates[static_cast<size_t> (i * 4 + 3)]
                          << '\n';
                if (std::fabs (freq - kCarrierHz) <= 20.0f)
                  {
                    int newdat = 1;
                    int nqsoprogress = 0;
                    int nfqso = 1500;
                    int nftx = 1500;
                    int ndepth = 4;
                    int nzhsym = 50;
                    int lapon = 1;
                    int lapcqonly = 1;
                    int napwid = 50;
                    int lsubtract = 1;
                    int nagain = 0;
                    int ncontest = 0;
                    int imetric = pass == 1 ? 1 : 2;
                    int sbase_size = static_cast<int> (sbase.size ());
                    float sync = 0.0f;
                    float f1 = 0.0f;
                    float xdt = 0.0f;
                    float xbase = 0.0f;
                    int nhard = -1;
                    float dmin = 0.0f;
                    int nbadcrc = 1;
                    int ipass = 0;
                    int iaptype = 0;
                    std::array<char, kDecodedChars> msg {};
                    float xsnr = 0.0f;
                    std::array<int, 79> itone {};
                    std::array<signed char, kBitsPerMessage> bits {};
                    ftx_ft8_decode_candidate_stage4_c (
                        pass_dd.data (), &newdat, &nqsoprogress, &nfqso, &nftx,
                        &ndepth, &nzhsym, &lapon, &lapcqonly, &napwid,
                        &lsubtract, &nagain, &ncontest, &imetric,
                        mycall.constData (), hiscall.constData (),
                        candidates.data () + i * 4, sbase.data (), &sbase_size,
                        apsym.data (), aph10.data (), &sync, &f1, &xdt, &xbase,
                        &nhard, &dmin, &nbadcrc, &ipass, &iaptype, msg.data (),
                        &xsnr, itone.data (), bits.data ());
                    std::cerr << "    decode nbadcrc=" << nbadcrc
                              << " nhard=" << nhard
                              << " dmin=" << dmin
                              << " ipass=" << ipass
                              << " iap=" << iaptype
                              << " xsnr=" << xsnr
                              << " text=\"" << trim_fortran_field (msg.data (), kDecodedChars).constData ()
                              << "\"\n";
                    if (printed == 0)
                      {
                        std::array<std::complex<float>, 3200> cd0 {};
                        int direct_newdat = 1;
                        float f1 = freq;
                        float xdt0 = candidates[static_cast<size_t> (i * 4 + 1)];
                        ftx_ft8_downsample_c (pass_dd.data (), &direct_newdat, f1,
                                              reinterpret_cast<fftwf_complex*> (cd0.data ()));
                        int ibest = 0;
                        float delfbest = 0.0f;
                        ftx_ft8_a7_search_initial_c (cd0.data (), 2812, 200.0f, xdt0,
                                                     &ibest, &delfbest);
                        f1 += delfbest;
                        int direct_second_newdat = 0;
                        ftx_ft8_downsample_c (pass_dd.data (), &direct_second_newdat, f1,
                                              reinterpret_cast<fftwf_complex*> (cd0.data ()));
                        float sync2 = 0.0f;
                        ftx_ft8_a7_refine_search_c (cd0.data (), 2812, 200.0f, ibest,
                                                    &ibest, &sync2, &xdt0);
                        std::array<float, 8 * 79> s8 {};
                        std::array<float, 174> llra {};
                        std::array<float, 174> llrb {};
                        std::array<float, 174> llrc {};
                        std::array<float, 174> llrd {};
                        std::array<float, 174> llre {};
                        int direct_nsync = 0;
                        ftx_ft8_bitmetrics_deep_c (cd0.data (), 2812, ibest, imetric, 2.83f,
                                                   s8.data (), &direct_nsync, llra.data (),
                                                   llrb.data (), llrc.data (), llrd.data (),
                                                   llre.data ());
                        std::array<int, 79> expected_tones {};
                        if (encoded.ok && encoded.tones.size () >= 79)
                          {
                            for (int tone_index = 0; tone_index < 79; ++tone_index)
                              {
                                expected_tones[static_cast<size_t> (tone_index)] =
                                    encoded.tones.at (tone_index);
                              }
                            QByteArray msgd = to_fortran_field ("CQ K1ABC FN42", kDecodedChars);
                            std::array<char, kDecodedChars> sd_msg {};
                            std::array<int, 79> sd_tones {};
                            std::array<char, kDecodedChars> expected_msgsent {};
                            std::array<signed char, 174> expected_codeword {};
                            ftx_encode_ft8_candidate_c (msgd.constData (), expected_msgsent.data (),
                                                        expected_tones.data (),
                                                        expected_codeword.data ());
                            int const sd_ok = ftx_ft8sdvar_c (s8.data (), 0.0f, expected_tones.data (),
                                                              msgd.constData (), mycall.constData (),
                                                              1, sd_msg.data (), sd_tones.data ());
                            std::cerr << "    ft8sdvar-known ok=" << sd_ok
                                      << " text=\"" << trim_fortran_field (sd_msg.data (), kDecodedChars).constData ()
                                      << "\"\n";
                            float expected_pow = 0.0f;
                            float expected_dmin = 0.0f;
                            int expected_nhard = -1;
                            ftx_ft8a7_measure_candidate_c (s8.data (), 8, 79, expected_tones.data (),
                                                           expected_codeword.data (), llra.data (),
                                                           llrb.data (), llrc.data (), llrd.data (),
                                                           &expected_pow, &expected_dmin,
                                                           &expected_nhard);
                            std::cerr << "    expected metric pow=" << expected_pow
                                      << " dmin=" << expected_dmin
                                      << " nhard=" << expected_nhard << '\n';
                          }
                        std::array<signed char, 174> zero_mask {};
                        dump_decode_pass ("llra", llra.data (), zero_mask.data ());
                        dump_decode_pass ("llrb", llrb.data (), zero_mask.data ());
                        dump_decode_pass ("llrc", llrc.data (), zero_mask.data ());
                        dump_decode_pass ("llrd", llrd.data (), zero_mask.data ());
                        dump_decode_pass ("llre", llre.data (), zero_mask.data ());
                        for (int ap_pass = 6; ap_pass <= 7; ++ap_pass)
                          {
                            std::array<float, 174> llrz {};
                            std::array<int, 174> apmask_int {};
                            std::array<signed char, 174> apmask {};
                            int ap_iap = 0;
                            if (ftx_ft8_prepare_decode_pass_c (
                                    ap_pass, 0, 1, 0, 1500, 1500, f1, 50, apsym.data (),
                                    aph10.data (), llra.data (), llrb.data (), llrc.data (),
                                    llrd.data (), llre.data (), llrz.data (), apmask_int.data (),
                                    &ap_iap) != 0)
                              {
                                std::transform (apmask_int.begin (), apmask_int.end (),
                                                apmask.begin (), [] (int value) {
                                                  return static_cast<signed char> (value != 0);
                                                });
                                std::string label = "ap" + std::to_string (ap_pass);
                                dump_decode_pass (label.c_str (), llrz.data (), apmask.data ());
                              }
                          }
                      }
                  }
                ++printed;
              }
          }
      }

    if (resetBefore)
      {
        ftx_ft8_stage4_reset_c ();
      }
    ftx_ft8_stage4_set_cancel_c (0);
    ftx_ft8_stage4_set_deadline_ms_c (deadline_ms_from_now (15000));
    ftx_ft8_stage4_set_ldpc_max_iter_c (50);
    ftx_ft8_stage4_set_supplemental_c (1);
    ftx_ft8_stage4_set_ldpc_osd_c (3, 4);
    QList<DecodeRow> rows;
    auto invoke = [&] (int nzhsymValue) {
      int nqsoprogress = 0;
      int nfqso = 1500;
      int nftx = 1500;
      int nutc = nutcValue;
      int nfa = 1450;
      int nfb = 1550;
      int nzhsym = nzhsymValue;
      int ndepth = depth;
      float emedelay = 0.0f;
      int ncontest = 0;
      int nagain = 0;
      int lft8apon = qEnvironmentVariableIsSet ("DECODIUM_FT8_TEST_BLIND") ? 0 : 1;
      int ltry_a8 = nzhsymValue == 50 ? 1 : 0;
      int lapcqonly = 1;
      int napwid = 50;
      int ldiskdat = 1;
      int nout = 0;
      std::fill (snrs.begin (), snrs.end (), 0);
      std::fill (syncs.begin (), syncs.end (), 0.0f);
      std::fill (dts.begin (), dts.end (), 0.0f);
      std::fill (freqs.begin (), freqs.end (), 0.0f);
      std::fill (naps.begin (), naps.end (), 0);
      std::fill (quals.begin (), quals.end (), 0.0f);
      std::fill (bits77.begin (), bits77.end (), 0);
      std::fill (decodeds.begin (), decodeds.end (), '\0');
      ftx_ft8_async_decode_stage4_c (samples.data (), &nqsoprogress, &nfqso, &nftx,
                                     &nutc, &nfa, &nfb, &nzhsym, &ndepth, &emedelay,
                                     &ncontest, &nagain, &lft8apon, &ltry_a8, &lapcqonly,
                                     &napwid, mycall.constData (), hiscall.constData (),
                                     hisgrid.constData (), &ldiskdat, syncs.data (),
                                     snrs.data (), dts.data (), freqs.data (), naps.data (),
                                     quals.data (), bits77.data (), decodeds.data (), &nout);
      for (int i = 0; i < std::max (0, nout) && i < kMaxLines; ++i)
        {
          rows.append ({QString::fromLatin1 (trim_fortran_field (decodeds.data () + i * kDecodedChars,
                                                                 kDecodedChars)),
                        snrs[static_cast<size_t> (i)],
                        dts[static_cast<size_t> (i)],
                        freqs[static_cast<size_t> (i)]});
        }
    };
    invoke (nzhsym);
    if (resetAfter)
      {
        ftx_ft8_stage4_set_deadline_ms_c (0);
        ftx_ft8_stage4_set_ldpc_osd_c (-1, 0);
        ftx_ft8_stage4_set_supplemental_c (0);
        ftx_ft8_stage4_set_ldpc_max_iter_c (30);
        ftx_ft8_stage4_reset_c ();
      }

    return rows;
  }

  bool check_ft8_negative_dt (QTextStream& out)
  {
    // Keep the 15 s recording fixed. At DT = -2.4 s its first sample
    // falls 1.9 s into the message, after the entire first Costas block.
    for (int advanceMs : {2400, 2100, 1600})
      {
        int const start = (500 - advanceMs) * (kSampleRate / 1000);
        ModeConfig const config {Mode::Ft8, "FT8", 180000, 1920, start, 1450, 1550, 0x8F2401u};
        QString const message = advanceMs == 2100 ? QStringLiteral ("CQ NI7C DM43")
                                                 : QStringLiteral ("KG9OH NI7C -13");
        auto const pcm = synthesize_weak_frame (config, message, 1.0f, advanceMs);
        if (pcm.empty ()) return false;
        auto const rows = decode_ft8 (pcm, 0, true, true, 50, 1);
        float const dt = -0.001f * advanceMs;
        if (rows.size () != 1 || canonical (rows.front ().text) != message
            || std::abs (rows.front ().dt - dt) > 0.06f
            || std::abs (rows.front ().freq - kCarrierHz) > 1.0f)
          {
            out << "FT8 expected " << message << " at DT " << dt << ", got " << rows.size () << " rows\n";
            for (auto const& row : rows)
              out << row.text << " DT " << row.dt << " Hz " << row.freq << '\n';
            return false;
          }

        if (advanceMs != 2400) continue;
        // A single strong remaining sync block must not earn an attempt
        // outside the old DT range. Inspect candidates before LDPC or AP.
        std::vector<float> audio (pcm.begin (), pcm.end ());
        auto hasPeak = [&] {
          std::array<float, 4 * 460> candidates {};
          std::array<float, 1920> sbase {};
          int count = 0;
          ftx_sync8_search_stage4_c (audio.data (), config.frameSamples, 1450.0f, 1550.0f,
                                     1.8f, 1450.0f, 460, 1, 100,
                                     candidates.data (), &count, sbase.data ());
          for (int i = 0; i < count; ++i)
            if (std::abs (candidates[4 * i] - kCarrierHz) < 2.0f
                && std::abs (candidates[4 * i + 1] - dt) < 0.1f) return true;
          return false;
        };
        if (!hasPeak ())
          {
            out << "FT8 missed both surviving Costas blocks at DT " << dt << '\n';
            return false;
          }
        for (int block : {36, 72})
          {
            std::copy (pcm.begin (), pcm.end (), audio.begin ());
            // Mute the block plus one symbol of margin on either side.
            auto const first = audio.begin () + start + (block - 1) * config.nsps;
            std::fill_n (first, 9 * config.nsps, 0.0f);
            if (hasPeak ())
              {
                out << "FT8 accepted DT " << dt << " without Costas at symbol " << block << '\n';
                return false;
              }
          }
      }
    return true;
  }

  QList<DecodeRow> decode_ft4 (std::vector<short> const& samples, ModeConfig const& config)
  {
    std::array<int, kMaxLines> snrs {};
    std::array<float, kMaxLines> syncs {};
    std::array<float, kMaxLines> dts {};
    std::array<float, kMaxLines> freqs {};
    std::array<int, kMaxLines> naps {};
    std::array<float, kMaxLines> quals {};
    std::array<signed char, kMaxLines * kBitsPerMessage> bits77 {};
    std::array<char, kMaxLines * kDecodedChars> decodeds {};

    int nqsoprogress = 0;
    int nfqso = 1500;
    int nfa = config.searchLowHz;
    int nfb = config.searchHighHz;
    int ndepth = 4;
    int lapcqonly = 0;
    int ncontest = 0;
    int nout = 0;
    QByteArray mycall = to_fortran_field ("K1ABC", 12);
    QByteArray hiscall = to_fortran_field ("", 12);

    ftx_ft4_decode_c (samples.data (), &nqsoprogress, &nfqso, &nfa, &nfb, &ndepth,
                      &lapcqonly, &ncontest, mycall.constData (), hiscall.constData (),
                      syncs.data (), snrs.data (), dts.data (), freqs.data (), naps.data (),
                      quals.data (), bits77.data (), decodeds.data (), &nout,
                      static_cast<size_t> (mycall.size ()),
                      static_cast<size_t> (hiscall.size ()),
                      static_cast<size_t> (kMaxLines * kDecodedChars));

    QList<DecodeRow> rows;
    for (int i = 0; i < std::max (0, nout) && i < kMaxLines; ++i)
      {
        rows.append ({QString::fromLatin1 (trim_fortran_field (decodeds.data () + i * kDecodedChars,
                                                               kDecodedChars)),
                      snrs[static_cast<size_t> (i)],
                      dts[static_cast<size_t> (i)],
                      freqs[static_cast<size_t> (i)]});
      }
    return rows;
  }

  QList<DecodeRow> decode_ft2 (std::vector<short> samples, ModeConfig const& config,
                               int ndepthValue = 4, bool resetBefore = true,
                               bool resetAfter = true)
  {
    std::array<int, kMaxLines> snrs {};
    std::array<float, kMaxLines> dts {};
    std::array<float, kMaxLines> freqs {};
    std::array<int, kMaxLines> naps {};
    std::array<float, kMaxLines> quals {};
    std::array<signed char, kMaxLines * kBitsPerMessage> bits77 {};
    std::array<char, kMaxLines * kDecodedChars> decodeds {};

    int nqsoprogress = 0;
    int nfqso = 1500;
    int nfa = config.searchLowHz;
    int nfb = config.searchHighHz;
    int ndepth = ndepthValue;
    int ncontest = 0;
    int nout = 0;
    QByteArray mycall = to_fortran_field ("K1ABC", 12);
    QByteArray hiscall = to_fortran_field ("", 12);
    if (qEnvironmentVariableIntValue ("DECODIUM_WEAK_TEST_BENCH") == 1)
      {
        if (qEnvironmentVariableIsSet ("FT2_BENCH_MYCALL"))
          mycall = to_fortran_field (qgetenv ("FT2_BENCH_MYCALL"), 12);
        hiscall = to_fortran_field (qgetenv ("FT2_BENCH_DXCALL"), 12);
        nqsoprogress = std::clamp (qEnvironmentVariableIntValue ("FT2_BENCH_PROGRESS"), 0, 5);
      }

    if (resetBefore)
      {
        ftx_ft2_stage7_clravg_c ();
      }
    ft2_async_decode_ (samples.data (), &nqsoprogress, &nfqso, &nfa, &nfb, &ndepth,
                       &ncontest, mycall.data (), hiscall.data (), snrs.data (),
                       dts.data (), freqs.data (), naps.data (), quals.data (),
                       bits77.data (), decodeds.data (), &nout,
                       static_cast<size_t> (mycall.size ()),
                       static_cast<size_t> (hiscall.size ()),
                       static_cast<size_t> (kMaxLines * kDecodedChars));
    if (resetAfter)
      {
        ftx_ft2_stage7_clravg_c ();
      }

    QList<DecodeRow> rows;
    for (int i = 0; i < std::max (0, nout) && i < kMaxLines; ++i)
      {
        rows.append ({QString::fromLatin1 (trim_fortran_field (decodeds.data () + i * kDecodedChars,
                                                               kDecodedChars)),
                      snrs[static_cast<size_t> (i)],
                      dts[static_cast<size_t> (i)],
                      freqs[static_cast<size_t> (i)]});
      }
    return rows;
  }

  // Bench only. Fit a constant complex gain on the decoded payload. Two
  // synchronous stations share all Costas tones. Fit these separately.
  bool cancel_cochannel (std::vector<short>& pcm, DecodeRow const& row, int nsps, bool track)
  {
    if (std::abs (row.freq - kCarrierHz) > (track ? 7.f : 3.f)) return false;
    auto wave = make_wave (Mode::Ft2, row.text.trimmed (), nsps, kCarrierHz);
    if (wave.size () < 104 * nsps) return false;
    auto quad = wave;
    ft2test::apply_linear_drift (quad, 0.f, kSampleRate, 1.570796327f);
    int const start = qRound ((row.dt + 0.5f) * kSampleRate) - nsps;
    auto const stop = [] { return false; };
    if (track) return decodium::ft2::cancel_tracking (pcm, wave, quad, start, nsps, kSampleRate, stop);
    float const fraction = qEnvironmentVariableIsSet ("FT2_BENCH_CANCEL_FRACTION")
        ? qgetenv ("FT2_BENCH_CANCEL_FRACTION").toFloat () : 1.f;
    return decodium::ft2::cancel_constant (pcm, wave, quad, start, nsps,
        qEnvironmentVariableIntValue ("FT2_BENCH_SEPARATE_SYNC") != 0, fraction, stop);
  }

  QList<DecodeRow> decode_mode (ModeConfig const& config, std::vector<short> const& pcm)
  {
    switch (config.mode)
      {
      case Mode::Ft8:
        return decode_ft8 (pcm);
      case Mode::Ft4:
        {
          auto band = config;
          int const radius = qEnvironmentVariableIntValue ("FT4_BENCH_RADIUS_HZ");
          if (radius > 0 && radius <= 1300 && qEnvironmentVariableIntValue ("DECODIUM_WEAK_TEST_BENCH") == 1)
            {
              band.searchLowHz = 1500 - radius;
              band.searchHighHz = 1500 + radius;
            }
          return decode_ft4 (pcm, band);
        }
      case Mode::Ft2:
        if (qEnvironmentVariableIntValue ("DECODIUM_WEAK_TEST_BENCH") == 1)
          {
            auto band = config;
            int const radius = qEnvironmentVariableIntValue ("FT2_BENCH_RADIUS_HZ");
            if (radius > 0 && radius <= 1300)
              {
                band.searchLowHz = 1500 - radius;
                band.searchHighHz = 1500 + radius;
              }
            int depth = qEnvironmentVariableIntValue ("FT2_BENCH_DEPTH");
            if (depth <= 0) depth = 4;
            auto rows = decode_ft2 (pcm, band, depth);
            int const cochannel = qEnvironmentVariableIntValue ("FT2_BENCH_COCHANNEL");
            if (rows.size () == 1 && (cochannel == 1 || cochannel == 2))
              {
                int const tracking = qEnvironmentVariableIntValue ("FT2_BENCH_TRACK_PHASE");
                // Retry from the original PCM only when the first model fails.
                for (int pass = 0; pass < (tracking == 2 ? 2 : 1) && rows.size () == 1; ++pass)
                  {
                    auto residual = pcm;
                    if (!cancel_cochannel (residual, rows.front (), config.nsps, tracking && pass == 0))
                      continue;
                    // Use the measured timestamp only, never the simulator offset.
                    int const center = qRound ((rows.front ().dt + 0.5f) * kSampleRate / 9);
                    if (cochannel == 2) ftx_ft2_set_async_ib_range_c (center - 12, center + 12);
                    auto const extras = decode_ft2 (residual, band, depth);
                    if (cochannel == 2) ftx_ft2_set_async_ib_range_c (0, -1);
                    for (auto const& extra : extras)
                      if (canonical (extra.text) != canonical (rows.front ().text))
                        rows.append (extra);
                  }
              }
            return rows;
          }
        return decode_ft2 (pcm, config);
      }
    return {};
  }
}

extern "C" int ftx_ft2_primesync_peak_c (std::complex<float> const*, int, int, int);

int main (int argc, char* argv[])
{
  QCoreApplication app {argc, argv};
  QTextStream out {stdout};
  if (app.arguments ().contains (QStringLiteral ("--check-ft8-negative-dt")))
    return check_ft8_negative_dt (out) ? EXIT_SUCCESS : EXIT_FAILURE;
  if (app.arguments ().contains (QStringLiteral ("--check-ft2-primesync")))
    {
      constexpr int sync[4][4] = {{0,1,3,2},{1,0,2,3},{2,3,1,0},{3,2,0,1}};
      constexpr int start = 260, n = start + 103 * 32;
      std::array<std::complex<float>, n> samples {};
      auto peak = [&] { return ftx_ft2_primesync_peak_c (samples.data (), n, -10, n); };
      if (peak () != -1) return EXIT_FAILURE;
      auto inject = [&] (int t, int g, float amplitude) {
        for (int i = 0; i < 128; ++i)
          samples[t + g * 33 * 32 + i] = std::polar (amplitude,
              g * 1.57f + 6.2831853f * sync[g][i/32] * (i%32) / 32.f);
      };
      // One strong isolated group must not beat three phase-shifted groups.
      inject (0, 0, 100.f);
      if (peak () != -1) return EXIT_FAILURE;
      for (int g = 1; g < 4; ++g) inject (start, g, 1.f);
      if (peak () != start) return EXIT_FAILURE;
      if (ftx_ft2_primesync_peak_c (samples.data (), n-1, start, n) != -1)
        return EXIT_FAILURE;
      return EXIT_SUCCESS;
    }
  if (app.arguments ().contains (QStringLiteral ("--check-ft2-phase-accum")))
    {
      constexpr int sync[4][4] = {{0,1,3,2},{1,0,2,3},{2,3,1,0},{3,2,0,1}};
      constexpr int gray[4] = {0,1,3,2};
      constexpr int stride = 4 * 103;
      std::array<std::complex<float>, 3 * stride> cs {};
      float const beta[] = {1.f, 0.8f, 1.2f};
      for (int slot = 0; slot < 3; ++slot)
        for (int s = 0; s < 103; ++s)
          {
            int const tone = s % 33 < 4 ? sync[s/33][s%33] : gray[s%4];
            float const phase = slot * 2.0943951f + (slot - 1) * 6.2831853f * 0.024f * s;
            cs[slot * stride + 4*s + tone] = std::polar (1.f, phase);
          }
      std::array<float, 174> all {}, previous {}, reference {}, unused {};
      ftx_ft2_phase_accum_c (cs.data (), beta, 3, all.data (), previous.data ());
      ftx_ft2_phase_accum_c (cs.data () + stride, beta + 1, 2, reference.data (), unused.data ());
      if (previous != reference) return EXIT_FAILURE;
      for (int j = 0; j < 174; ++j)
        {
          int const symbol = j / 2 + 4 * (1 + j / 58);
          int const sign = (symbol % 4) & (2 >> (j % 2)) ? 1 : -1;
          if (!(all[j] * sign > 0 && previous[j] * sign > 0)) return EXIT_FAILURE;
        }
      // Independent residual offsets on each repetition: +/- 6 Hz and
      // +/- 4 downsampled samples. The oldest-only sum must not use slot 0.
      auto shifted = cs;
      for (int slot = 0; slot < 3; ++slot)
        for (int s = 0; s < 103; ++s)
          for (int tone = 0; tone < 4; ++tone)
            shifted[slot * stride + 4*s + tone] *= std::polar (1.f,
                (slot - 1) * 6.2831853f * (6.f * 0.024f * s + 4.f * tone / 32.f));
      ftx_ft2_aligned_accum_c (shifted.data (), beta, 3, all.data (), previous.data ());
      ftx_ft2_aligned_accum_c (shifted.data () + stride, beta + 1, 2, reference.data (), unused.data ());
      if (previous != reference) return EXIT_FAILURE;
      for (int j = 0; j < 174; ++j)
        {
          int const symbol = j / 2 + 4 * (1 + j / 58);
          int const sign = (symbol % 4) & (2 >> (j % 2)) ? 1 : -1;
          if (!(all[j] * sign > 0 && previous[j] * sign > 0)) return EXIT_FAILURE;
        }
      std::array<float, 174> joint {}, priorJoint {}, jointReference {}, ignored {};
      auto const aligned = all;
      std::array<float, 412> tonesAll {}, tonesPrior {}, tonesReference {};
      ftx_ft2_joint_scores_c (shifted.data (), beta, 3, all.data (), previous.data (),
                              joint.data (), priorJoint.data (), tonesAll.data (), tonesPrior.data ());
      if (all != aligned || previous != reference) return EXIT_FAILURE;
      ftx_ft2_joint_scores_c (shifted.data () + stride, beta + 1, 2, reference.data (), unused.data (),
                              jointReference.data (), ignored.data (), tonesReference.data (), nullptr);
      if (priorJoint != jointReference || tonesPrior != tonesReference) return EXIT_FAILURE;
      std::array<float, 174> neutral {};
      ftx_ft2_bicm_c (tonesAll.data (), neutral.data (), ignored.data ());
      if (ignored != joint) return EXIT_FAILURE;
      for (int j = 0; j < 174; ++j)
        if (!(joint[j] * all[j] > 0 && priorJoint[j] * previous[j] > 0)) return EXIT_FAILURE;
      // A single strong, isolated tone has little phase support. Check
      // that its weight changes and history stays independent of slot 0.
      std::fill_n (cs.begin () + stride, stride, std::complex<float> {});
      cs[stride + 4 * 4 + 3] = {5.f, 0.f};
      std::array<float, 174> weighted {}, history {}, prefix {}, scratch {};
      ftx_ft2_phase_weights_c (cs.data (), beta, 3, all.data (), previous.data (),
                               weighted.data (), history.data ());
      ftx_ft2_phase_weights_c (cs.data () + stride, beta + 1, 2, reference.data (), unused.data (),
                               prefix.data (), scratch.data ());
      if (history != prefix || previous != reference || all == weighted) return EXIT_FAILURE;
      for (float value : weighted) if (!std::isfinite (value)) return EXIT_FAILURE;
      return EXIT_SUCCESS;
    }
  if (app.arguments ().contains (QStringLiteral ("--check-ft2-costas")))
    {
      // Check clipped groups, mixed full/clipped SIMD lanes and scalar tails.
      // Silence also verifies that ties retain the first (possibly negative) offset.
      constexpr int np = 4416;
      std::vector<std::complex<float>> input (np), tweak (64);
      for (int i = 0; i < 64; ++i) tweak[i] = std::polar (1.f, 0.031f * i);
      std::mt19937 rng (1046);
      std::uniform_real_distribution<float> sample (-1.f, 1.f);
      for (bool noise : {false, true})
        {
          if (noise)
            for (auto& x : input) x = {sample (rng), sample (rng)};
          std::vector<float> energy (np + 1);
          for (int i = 0; i < np; ++i) energy[i + 1] = energy[i] + std::norm (input[i]);
          for (int enabled : {0, 1})
            for (int step : {1, 4})
              for (int lo : {-688, -97, -3, 1117, 1120, 1211})
                {
                  int const hi = lo + 26 * step;
                  float expected = -1.e30f, actual;
                  int first = -1, pos;
                  for (int i = lo; i <= hi; i += step)
                    {
                      float score;
                      ftx_sync2d_c (input.data (), np, i, tweak.data (), enabled, &score);
                      if (score > expected) { expected = score; first = i; }
                    }
                  ftx_sync2d_scan_c (input.data (), np, lo, hi, step, tweak.data (), enabled, &actual, &pos);
                  if (pos != first || actual != expected)
                    {
                      std::fprintf (stderr, "Costas lo=%d step=%d tweak=%d got %d/%g expected %d/%g\n",
                                    lo, step, enabled, pos, actual, first, expected);
                      return EXIT_FAILURE;
                    }
                  // The shares do not change the search, and do not depend on the lanes.
                  std::array<float, 27> shares {};
                  ftx_sync2d_scan_share_c (input.data (), np, lo, hi, step, tweak.data (), enabled,
                                           &actual, &pos, energy.data (), shares.data ());
                  if (pos != first || actual != expected) return EXIT_FAILURE;
                  for (int k = 0; k < 27; ++k)
                    {
                      float score, share = -1.f;
                      ftx_sync2d_scan_share_c (input.data (), np, lo + k * step, lo + k * step, step, tweak.data (),
                                               enabled, &score, &pos, energy.data (), &share);
                      if (share != shares[k] || share < 0.f || share > 4.f || (!noise && share != 0.f)) return EXIT_FAILURE;
                    }
                }
        }
      // A clean sync has all the energy of its four groups whatever their levels, and the search
      // finds where it begins although the symbols in between are much louder.
      {
        static constexpr int kTones[4][4] {{0, 1, 3, 2}, {1, 0, 2, 3}, {2, 3, 1, 0}, {3, 2, 0, 1}};
        std::vector<std::complex<float>> frame (4032);
        for (int symbol = 0; symbol < 103; ++symbol)
          {
            int const group = symbol / 33, k = symbol % 33;
            float const level = k < 4 ? .1f * (group + 1) : 1.f;
            int const tone = k < 4 ? kTones[group][k] : symbol * 7 % 4;
            for (int i = 0; i < 32; ++i)
              frame[333 + 32 * symbol + i] = std::polar (level, 6.2831853f * (tone * i / 32.f + 2.f * i / 666.67f
                                                                             + 64.f * symbol / 666.67f));
          }
        std::array<std::array<std::complex<float>, 64>, 33> tweaks;
        for (int hz = -16; hz <= 16; ++hz)
          for (int i = 0; i < 64; ++i) tweaks[hz + 16][i] = std::polar (1.f, 6.2831853f * hz * i / 333.33f);
        decodium::ftx::SyncShares<4032, -344, 1120> search;
        search.begin (frame.data ());
        for (int hz = -12; hz <= 12; hz += 3)
          {
            float score;
            int pos;
            ftx_sync2d_scan_share_c (frame.data (), 4032, -344, 1120, 4, tweaks[hz + 16].data (), 1, &score, &pos,
                                     search.energy (), search.at (hz, -344));
          }
        auto const place = search.best (1120, tweaks);
        if (place.start != 333 || place.hz != 2 || !(place.share > 3.9f))
          {
            std::fprintf (stderr, "Share start=%d hz=%d share=%g\n", place.start, place.hz, place.share);
            return EXIT_FAILURE;
          }
        search.tried (place.start, place.hz);
        if (std::abs (search.best (1120, tweaks).start - 333) <= 2) return EXIT_FAILURE;
      }
      std::vector<float> carrier (45000);
      for (double phase : {0.0, 1.4, -2.1})
        {
          for (int i = 0; i < 45000; ++i)
            carrier[i] = float (std::cos (phase + 6.283185307179586 * 1541.72 * i / 12000.));
          auto burst = carrier;
          std::fill_n (burst.begin (), 9000, 0.f);
          auto const original = burst;
          if (ftx_ft2_remove_carrier_c (burst.data (), 1500) || burst != original) return EXIT_FAILURE;
          if (!ftx_ft2_remove_carrier_c (carrier.data (), 1500)) return EXIT_FAILURE;
          for (float sample : carrier)
            if (!(std::fabs (sample) < 0.002f)) return EXIT_FAILURE;
        }
      // Two continuous carriers, drifting in opposite directions. The
      // second pass must recompute the spectrum of the residual frame.
      for (int i = 0; i < 45000; ++i)
        {
          double const t = i / 12000.;
          carrier[i] = float (std::cos (0.7 + 6.283185307179586 * t * (1500.13 + 0.08*t))
              + 0.8 * std::cos (2.1 + 6.283185307179586 * t * (1583.73 - 0.10*t)));
        }
      if (!ftx_ft2_remove_carrier_c (carrier.data (), 1500)
          || !ftx_ft2_remove_carrier_c (carrier.data (), 1500)) return EXIT_FAILURE;
      double residual = 0.;
      for (float v : carrier) residual += v*v;
      if (!(residual < 0.01 * carrier.size ())) return EXIT_FAILURE;
      // The weaker in-band line represents about 1% of residual power.
      // The stronger out-of-band reference must survive both passes.
      std::vector<float> reference (45000);
      for (int i = 0; i < 45000; ++i)
        {
          double const t = 6.283185307179586 * i / 12000.;
          reference[i] = float (std::cos (800.*t));
          carrier[i] = reference[i] + float (0.5*std::cos (1500.*t) + 0.1*std::sin (1540.*t));
        }
      auto single = carrier;
      if (!ftx_ft2_remove_carrier_c (single.data (), 1500)
          || ftx_ft2_remove_carrier_c (single.data (), 1500)) return EXIT_FAILURE;
      if (ftx_ft2_clean_carriers_c (carrier.data (), 1500) != 2) return EXIT_FAILURE;
      for (size_t i = 0; i < carrier.size (); ++i)
        if (!(std::fabs (carrier[i] - reference[i]) < 0.002f)) return EXIT_FAILURE;
      // Exactly one isolated impulse; leave an adjacent pair untouched.
      carrier.assign (45000, 0.f);
      carrier[100] = 100.f;
      carrier[300] = carrier[301] = -100.f;
      if (ftx_ft2_clean_carriers_c (carrier.data (), 1500) != 0
          || carrier[100] != 0.f || carrier[300] != -100.f || carrier[301] != -100.f)
        return EXIT_FAILURE;
      // Keyed tone with off-grid edges and a quiet interval in the middle.
      for (int i = 0; i < 45000; ++i)
        {
          bool const active = (i >= 2470 && i < 18120) || (i >= 26330 && i < 40770);
          carrier[i] = active ? float (std::cos (0.65 + 6.283185307179586*1541.72*i/12000.)) : 0.f;
        }
      if (ftx_ft2_clean_carriers_c (carrier.data (), 1500) != 1) return EXIT_FAILURE;
      residual = 0.;
      for (float v : carrier) residual += v*v;
      if (!(residual < 0.01 * carrier.size ())) return EXIT_FAILURE;
      for (int i = 18500; i < 26000; ++i)
        if (carrier[i] != 0.f) return EXIT_FAILURE;
      constexpr int start = 82, length = 103 * 32;
      std::array<std::complex<float>, length + start> samples {};
      if (ftx_ft2_costas_peak_c (samples.data (), length - 1, -8, 100) != -1) return EXIT_FAILURE;
      if (ftx_ft2_costas_peak_c (samples.data (), samples.size (), 0, 100) != -1) return EXIT_FAILURE;
      int const tones[4][4] = {{0,1,3,2}, {1,0,2,3}, {2,3,1,0}, {3,2,0,1}};
      for (int g = 0; g < 4; ++g)
        for (int i = 0; i < 128; ++i)
          samples[start + g * 33 * 32 + i] = std::polar (1.f,
              0.73f + 6.28318530718f * tones[g][i / 32] * (i % 32) / 32.f);
      return ftx_ft2_costas_peak_c (samples.data (), samples.size (), 0, 100) == start
          ? EXIT_SUCCESS : EXIT_FAILURE;
    }
  if (app.arguments ().contains (QStringLiteral ("--check-ft2-bicm")))
    {
      // A zero phase span reduces to the standard demapper. A symmetric
      // span must be invariant under conjugation of the IQ samples.
      {
        std::array<float, 824> iq {};
        std::array<float, 174> ext {}, ref {}, actual {};
        for (int i = 0; i < 824; ++i) iq[i] = std::sin (0.13f*i);
        for (int i = 0; i < 174; ++i) ext[i] = std::cos (0.31f*i);
        ftx_ft2_bicm_c (iq.data (), ext.data (), ref.data ());
        ftx_ft2_phase_marginal_c (iq.data (), ext.data (), 0.f, actual.data ());
        auto same = [&] {
          for (int i = 0; i < 174; ++i)
            if (!(std::fabs (ref[i] - actual[i]) < 0.002f)) return false;
          return true;
        };
        if (!same ()) return EXIT_FAILURE;
        ftx_ft2_phase_marginal_c (iq.data (), ext.data (), 0.35f, ref.data ());
        for (int i = 412; i < 824; ++i) iq[i] = -iq[i];
        ftx_ft2_phase_marginal_c (iq.data (), ext.data (), 0.35f, actual.data ());
        if (!same ()) return EXIT_FAILURE;
      }
      // No new search at zero offset. Both signs of a quarter-Hz
      // residual must recover the same metrics as the aligned signal.
      {
        std::array<float, 824> iq {};
        std::array<float, 174> neutral {}, aligned {}, result {};
        for (float hz : {0.f, -0.25f, 0.25f})
          {
            for (int s = 0; s < 103; ++s)
              for (int k = 0; k < 4; ++k)
                {
                  auto z = std::polar (k == s%4 ? 4.f : 0.5f, 6.28318530718f * hz * 0.024f * s);
                  iq[4*s+k] = z.real ();
                  iq[412+4*s+k] = z.imag ();
                }
            bool const used = ftx_ft2_adaptive_carrier_c (iq.data (), neutral.data (), result.data ());
            if (used != (hz != 0.f)) return EXIT_FAILURE;
            if (!used) ftx_ft2_phase_marginal_c (iq.data (), neutral.data (), 0.174532925f, aligned.data ());
            else for (int i = 0; i < 174; ++i)
              if (!(std::fabs (aligned[i] - result[i]) < 0.002f)) return EXIT_FAILURE;
          }
      }
      // Anchor the phase with the first two tones of the last two
      // Costas groups. Their physical tone indices differ from Gray labels.
      {
        std::array<float, 824> iq {};
        std::array<float, 174> neutral {}, bits {};
        auto const tx = decodium::txmsg::encodeFt2 (QStringLiteral ("CQ F4ABC JN18"));
        if (!tx.ok || tx.tones.size () != 103) return EXIT_FAILURE;
        for (int s = 0; s < 103; ++s)
          {
            bool const data = s % 33 >= 4;
            if (!data && (s < 66 || s % 33 >= 2)) continue;
            int const tone = tx.tones[s];
            int const label = tone ^ (tone >> 1);
            // Symmetric data evidence alone cannot resolve the sign.
            for (int k = 0; k < 4; ++k)
              iq[412+4*s+k] = data ? ((k == label || k == (label ^ 1)) ? 1.f : -1.f)
                                    : (k == label ? 8.f : -8.f);
          }
        ftx_ft2_phase_marginal_c (iq.data (), neutral.data (), 0.35f, bits.data ());
        for (int j = 0; j < 174; j += 2)
          {
            int const tone = tx.tones[j/2 + 4*(1+j/58)];
            if (!(bits[j] * (tone >= 2 ? 1.f : -1.f) > 0.f)) return EXIT_FAILURE;
          }
      }
      // Uniform quadrature power must preserve the baseline. A burst at
      // symbol 4 should reduce confidence relative to symbol 10.
      {
        std::array<float, 824> iq {};
        std::array<float, 174> neutral {}, baseline {}, adjusted {};
        for (int s = 0; s < 103; ++s) iq[4*s] = 4.f;
        ftx_ft2_bicm_c (iq.data (), neutral.data (), baseline.data ());
        for (float q : {0.f, 1.f})
          {
            std::fill_n (iq.data () + 412, 412, q);
            ftx_ft2_local_noise_llr_c (iq.data (), neutral.data (), adjusted.data ());
            if (adjusted != baseline) return EXIT_FAILURE;
          }
        iq[412+4*4] = 12.f;
        ftx_ft2_local_noise_llr_c (iq.data (), neutral.data (), adjusted.data ());
        if (!(adjusted[0] < 0.f && adjusted[0] > adjusted[12])) return EXIT_FAILURE;
      }
      // Undo a known phase ramp and compare all 174 LLRs to unshifted IQ.
      for (float dt : {-1.5f, 1.5f})
        {
          std::array<float, 824> iq {};
          std::array<float, 412> base {};
          std::array<float, 174> prior {}, reference {}, corrected {};
          for (int j = 0; j < 412; ++j)
            {
              int const label = j % 4;
              int const tone = label ^ (label >> 1);
              base[j] = label == (j/4)%4 ? 4.f : 0.f;
              auto z = std::complex<float> (base[j], 1.f) *
                  std::polar (1.f, -6.2831853f * dt * (tone-1.5f) / 32.f);
              iq[j] = z.real ();
              iq[412+j] = z.imag ();
            }
          prior.fill (0.5f);
          ftx_ft2_bicm_c (base.data (), prior.data (), reference.data ());
          ftx_ft2_timing_llr_c (iq.data (), prior.data (), dt, corrected.data ());
          for (int j = 0; j < 174; ++j)
            if (!(std::fabs (corrected[j]-reference[j]) < 1.e-4f)) return EXIT_FAILURE;
        }
      // Check both drift directions with a simultaneous carrier offset.
      for (float drift : {-2.f, 0.f, 2.f})
        {
          std::array<float, 824> iq {};
          std::array<float, 174> neutral {}, corrected {};
          constexpr int sync[4][4] = {{0,1,2,3}, {1,0,3,2}, {3,2,1,0}, {2,3,0,1}};
          for (int s = 0; s < 103; ++s)
            {
              int const label = s % 33 < 4 ? sync[s/33][s%33] : s % 4;
              float const phase = 1.2f + 6.2831853f * 0.024f *
                  (0.875f*s + 0.5f*drift*(s-51)*(s-51)/102.f);
              iq[4*s+label] = 4.f * std::cos (phase);
              iq[412+4*s+label] = 4.f * std::sin (phase);
            }
          ftx_ft2_drift_llr_c (iq.data (), neutral.data (), corrected.data ());
          for (int j = 0; j < 174; ++j)
            {
              int const s = 4 + j/2 + 4*(j/58);
              int const sign = (s % 4) & (2 >> (j % 2)) ? 1 : -1;
              if (!(corrected[j] * sign > 0.f)) return EXIT_FAILURE;
            }
        }
      // Favour 00/11 or 01/10. The latter must reverse the sign of
      // the companion bit. Neither case may feed a prior back to itself.
      std::array<float, 103 * 4> scores {};
      std::array<float, 174> ext {}, llr {};
      for (int j = 0; j < 174; ++j)
        {
          int const symbol = 4 + j / 2 + 4 * (j / 58);
          for (int opposite : {0, 1})
            for (float prior : {-2.f, -0.5f, 0.5f, 2.f})
              {
                scores.fill (0);
                scores[4 * symbol + opposite] = scores[4 * symbol + 3 - opposite] = 3.f;
                ext[j] = prior;
                ftx_ft2_bicm_c (scores.data (), ext.data (), llr.data ());
                float const expected = opposite ? -prior : prior;
                for (int i = 0; i < 174; ++i)
                  if (!std::isfinite (llr[i]) || (i == (j ^ 1) ? llr[i] * expected <= 0 : llr[i] != 0))
                    {
                      out << "FT2 BICM mismatch at bit " << j << " prior " << prior
                          << " opposite " << opposite << " output " << i << "\n";
                      return EXIT_FAILURE;
                    }
              }
          ext[j] = 0;
        }
      return EXIT_SUCCESS;
    }
  QString const message = target_message ();
  QString const want = canonical (message);
  float const commonSnrDb = target_snr_db ();
  float const ft2SnrDb = target_ft2_snr_db (commonSnrDb);
  int const trials = target_trials ();
  bool const benchmark = qEnvironmentVariableIntValue ("DECODIUM_WEAK_TEST_BENCH") == 1;
  int const repeatCount = benchmark ? qEnvironmentVariableIntValue ("FT2_BENCH_REPEATS") : 1;
  if (repeatCount > 1)
    {
      qputenv ("DECODIUM_FT2_ACCUMULO_BANCO", "1");
      if (!qEnvironmentVariableIsSet ("DECODIUM_FT2_ACCUMULO"))
        qputenv ("DECODIUM_FT2_ACCUMULO", "1");
    }
  bool const acceptedMiss = accept_decode_miss ();
  std::array<ModeConfig, 3> const modes {{
      {Mode::Ft8, "FT8", 180000, 1920, 6000, 1450, 1550, 0x8F2401u},
      {Mode::Ft4, "FT4", 72576, 576, 3000, 200, 3000, 0x4F2402u},
      {Mode::Ft2, "FT2", 45000, 288, 9480, 200, 3000, 0x2F2403u},
  }};

  bool ok = true;
  QMutexLocker runtimeLock {&decodium::fortran::runtime_mutex ()};
  bool const adjacent = app.arguments ().contains (QStringLiteral ("--check-ft8-adjacent-reports"));
  if (adjacent || app.arguments ().contains (QStringLiteral ("--check-ft8-reports")))
    {
      // Exercise the real demodulator including the zero-padded early pass.
      auto check = [&] (QString const& text, int level) {
        auto pcm = synthesize_weak_frame (modes.front (), text, level, level + 6);
        if (pcm.empty ()) return false;
        bool passed = true;
        for (int pass : {50, 41})
          {
            if (pass == 41) std::fill (pcm.begin () + 130800, pcm.end (), 0);
            auto const rows = decode_ft8 (pcm, 0, true, true, pass);
            auto const row = std::find_if (rows.begin (), rows.end (), [&] (auto const& r) {
              return canonical (r.text) == canonical (text) && std::abs (r.freq - kCarrierHz) < 3;
            });
            out << text << " pass=" << pass << " injected=" << level << " reported=";
            if (row == rows.end ())
              {
                out << "missing\n";
                passed = false;
                continue;
              }
            out << row->snr << "\n";
            if (std::abs (row->snr - level) > 2) passed = false;
          }
        return passed;
      };
      if (adjacent)
        {
          // Even if the audio estimate is high, a demodulator report
          // rounding to -15 dB must survive without an upward correction.
          QString const target = QStringLiteral ("CQ K1ABC FN42");
          auto const encoded = decodium::txmsg::encodeFt8 (target);
          auto const wave = synthesize_weak_frame (modes.front (), target, 9, 0);
          if (!encoded.ok || encoded.tones.size () != 79 || wave.empty ()) return EXIT_FAILURE;
          std::vector<float> audio (wave.begin (), wave.end ());
          for (float legacy : {-14.5f, -14.9f, -15.0f})
            if (ftx_ft8_report_snr_c (audio.data (), modes.front ().frameSamples, kCarrierHz, 0.5f,
                                      encoded.tones.constData (), legacy) != legacy)
              {
                out << "FT8 unexpectedly changed weak report " << legacy << '\n';
                ok = false;
              }
          // Independent FT8 payload, timing and carrier. The injected levels
          // refer to the same 2500 Hz of Gaussian noise in every trial.
          qputenv ("DECODIUM_FT8_TEST_INTERFERER_MS", "170");
          qputenv ("DECODIUM_FT8_TEST_INTERFERER_SNR", "6");
          for (float offset : {-23.5f, 23.5f, 152.0f})
            {
              qputenv ("DECODIUM_FT8_TEST_INTERFERER_HZ", QByteArray::number (offset));
              out << "FT8 neighbour=" << offset << " Hz at +6 dB\n";
              for (int level : {9, 3, -6})
                if (!check (target, level)) ok = false;
            }
        }
      else
        {
          // A valid /R in either standard callsign must survive non-contest RX.
          for (int level : {-6, -3, 0, 6, 15, 25, 35})
            {
              QString const text = level == 6 ? QStringLiteral ("ET3RFG/R IN3ADG -23")
                                  : level == 15 ? QStringLiteral ("CQ K1ABC/R FN42")
                                  : QStringLiteral ("CQ K1ABC FN42");
              if (!check (text, level)) ok = false;
            }
        }
      return ok ? EXIT_SUCCESS : EXIT_FAILURE;
    }
  if (app.arguments ().contains (QStringLiteral ("--check-ft24-reports")))
    {
      QString const text = QStringLiteral ("CQ W9XYZ EN50");
      auto check = [&] (ModeConfig mode, int low, int high, int level) {
        mode.searchLowHz = low;
        mode.searchHighHz = high;
        auto const pcm = synthesize_weak_frame (mode, text, level, 0);
        if (pcm.empty ()) return false;
        auto const rows = decode_mode (mode, pcm);
        out << mode.name << " band=" << low << "-" << high << " injected=" << level
            << " rows=" << rows.size ();
        for (auto const& r : rows) out << " reported=" << r.snr << " f=" << r.freq << " " << r.text;
        out << "\n";
        return rows.size () == 1 && canonical (rows.front ().text) == canonical (text)
            && std::abs (rows.front ().freq - kCarrierHz) < 3
            && std::abs (rows.front ().snr - level) <= 2;
      };
      for (int level : {-6, 0, 15, 35})
        {
          ok &= check (modes[2], 200, 3000, level);
          ok &= check (modes[2], 1350, 1650, level);
          // Exclude the peak so that only a refined FT4 grid candidate can win.
          ok &= check (modes[1], 1495, 1499, level);
        }
      ok &= check (modes[1], 1110, 1892, 15);
      return ok ? EXIT_SUCCESS : EXIT_FAILURE;
    }
  if (app.arguments ().contains (QStringLiteral ("--check-ft2-recovery-reports")))
    {
      auto mode = modes[2];
      mode.searchLowHz = 1350;
      mode.searchHighHz = 1650;
      QString const text = QStringLiteral ("CQ K1ABC FN42");
      constexpr int level = -18;
      // Exercise both the inter-slot accumulator and the legacy average.
      // Use independent noise for each repetition and allow missed slots.
      for (int depth : {4, 20})
        {
          bool recovered = false;
          // The legacy average recovers less frequently on MinGW. Exercise
          // more independent noise sequences with the same six-slot limit.
          int const trials = depth == 20 ? 32 : 8;
          for (int trial = 0; trial < trials && !recovered; ++trial)
            {
              ftx_ft2_set_accumulo_enabled_c (0);
              if (depth == 4) ftx_ft2_set_accumulo_enabled_c (1);
              int const before = ftx_ft2_accumulo_successi_c ();
              for (int slot = 0; slot < (depth == 4 ? 8 : 6); ++slot)
                {
                  int const seed = depth == 4 ? 50014 + trial + 20 * slot
                                             : 50023 + trial + (slot ? 1000 + slot : 0);
                  auto const pcm = synthesize_weak_frame (mode, text, level, seed);
                  if (pcm.empty ()) return EXIT_FAILURE;
                  auto const rows = decode_ft2 (pcm, mode, depth, slot == 0, false);
                  if (rows.empty ()) continue;
                  out << "trial=" << trial << " rows=" << rows.size() << " freq=" << rows.front().freq << " ";
                  auto const& row = rows.front ();
                  out << "FT2 depth=" << depth << " slot=" << slot + 1
                      << " injected=" << level << " reported=" << row.snr << " " << row.text << "\n";
                  if (rows.size () != 1 || canonical (row.text) != canonical (text)
                      || std::abs (row.freq - kCarrierHz) > 6 || std::abs (row.snr - level) > 5)
                    return EXIT_FAILURE;
                  recovered = slot > 0 && (depth == 20 || ftx_ft2_accumulo_successi_c () > before);
                  break;
                }
            }
          if (!recovered) return EXIT_FAILURE;
        }
      return EXIT_SUCCESS;
    }
  for (ModeConfig const& mode : modes)
    {
      if (!mode_enabled (mode.mode))
        {
          continue;
        }
      if (mode.mode == Mode::Ft8 && qEnvironmentVariableIsSet ("DECODIUM_FT8_TEST_NO_STALE_CQ"))
        {
          for (int trial = 0; trial < trials; ++trial)
            {
              auto prior = synthesize_weak_frame (mode, message, -16.f, trial + 1000);
              auto current = synthesize_weak_frame (mode, QStringLiteral ("CQ W9XYZ EN50"),
                                                    -18.f, trial, trial % 2 == 0);
              if (prior.empty () || current.empty ()) return 1;
              auto const seedRows = decode_ft8 (prior, 0, true, false);
              if (std::none_of (seedRows.begin (), seedRows.end (),
                                [&] (auto const& row) { return canonical (row.text) == want; }))
                return 1;
              for (auto const& row : decode_ft8 (current, 30, false, true))
                if (trial % 2 == 0 || canonical (row.text) != canonical (QStringLiteral ("CQ W9XYZ EN50")))
                  {
                    out << "Unexpected FT8 replay on trial " << trial << " " << row.text << "\n";
                    return 1;
                  }
            }
          continue;
        }
      float const snrDb = mode.mode == Mode::Ft2 ? ft2SnrDb : commonSnrDb;
      bool recovered = false;
      int recoveredSnr = 99;
      bool synthesized = false;
      int lastRowCount = 0;

      int hits = 0;
      int totalRows = 0;
      int unexpected = 0;
      // Optional mono 12 kHz S16LE interference, one independent slot per
      // trial. Keep the synthetic signal and AWGN identical between runs.
      QFile background;
      if (benchmark && mode.mode == Mode::Ft2 && qEnvironmentVariableIsSet ("FT2_BENCH_BACKGROUND_PCM"))
        {
          background.setFileName (qEnvironmentVariable ("FT2_BENCH_BACKGROUND_PCM"));
          if (repeatCount > 1 || !background.open (QIODevice::ReadOnly)
              || background.size () != qint64 (trials) * mode.frameSamples * 2)
            {
              out << "Expected one 45000-sample S16LE background per single-slot trial\n";
              return EXIT_FAILURE;
            }
          out << "FT2 background RMS=50, nominal SNR relative to AWGN only\n";
        }
      bool const transition = mode.mode == Mode::Ft2 && repeatCount > 1
          && qEnvironmentVariableIntValue ("FT2_BENCH_TRANSITION") == 1;
      for (int trial = 0; trial < trials && (benchmark || !recovered); ++trial)
        {
          auto pcm = synthesize_weak_frame (mode, message, snrDb, trial);
          if (background.isOpen ())
            {
              auto const bytes = background.read (mode.frameSamples * 2);
              if (bytes.size () != mode.frameSamples * 2 || pcm.empty ()) return EXIT_FAILURE;
              std::vector<qint16> samples (pcm.size ());
              qFromLittleEndian<qint16> (bytes.constData (), mode.frameSamples, samples.data ());
              double energy = 0.;
              for (auto v : samples) energy += double (v) * v;
              if (energy == 0.) return EXIT_FAILURE;
              double const gain = 50. / std::sqrt (energy / samples.size ());
              for (size_t j = 0; j < pcm.size (); ++j)
                pcm[j] = short (std::clamp (std::lround (pcm[j] + gain * samples[j]), -32767L, 32767L));
            }
          if (pcm.empty ())
            {
              continue;
            }
          synthesized = true;
          if (mode.mode == Mode::Ft2)
            {
              // Each trial is a new channel. Prior messages otherwise become
              // eligible after 5.5 s of wall time, depending on machine speed.
              // Keep history only inside a single repeated-message sequence.
              decodium::apstorico::azzera ();
              if (decodium::apstorico::quanti_messaggi () || decodium::apstorico::quante ())
                {
                  out << "FT2 stale decode history at trial " << trial + 1 << "\n";
                  return EXIT_FAILURE;
                }
              ftx_ft2_set_accumulo_enabled_c (0);
              if (qEnvironmentVariableIntValue ("DECODIUM_FT2_ACCUMULO"))
                ftx_ft2_set_accumulo_enabled_c (1);
            }
          out << mode.name << " synthetic " << snrDb << " dB trial " << (trial + 1)
              << "/" << trials << " decode start\n";
          out.flush ();
          QElapsedTimer timer;
          if (benchmark && mode.mode == Mode::Ft2 && qEnvironmentVariableIsSet ("DECODIUM_FT2_TRACE_SYNC"))
            std::fprintf (stderr, "FT2SYNC trial %d\n", trial + 1);
          if (benchmark) timer.start ();
          QList<DecodeRow> rows;
          if (benchmark && mode.mode == Mode::Ft8 && qEnvironmentVariableIsSet ("PRIME8_QUEUE_BENCH"))
            {
              namespace p8 = decodium::prime8;
              p8::Queue queue;
              p8::collecting = &queue;
              rows = decode_ft8 (pcm, 0, true, true);
              p8::collecting = nullptr;
              std::stable_sort (queue.misses.begin (), queue.misses.end (),
                  [] (auto const& a, auto const& b) { return a.matches > b.matches; });
              p8::Packet packet {};
              packet.count = static_cast<int> (std::min (queue.misses.size (), packet.attempts.size ()));
              std::copy_n (queue.misses.begin (), packet.count, packet.attempts.begin ());
              packet.noise = queue.noise;
              std::vector<float> audio (pcm.begin (), pcm.end ());
              ftx_ft8_stage4_reset_c ();
              ftx_ft8_stage4_set_cancel_c (0);
              ftx_ft8_stage4_set_deadline_ms_c (deadline_ms_from_now (15000));
              p8::adaptive = true;
              p8::retryCandidates (packet, audio.data (), nullptr, p8::syncBatch ());
              p8::adaptive = false;
              out << "FT8 queue=" << packet.count << " retries_ok=" << packet.recovered << "\n";
              for (int j = 0; j < packet.recovered; ++j)
                {
                  auto const& h = packet.hits[j];
                  QString msg = QString::fromLatin1 (h.message.data (), int (h.message.size ())).trimmed ();
                  if (std::none_of (rows.begin (), rows.end (), [&] (DecodeRow const& row) {
                      return canonical (row.text) == canonical (msg); }))
                    rows.append (DecodeRow {msg, h.snr, h.dt, h.frequency});
                }
            }
          else if (repeatCount > 1 && mode.mode == Mode::Ft2)
            {
              auto band = mode;
              band.searchLowHz = 1350;
              band.searchHighHz = 1650;
              int const repeats = std::min (8, repeatCount);
              // Preserve the original spacing of noise seeds when replaying one trial.
              int const stride = std::max (trials, qEnvironmentVariableIntValue ("FT2_BENCH_SEED_STRIDE"));
              for (int i = 0; i < repeats; ++i)
                {
                  bool const changed = transition && i >= repeats / 2;
                  bool const silent = changed && trial % 2 == 0;
                  QString const current = changed ? QStringLiteral ("CQ W9XYZ EN50") : message;
                  // Alternate direction across trials. One Hz and one ms per repetition.
                  auto frame = i ? synthesize_weak_frame (mode, current, snrDb, trial + i * stride, silent,
                      (trial + qEnvironmentVariableIntValue ("FT2_BENCH_SEED_OFFSET")) % 2 ? i : -i) : pcm;
                  if (frame.empty ()) return EXIT_FAILURE;
                  auto decoded = decode_ft2 (frame, band, 4, i == 0, i == repeats - 1);
                  for (auto const& row : decoded)
                    if (silent || canonical (row.text) != canonical (current))
                      {
                        ++unexpected;
                        out << "unexpected slot=" << i + 1 << " text=" << row.text << "\n";
                      }
                  rows.append (decoded);
                  if (transition) continue;
                  if (std::any_of (decoded.begin (), decoded.end (), [&] (DecodeRow const& row) {
                        return canonical (row.text) == want;
                      })) { out << "recovered_slot=" << i + 1 << "\n"; break; }
                }
            }
          else if (mode.mode == Mode::Ft8 && snrDb <= -23.0f
                   && !qEnvironmentVariableIsSet ("DECODIUM_FT8_TEST_BLIND")
                   && !qEnvironmentVariableIsSet ("DECODIUM_FT8_TEST_NO_HISTORY")
                   && !qEnvironmentVariableIsSet ("DECODIUM_FT8_TEST_NOISE_ONLY"))
            {
              std::vector<short> const preseed = synthesize_weak_frame (mode, message, -16.0f, trial + 1000);
              if (!preseed.empty ())
                {
                  decode_ft8 (preseed, 0, true, false);
                }
              rows = decode_ft8 (pcm, 30, false, true);
            }
          else if (mode.mode == Mode::Ft2 && snrDb <= -23.0f
                   && !(benchmark && qEnvironmentVariableIntValue ("FT2_BENCH_SINGLE_SLOT") == 1))
            {
              rows.clear ();
              bool haveAverage = false;
              for (int avg = 0; avg < 6; ++avg)
                {
                  std::vector<short> const averagedPcm = avg == 0
                      ? pcm
                      : synthesize_weak_frame (mode, message, snrDb, trial + 1000 + avg);
                  if (averagedPcm.empty ())
                    {
                      continue;
                    }
                  QList<DecodeRow> const avgRows =
                      decode_ft2 (averagedPcm, mode, 20, avg == 0, avg == 5);
                  if (!avgRows.isEmpty ())
                    {
                      rows = avgRows;
                      haveAverage = true;
                      break;
                    }
                }
              if (!haveAverage)
                {
                  ftx_ft2_stage7_clravg_c ();
                }
            }
          else
            {
              rows = decode_mode (mode, pcm);
            }
          lastRowCount = rows.size ();
          totalRows += lastRowCount;
          auto const elapsedUs = benchmark ? timer.nsecsElapsed () / 1000 : 0;
          if (benchmark && mode.mode == Mode::Ft2
              && qEnvironmentVariableIntValue ("FT2_BENCH_REQUIRE_INTERFERER")
              && std::none_of (rows.begin (), rows.end (), [] (DecodeRow const& r) {
                   return canonical (r.text) == canonical (QStringLiteral ("CQ W9XYZ EN50"));
                 }))
            {
              out << "Missing strong station in trial " << trial << "\n";
              ok = false;
            }
          bool hit = false;
          for (DecodeRow const& row : rows)
            {
              out << mode.name << " row: snr=" << row.snr
                  << " dt=" << row.dt
                  << " f=" << qRound (row.freq)
                  << " text=\"" << row.text.trimmed () << "\"\n";
              out.flush ();
              if (benchmark && repeatCount <= 1 && mode.mode == Mode::Ft2 && canonical (row.text) != want
                  && !(ft2_interference () && canonical (row.text) == canonical (QStringLiteral ("CQ W9XYZ EN50"))))
                {
                  ++unexpected;
                  ok = false;
                }
              if (mode.mode == Mode::Ft8 && canonical (row.text) != want
                  && !(qEnvironmentVariableIsSet ("DECODIUM_FT8_TEST_INTERFERER_HZ")
                       && canonical (row.text) == canonical (QStringLiteral ("CQ W9XYZ EN50"))))
                {
                  ++unexpected;
                  ok = false;
                }
              if (canonical (row.text) == want)
                {
                  recovered = true;
                  hit = true;
                  recoveredSnr = row.snr;
                }
            }
          if (benchmark)
            {
              if (mode.mode == Mode::Ft2 && qEnvironmentVariableIntValue ("FT2_BENCH_ORACLE") == 1
                  && (repeatCount > 1 || !ft2_oracle (pcm, mode, message, snrDb, out)))
                {
                  out << "Unsupported FT2 oracle configuration\n";
                  return EXIT_FAILURE;
                }
              hits += hit;
              out << mode.name << " decode_us=" << elapsedUs << " hit=" << int (hit) << "\n";
            }
        }
      if (benchmark) out << mode.name << " hits=" << hits << "/" << trials << "\n";
      if (mode.mode == Mode::Ft8)
        {
          if (benchmark) out << "unexpected_rows=" << unexpected << "\n";
          if (qEnvironmentVariableIsSet ("DECODIUM_FT8_TEST_NOISE_ONLY"))
            {
              out << "FT8 noise-only rows=" << totalRows << "\n";
              if (!synthesized || totalRows != 0) ok = false;
              continue;
            }
        }
      if (benchmark && mode.mode == Mode::Ft2)
        {
          out << "unexpected_rows=" << unexpected << "\n";
          if (unexpected || !synthesized) ok = false;
          if (transition) continue;
        }
      if (benchmark && mode.mode == Mode::Ft2 && synthesized
          && qEnvironmentVariableIntValue ("FT2_BENCH_NOISE_ONLY") == 1)
        {
          out << "FT2 noise-only rows=" << totalRows << "\n";
          if (totalRows != 0) ok = false;
          continue;
        }
      if (!synthesized)
        {
          out << mode.name << " failed to synthesize waveform\n";
          out.flush ();
          ok = false;
          continue;
        }
      if (!recovered)
        {
          out << mode.name << " did not recover " << message
              << " at " << snrDb << " dB, last rows=" << lastRowCount << "\n";
          if (acceptedMiss)
            {
              out << mode.name
                  << " accepted exploratory sensitivity boundary: mandatory coverage "
                     "remains at the configured lower-noise regression level\n";
            }
          else
            {
              ok = false;
            }
        }
      else if (snrDb <= -22.0f && recoveredSnr > -22)
        {
          out << mode.name << " recovered but reported SNR " << recoveredSnr
              << " dB, expected weak-SNR reporting below -21 dB\n";
          ok = false;
        }
    }

  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
