// FT4 decode rate against known truth: many stations per slot, distinct
// callsigns, one SNR (2500 Hz reference) per run.
//   ft4_snr_bench <snr_db> <periods> <stations> <seed> [depth] [fading_hz] [tilt_db] [repeat]
// stations = 0 measures false decodes on noise only.
// repeat: each period first decodes a strong slot (0 dB), then the measured one:
//   1 the same stations repeat their message   2 noise only
//   3 same stations, another message           4 other stations, other messages
// Modes 2 to 4 count false recognitions.
// tilt_db is the drop at both edges of the receiver passband (SSB filter).
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <set>
#include <string>
#include <vector>

#include <QByteArray>
#include <QString>

#include "Modulator/FtxMessageEncoder.hpp"
#include "Modulator/FtxWaveformGenerator.hpp"

extern "C" void ftx_ft4_forget_band_c ();
extern "C" void ftx_ft4_set_slot_ms_c (long long milliseconds);
extern "C" void ftx_ft4_decode_c (short const*, int*, int*, int*, int*, int*, int*, int*,
                                  char const*, char const*, float[], int[], float[], float[],
                                  int[], float[], signed char[], char[], int*, size_t, size_t, size_t);

namespace
{
  constexpr int kRate = 12000, kSamples = 72576, kLines = 100, kChars = 37;

  std::string call (std::mt19937& rng)
  {
    auto letter = [&] { return static_cast<char> ('A' + rng () % 26); };
    static char const* prefixes[] = {"K", "W", "DL", "F", "G", "EA", "I", "JA", "PY", "SP", "OK", "UA"};
    std::string s = prefixes[rng () % 12];
    s += static_cast<char> ('0' + rng () % 10);
    for (int i = 0; i < 3; ++i) s += letter ();
    return s;
  }
}

namespace
{
  struct Station { std::string from, to; int grid; bool cq; double f; int start; };
  std::string text_of (Station const& s, bool changed)
  {
    if (changed) return s.to + " " + s.from + " R-" + (s.grid % 24 < 9 ? "0" : "") + std::to_string (s.grid % 24 + 1);
    return (s.cq ? "CQ " + s.from : s.to + " " + s.from) + " JN" + std::to_string (s.grid);
  }
}

int main (int argc, char** argv)
{
  if (argc < 5) { std::fprintf (stderr, "usage: ft4_snr_bench snr periods stations seed [depth] [fading_hz] [tilt_db] [repeat]\n"); return 2; }
  double const snr = std::atof (argv[1]);
  int const periods = std::atoi (argv[2]), perSlot = std::atoi (argv[3]);
  std::mt19937 rng (static_cast<unsigned> (std::atoi (argv[4])));
  int depth = argc > 5 ? std::atoi (argv[5]) : 3;
  double const fading = argc > 6 ? std::atof (argv[6]) : 0.0;
  double const tilt = argc > 7 ? std::atof (argv[7]) : 0.0;
  int const repeat = argc > 8 ? std::atoi (argv[8]) : 0;
  std::normal_distribution<double> gauss;
  std::uniform_real_distribution<double> uni;
  double const pi = std::acos (-1.0);

  auto stations = [&] {
    std::vector<Station> list;
    double const step = perSlot > 0 ? 2400.0 / perSlot : 0.0;
    for (int k = 0; k < perSlot; ++k)
      {
        Station s;
        s.from = call (rng); s.to = call (rng); s.grid = 10 + rng () % 90; s.cq = rng () % 3 == 0;
        s.f = 350.0 + step * (k + 0.8 * (uni (rng) - 0.5) * std::max (0.0, 1.0 - 90.0 / step));
        s.start = static_cast<int> ((0.5 + 0.6 * (uni (rng) - 0.5)) * kRate);
        list.push_back (s);
      }
    return list;
  };
  auto render = [&] (std::vector<Station> const& list, double db, bool changed, std::set<std::string>& truth) {
    std::vector<double> x (kSamples);
    for (double& v : x) v = gauss (rng);
    // Unit noise variance: N0 = 1/6000 per Hz, so P = snr * 2500/6000.
    double const amp = std::sqrt (2.0 * std::pow (10.0, db / 10.0) * 2500.0 / 6000.0);
    for (Station const& s : list)
      {
        std::string const text = text_of (s, changed);
        auto const enc = decodium::txmsg::encodeFt4 (QString::fromStdString (text));
        if (!enc.ok) continue;
        auto const wave = decodium::txwave::generateFt4Wave (enc.tones.constData (), enc.tones.size (), 576, kRate, static_cast<float> (s.f));
        // Two Rayleigh-like paths: a slow amplitude beat of the given width.
        double const p1 = 2 * pi * uni (rng), p2 = 2 * pi * uni (rng);
        for (int i = 0; i < wave.size () && s.start + i < kSamples; ++i)
          {
            double const t = double (i) / kRate;
            double const g = fading > 0
                ? std::fabs (std::cos (pi * fading * t + p1) + 0.4 * std::cos (pi * 0.37 * fading * t + p2)) * 1.32 : 1.0;
            if (s.start + i >= 0) x[s.start + i] += amp * g * wave[i];
          }
        truth.insert (text);
      }
    // First-order high-pass at 700 Hz and low-pass at 2200 Hz, repeated.
    double const a = std::exp (-2 * pi * 700 / kRate), b = 1 - std::exp (-2 * pi * 2200 / kRate);
    for (int r = 0; r < static_cast<int> (std::lround (tilt / 6.0)); ++r)
      {
        double px = 0, y = 0, l = 0;
        for (double& v : x) { y = a * (y + v - px); px = v; l += b * (y - l); v = l; }
      }
    double rms = 0;
    for (double v : x) rms += v * v;
    rms = std::sqrt (rms / kSamples);
    std::vector<short> pcm (kSamples);
    for (int i = 0; i < kSamples; ++i) pcm[i] = static_cast<short> (std::clamp (x[i] / rms * 1000.0, -32767.0, 32767.0));
    return pcm;
  };
  double ms = 0;
  auto decode = [&] (std::vector<short> const& pcm) {
    int progress = 0, nfqso = 1500, nfa = 200, nfb = 3000, cqonly = 0, contest = 0, nout = 0;
    std::array<char, 12> my, his; my.fill (' '); his.fill (' ');
    std::vector<float> sync (kLines), dt (kLines), freq (kLines), qual (kLines);
    std::vector<int> snrs (kLines), nap (kLines);
    std::vector<signed char> bits (77 * kLines);
    std::vector<char> text (kLines * kChars, ' ');
    auto const t0 = std::chrono::steady_clock::now ();
    ftx_ft4_decode_c (pcm.data (), &progress, &nfqso, &nfa, &nfb, &depth, &cqonly, &contest, my.data (), his.data (),
                      sync.data (), snrs.data (), dt.data (), freq.data (), nap.data (), qual.data (), bits.data (),
                      text.data (), &nout, my.size (), his.size (), text.size ());
    ms += std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now () - t0).count ();
    std::set<std::string> seen;
    for (int i = 0; i < std::min (nout, kLines); ++i)
      seen.insert ((nap[i] == 8 ? "*" : "") + QByteArray (text.data () + i * kChars, kChars).trimmed ().toStdString ());
    return seen;
  };

  int sent = 0, good = 0, bad = 0, recognised = 0, tested = 0;
  std::set<std::string> falseTexts;
  for (int slot = 0; slot < periods; ++slot)
    {
      std::vector<Station> list = stations ();
      std::set<std::string> truth;
      if (repeat)
        {
          std::set<std::string> ignored;
          ftx_ft4_forget_band_c ();
          ftx_ft4_set_slot_ms_c (0);
          tested += static_cast<int> (decode (render (list, 0.0, false, ignored)).size ());
          ms = 0;
          if (repeat == 2) list.clear ();
          if (repeat == 4) list = stations ();
          ftx_ft4_set_slot_ms_c (15000);   // the next turn of the same stations
        }
      std::vector<short> const pcm = render (list, snr, repeat == 3, truth);
      sent += static_cast<int> (truth.size ());
      for (std::string m : decode (pcm))
        {
          bool const known = m[0] == '*';
          if (known) m.erase (0, 1);
          if (truth.count (m)) { ++good; recognised += known; }
          else { ++bad; falseTexts.insert ((known ? "*" : "") + m); }
        }
    }
  std::printf ("snr %.1f sent %d good %d (%.1f%%) recognised %d tested %d false %d last-slot ms %.0f\n", snr, sent, good,
               sent ? 100.0 * good / sent : 0.0, recognised, tested, bad, ms / (repeat ? 1 : std::max (1, periods)));
  int shown = 0;
  for (auto const& m : falseTexts) if (shown++ < 4) std::printf ("  false: %s\n", m.c_str ());
}
