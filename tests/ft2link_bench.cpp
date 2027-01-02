// tests/ft2link_bench.cpp
//
// P1 iu8lmc — Banco soglia-dB FT2-Link (task 1 della fase P1 del piano).
//
// Misura, per ciascun profilo (NARROW, W500 e i cinque modi W2300), il
// rapporto segnale/rumore al quale il decoder raggiunge il 50% di successo,
// con rumore bianco gaussiano (AWGN) calibrato in banda di riferimento
// 2500 Hz (convenzione ham/WSJT-X: i numeri sono confrontabili con FT8/FT4).
//
// Metodo per ogni punto SNR:
//   frame noto -> generateXFrameWaveform -> inserito con offset casuale in un
//   buffer con silenzio prima/dopo -> AWGN calibrato sull'energia media del
//   burst -> decodeXFrameWaveformWithMetrics -> successo se il frame decodificato
//   combacia in tutti i campi. Gli intervalli espliciti vengono misurati
//   per intero per poter confrontare A e B agli stessi livelli di rumore.
//   p50 e p95 includono anche i tentativi senza decodifica e i timeout.
//
// C++17 puro, linka solo ft2link_core (nessuna dipendenza Qt).
// Uso: ft2link_bench [trials=20] [seed=12345] [profile=all]
//                     [max-snr=24] [min-snr=-24] [step=2] [decode-budget-ms=0]
//                     [w2300-payload-bytes=200] [vary-payload=0] [deep=0]

#include "lib/ft2link/FT2LinkFrame.hpp"
#include "lib/ft2link/FT2LinkWaveform.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <random>
#include <string>
#include <vector>

namespace
{

using decodium::ft2link::Frame;
using decodium::ft2link::FrameType;
using decodium::ft2link::Profile;
using decodium::ft2link::W2300RateMode;

constexpr double kSampleRate = 12000.0;
constexpr double kNoiseRefBandwidthHz = 2500.0;
int gW2300MaxDecodeMillis {0};
bool gW2300Deep {false};

Frame makeTestFrame (Profile profile, std::size_t payloadBytes)
{
  Frame frame;
  frame.type = FrameType::Data;
  frame.profile = profile;
  frame.flags = decodium::ft2link::FlagEndOfMessage;
  frame.sessionId = 0x1234;
  frame.sequence = 7;
  frame.payload.resize (payloadBytes);
  for (std::size_t i = 0; i < payloadBytes; ++i)
    {
      frame.payload[i] = static_cast<std::uint8_t> ((i * 37 + 11) & 0xff);
    }
  return frame;
}

bool sameFrame (Frame const& a, Frame const& b)
{
  return a.version == b.version && a.type == b.type
      && a.profile == b.profile && a.flags == b.flags
      && a.sessionId == b.sessionId
      && a.sequence == b.sequence
      && a.ackBase == b.ackBase && a.ackBitmap == b.ackBitmap
      && a.payload == b.payload;
}

// Use the same signed hundredths of a dB for the sweep and the random seed.
// Converting a negative floating-point value directly to unsigned is undefined.
bool parseSnr (char const* text, int& hundredths)
{
  char* end = nullptr;
  double const scaled = std::strtod (text, &end) * 100.0;
  if (end == text || *end != '\0' || !std::isfinite (scaled)
      || std::abs (scaled) > std::numeric_limits<int>::max ()
      || std::abs (scaled - std::round (scaled)) > 1e-7)
    {
      return false;
    }
  hundredths = static_cast<int> (std::round (scaled));
  return true;
}

struct DecodeStats
{
  int successes {0};
  int wrongFrames {0};
  std::vector<double> elapsedMs;

  double report (std::string const& profile, double snrDb)
  {
    std::sort (elapsedMs.begin (), elapsedMs.end ());
    std::size_t const n = elapsedMs.size ();
    double const median = (elapsedMs[(n - 1) / 2] + elapsedMs[n / 2]) * 0.5;
    double const p95 = elapsedMs[n - 1 - n / 20]; // nearest rank
    double const rate = static_cast<double> (successes) / n;
    std::printf ("%s,%g,%d,%zu,%.4f,%d,%.3f,%.3f\n", profile.c_str (), snrDb,
                 successes, n, rate, wrongFrames, median, p95);
    std::fflush (stdout);
    return rate;
  }
};

double meanPower (std::vector<float> const& wave)
{
  if (wave.empty ())
    {
      return 0.0;
    }
  double sum = 0.0;
  for (float sample : wave)
    {
      sum += static_cast<double> (sample) * static_cast<double> (sample);
    }
  return sum / static_cast<double> (wave.size ());
}

// Costruisce il buffer di prova: silenzio + burst + silenzio, poi AWGN con
// sigma calibrato perche' SNR (in banda 2500 Hz) rispetto alla potenza media
// del burst sia snrDb.
std::vector<float> buildTrialBuffer (std::vector<float> const& wave,
                                     double signalPower,
                                     double snrDb,
                                     std::mt19937& rng)
{
  std::uniform_int_distribution<std::size_t> leadDist (
      static_cast<std::size_t> (0.05 * kSampleRate),
      static_cast<std::size_t> (0.30 * kSampleRate));
  std::size_t const lead = leadDist (rng);
  std::size_t const tail = static_cast<std::size_t> (0.10 * kSampleRate);

  std::vector<float> buffer (lead + wave.size () + tail, 0.0f);
  std::copy (wave.begin (), wave.end (), buffer.begin () + static_cast<long> (lead));

  // sigma^2 totale del rumore bianco (banda 0..6000 Hz) tale che la porzione
  // in 2500 Hz dia l'SNR richiesto: sigma2_2500 = sigma2 * 2500/6000.
  double const snrLinear = std::pow (10.0, snrDb / 10.0);
  double const sigma2 = signalPower * (kSampleRate / 2.0)
      / (kNoiseRefBandwidthHz * snrLinear);
  double const sigma = std::sqrt (sigma2);
  std::normal_distribution<float> noise (0.0f, static_cast<float> (sigma));
  for (float& sample : buffer)
    {
      sample += noise (rng);
    }
  return buffer;
}

struct ProfileBench
{
  std::string name;
  Profile profile;
  std::size_t payloadBytes;
  // genera la waveform del frame di prova
  std::vector<float> (*generate) (Frame const&, std::string*);
  // tenta la decodifica dal buffer rumoroso
  bool (*decode) (std::vector<float> const&, Frame*, std::string*);
};

std::vector<float> genNarrow (Frame const& frame, std::string* error)
{
  return decodium::ft2link::generateNarrowFrameWaveform (
      frame, decodium::ft2link::NarrowWaveformConfig {}, error);
}
bool decNarrow (std::vector<float> const& wave, Frame* frame, std::string* error)
{
  decodium::ft2link::NarrowDecodeMetrics metrics;
  return decodium::ft2link::decodeNarrowFrameWaveformWithMetrics (
      wave, frame, &metrics, decodium::ft2link::NarrowWaveformConfig {}, error);
}

std::vector<float> genW500 (Frame const& frame, std::string* error)
{
  return decodium::ft2link::generateW500FrameWaveform (
      frame, decodium::ft2link::W500WaveformConfig {}, error);
}
bool decW500 (std::vector<float> const& wave, Frame* frame, std::string* error)
{
  decodium::ft2link::W500DecodeMetrics metrics;
  return decodium::ft2link::decodeW500FrameWaveformWithMetrics (
      wave, frame, &metrics, decodium::ft2link::W500WaveformConfig {}, error);
}

template<W2300RateMode mode>
std::vector<float> genW2300 (Frame const& frame, std::string* error)
{
  decodium::ft2link::W2300WaveformConfig config;
  config.rateMode = mode;
  return decodium::ft2link::generateW2300FrameWaveform (frame, config, error);
}
bool decW2300 (std::vector<float> const& wave, Frame* frame, std::string* error)
{
  decodium::ft2link::W2300DecodeMetrics metrics;
  decodium::ft2link::W2300WaveformConfig config;
  config.maxDecodeMillis = gW2300MaxDecodeMillis;
  config.deepSearch = gW2300Deep;
  return decodium::ft2link::decodeW2300FrameWaveformWithMetrics (
      wave, frame, &metrics, config, error);
}

}  // namespace

int main (int argc, char** argv)
{
  int const trials = argc > 1 ? std::max (1, std::atoi (argv[1])) : 20;
  unsigned const baseSeed = argc > 2
      ? static_cast<unsigned> (std::strtoul (argv[2], nullptr, 10))
      : 12345u;
  std::string const profileFilter = argc > 3 ? argv[3] : "";
  int maxSnr = 2400, minSnr = -2400, step = 200;
  if ((argc > 4 && !parseSnr (argv[4], maxSnr))
      || (argc > 5 && !parseSnr (argv[5], minSnr))
      || (argc > 6 && !parseSnr (argv[6], step))
      || maxSnr < minSnr || step <= 0)
    {
      std::fprintf (stderr, "SNR non valido. Usare max >= min e passo positivo, con al massimo due decimali.\n");
      return 2;
    }
  gW2300MaxDecodeMillis = argc > 7 ? std::max (0, std::atoi (argv[7])) : 0;

  int const payloadBytes = argc > 8 ? std::atoi (argv[8]) : 200;
  if (payloadBytes < 0 || payloadBytes > 224)
    return 2;
  bool const varyPayload = argc > 9 && std::atoi (argv[9]) != 0;
  gW2300Deep = argc > 10 && std::atoi (argv[10]) != 0;
  auto const wideBytes = std::size_t (payloadBytes);
  ProfileBench const benches[] = {
    {"NARROW",       Profile::Narrow,   24u, &genNarrow,      &decNarrow},
    {"W500",         Profile::Wide500,  48u, &genW500,        &decW500},
    {"W2300 FAST",   Profile::Wide2300, wideBytes, &genW2300<W2300RateMode::Fast>, &decW2300},
    {"W2300 ROBUST", Profile::Wide2300, wideBytes, &genW2300<W2300RateMode::Robust>, &decW2300},
    {"W2300 WEAK",   Profile::Wide2300, wideBytes, &genW2300<W2300RateMode::Weak>, &decW2300},
    {"W2300 DEEP",   Profile::Wide2300, wideBytes, &genW2300<W2300RateMode::Deep>, &decW2300},
    {"W2300 ULTRA",  Profile::Wide2300, wideBytes, &genW2300<W2300RateMode::Ultra>, &decW2300},
  };

  std::printf ("# FT2-Link banco soglia-dB (AWGN, SNR in banda 2500 Hz)\n");
  std::printf ("# trials/punto=%d seed=%u profile=%s snr=%g..%g step=%g budget_ms=%d w2300_bytes=%d vary_payload=%d deep=%d\n",
               trials, baseSeed,
               profileFilter.empty () ? "all" : profileFilter.c_str (),
               maxSnr / 100.0, minSnr / 100.0, step / 100.0, gW2300MaxDecodeMillis,
               payloadBytes, int (varyPayload), int (gW2300Deep));
  std::printf ("profilo,snr_db,successi,prove,rate,errati,p50_ms,p95_ms\n");

  bool matched = false;
  bool failed = false;
  for (ProfileBench const& bench : benches)
    {
      if (!profileFilter.empty () && profileFilter != "all" && profileFilter != bench.name)
        {
          continue;
        }
      matched = true;
      Frame const frame = makeTestFrame (bench.profile, bench.payloadBytes);
      std::string error;
      std::vector<float> const wave = bench.generate (frame, &error);
      if (wave.empty ())
        {
          std::fprintf (stderr, "[%s] GENERATE-FAILED %s\n", bench.name.c_str (),
                        error.c_str ());
          failed = true;
          continue;
        }
      double const signalPower = meanPower (wave);
      double const durationS =
          static_cast<double> (wave.size ()) / kSampleRate;
      std::fprintf (stderr, "[%s] burst %.5fs, payload %zuB, Psig %.4g\n",
                    bench.name.c_str (), durationS, bench.payloadBytes,
                    signalPower);

      auto measure = [&] (DecodeStats& stats, double snrDb, unsigned seed) {
        std::mt19937 rng (seed);
        Frame expected = frame;
        std::vector<float> varied;
        if (varyPayload)
          {
            std::mt19937 payloadRng (seed ^ 0x27a025u);
            for (auto& byte : expected.payload)
              byte = static_cast<std::uint8_t> (payloadRng ());
            expected.sequence = static_cast<std::uint16_t> (payloadRng ());
            varied = bench.generate (expected, &error);
            if (varied.empty ())
              failed = true;
          }
        std::vector<float> const buffer = varyPayload
            ? buildTrialBuffer (varied, meanPower (varied), snrDb, rng)
            : buildTrialBuffer (wave, signalPower, snrDb, rng);
        Frame decoded;
        std::string decodeError;
        auto const start = std::chrono::steady_clock::now ();
        bool const ok = bench.decode (buffer, &decoded, &decodeError);
        auto const elapsed = std::chrono::steady_clock::now () - start;
        stats.elapsedMs.push_back (std::chrono::duration<double, std::milli> (elapsed).count ());
        if (ok)
          {
            if (sameFrame (expected, decoded))
              ++stats.successes;
            else
              ++stats.wrongFrames;
          }
      };

      // Pre-check di sanita' del banco separato dallo sweep.
      {
        DecodeStats sanity;
        measure (sanity, 60.0, baseSeed + 999983u);
        sanity.report (bench.name, 60.0);
        if (!sanity.successes)
          {
            std::fprintf (stderr, "[%s] SANITY FAIL (+60 dB)\n", bench.name.c_str ());
            failed = true;
          }
      }

      double previousSnr = 0.0;
      double previousRate = -1.0;
      double threshold50 = 0.0;
      bool foundThreshold = false;
      int weakPoints = 0;
      bool reachedHalf = false;
      bool belowHalf = false;

      for (std::int64_t snr = maxSnr; snr >= minSnr; snr -= step)
        {
          double const snrDb = snr / 100.0;
          DecodeStats stats;
          for (int trial = 0; trial < trials; ++trial)
            {
              unsigned const seed = baseSeed + static_cast<unsigned> (snr)
                  + static_cast<unsigned> (trial) * 7919u
                  + static_cast<unsigned> (bench.payloadBytes) * 104729u;
              measure (stats, snrDb, seed);
            }
          double const rate = stats.report (bench.name, snrDb);
          failed |= stats.wrongFrames != 0;
          reachedHalf |= rate >= 0.5;
          belowHalf |= rate < 0.5;

          if (!foundThreshold && previousRate >= 0.5 && rate < 0.5)
            {
              // interpolazione lineare del punto 50% tra i due SNR
              double const span = previousRate - rate;
              double const frac = span > 0.0 ? (previousRate - 0.5) / span : 0.5;
              threshold50 = previousSnr + (snrDb - previousSnr) * frac;
              foundThreshold = true;
            }
          previousSnr = snrDb;
          previousRate = rate;

          if (rate < 0.10)
            {
              ++weakPoints;
              if (argc <= 4 && weakPoints >= 2)
                {
                  break;  // il decoder e' morto: inutile scendere ancora
                }
            }
          else
            {
              weakPoints = 0;
            }
        }

      if (foundThreshold)
        {
          std::printf ("## %s: soglia 50%% = %.1f dB (2500 Hz)\n",
                       bench.name.c_str (), threshold50);
        }
      else
        {
          char const* result = !reachedHalf ? "sempre sotto il 50%"
              : !belowHalf ? "sempre almeno al 50%" : "andamento non monotono";
          std::printf ("## %s: soglia non stimata, %s nei punti misurati (%g..%g dB)\n",
                       bench.name.c_str (), result, maxSnr / 100.0, previousSnr);
        }
      std::fflush (stdout);
    }

  if (!matched)
    {
      std::fprintf (stderr, "Profilo sconosciuto: %s\n", profileFilter.c_str ());
      return 2;
    }
  return failed ? 1 : 0;
}
