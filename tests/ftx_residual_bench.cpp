// FT2 and FT4: does a second search of the slot find more stations after all the
// decoded signals have been estimated together and what is left has been weighted
// by its own noise? Works outside the decoders, on their public entry points.
//
//   ftx_residual_bench 2|4 [options] slot.wav ...
//   ftx_residual_bench 2|4 [options] --raw start_seconds count recording.wav
//     --rounds N    further joint estimates after the first (default 2)
//     --plan "..."  searches: block_ms/band_hz, 0/0 = no weighting, a*b = two scales
//     --pre a/b     weight the received audio before the ordinary decode
//     --depth N     decoding depth (default 3)
//     --clean out.wav  the FT4 slots one after the other, without what decodes:
//                   real band noise for the FT2 streaming bench
//     --votes       print what each search finds by itself, also when another found it
//     --placebo     apply the weights reversed in time
//     --reverse     search the residual reversed in time: every added decode is
//                   then a false one, found next to real leftovers and real noise
//     --mix "snr.." each file is a real FT4 slot: remove what decodes, add eight
//                   stations with known messages at every SNR (dB in 2500 Hz)
//
// Prints one line per message: slot, pass (0 = ordinary decode, 1.. = search of
// the plan), SNR, DT, frequency, AP type, quality, message.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <numeric>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <QCoreApplication>
#include <QString>
#include <fftw3.h>

#include "Modulator/FtxMessageEncoder.hpp"
#include "Modulator/FtxWaveformGenerator.hpp"

extern "C"
{
  void ftx_ft4_decode_c (short const*, int*, int*, int*, int*, int*, int*, int*,
                         char const*, char const*, float[], int[], float[], float[],
                         int[], float[], signed char[], char[], int*, size_t, size_t, size_t);
  void ftx_ft2_async_decode_stage7_c (short const*, int*, int*, int*, int*, int*, int*,
                                      char const*, char const*, int*, float*, float*, int*,
                                      float*, signed char*, char*, int*);
  void ftx_ft4_set_slot_ms_c (long long);
  void ftx_subtract_ft2_c (float*, int const*, float, float);
  void ftx_subtract_ft4_c (float*, int const*, float, float);
  int ftx_ft2_message77_to_itone_c (signed char const*, int*); // FT2 and FT4 share the frame
}

namespace
{
constexpr int kRate = 12000, kLines = 100, kChars = 37, kBits = 77;

struct Row
{
  int snr {}, nap {};
  float dt {}, hz {}, qual {};
  std::array<signed char, kBits> bits {};
  std::string text;
};

struct Mode
{
  int id, samples, tones;
  double period;
  int depth {3};
};

std::vector<Row> decode (Mode const& mode, std::vector<short> const& audio)
{
  float syncs[kLines] {}, dts[kLines] {}, freqs[kLines] {}, quals[kLines] {};
  int snrs[kLines] {}, naps[kLines] {}, nout = 0;
  std::vector<signed char> bits (kLines * kBits);
  std::vector<char> text (kLines * kChars, ' ');
  int progress = 0, nfqso = 1500, nfa = 200, nfb = 4000, depth = mode.depth, cq = 0, contest = 0;
  char const blank[13] = "            ";
  if (mode.id == 4)
    ftx_ft4_decode_c (audio.data (), &progress, &nfqso, &nfa, &nfb, &depth, &cq, &contest, blank, blank,
                      syncs, snrs, dts, freqs, naps, quals, bits.data (), text.data (), &nout, 12, 12, kChars);
  else
    ftx_ft2_async_decode_stage7_c (audio.data (), &progress, &nfqso, &nfa, &nfb, &depth, &contest, blank, blank,
                                   snrs, dts, freqs, naps, quals, bits.data (), text.data (), &nout);
  std::vector<Row> rows;
  for (int i = 0; i < std::min (nout, kLines); ++i)
    {
      Row row;
      row.snr = snrs[i]; row.nap = naps[i]; row.dt = dts[i]; row.hz = freqs[i]; row.qual = quals[i];
      std::copy_n (bits.data () + i * kBits, kBits, row.bits.begin ());
      row.text.assign (text.data () + i * kChars, kChars);
      row.text.erase (row.text.find_last_not_of (' ') + 1);
      rows.push_back (row);
    }
  return rows;
}

void subtract (Mode const& mode, float* audio, int const* tones, Row const& row)
{
  if (mode.id == 4) ftx_subtract_ft4_c (audio, tones, row.hz, row.dt + .5f);
  else ftx_subtract_ft2_c (audio, tones, row.hz, row.dt + .5f);
}

// The noise power of the residual over time, per band (0 = the whole band).
struct NoiseGain
{
  int block {1}, band {0};
  std::vector<std::vector<double>> gain; // one list of blocks per band

  // measure: set the gains from x, as (typical / power) to the given exponent.
  // Otherwise apply the gains measured before.
  void run (std::vector<float>& x, bool measure, double exponent, bool placebo)
  {
    int const size = int (x.size ()), count = (size + block - 1) / block;
    size_t part = 0;
    auto const flatten = [&] (std::vector<float>& y) {
      if (measure)
        {
          std::vector<double> power (static_cast<size_t> (count)), g (static_cast<size_t> (count), 1.);
          for (int b = 0; b < count; ++b)
            {
              int const from = b * block, to = std::min (size, from + block);
              double sum = 0;
              for (int i = from; i < to; ++i) sum += double (y[size_t (i)]) * y[size_t (i)];
              power[size_t (b)] = sum / std::max (1, to - from);
            }
          std::vector<double> sorted = power;
          std::nth_element (sorted.begin (), sorted.begin () + count / 2, sorted.end ());
          double const typical = sorted[size_t (count / 2)];
          if (typical > 0)
            for (int b = 0; b < count; ++b)
              g[size_t (b)] = std::pow (std::clamp (typical / std::max (power[size_t (b)], typical * 1e-6), 0., 2.), exponent);
          if (placebo) std::reverse (g.begin (), g.end ());
          gain.push_back (g);
        }
      std::vector<double> const& g = gain[part++];
      for (int i = 0; i < size; ++i)
        {
          double const at = (i + .5) / block - .5;
          int const b = std::clamp (int (std::floor (at)), 0, count - 1), next = std::min (count - 1, b + 1);
          double const mix = std::clamp (at - b, 0., 1.);
          y[size_t (i)] *= float (g[size_t (b)] * (1 - mix) + g[size_t (next)] * mix);
        }
    };
    if (band <= 0) { flatten (x); return; }
    int const bins = size / 2 + 1;
    std::vector<std::complex<float>> spectrum (static_cast<size_t> (bins)), piece (static_cast<size_t> (bins));
    std::vector<float> work = x, sum (x.size (), 0.f);
    fftwf_plan forward = fftwf_plan_dft_r2c_1d (size, work.data (), reinterpret_cast<fftwf_complex*> (spectrum.data ()), FFTW_ESTIMATE);
    fftwf_execute (forward);
    fftwf_plan back = fftwf_plan_dft_c2r_1d (size, reinterpret_cast<fftwf_complex*> (piece.data ()), work.data (), FFTW_ESTIMATE);
    double const hz = double (kRate) / size;
    for (double centre = 0; centre <= 5000; centre += band)
      {
        for (int k = 0; k < bins; ++k)
          piece[size_t (k)] = spectrum[size_t (k)] * float (std::max (0., 1 - std::abs (k * hz - centre) / band) / size);
        fftwf_execute (back);
        std::vector<float> y = work;
        flatten (y);
        for (size_t i = 0; i < x.size (); ++i) sum[i] += y[i];
      }
    fftwf_destroy_plan (forward);
    fftwf_destroy_plan (back);
    x = sum;
  }
};

// "160/200": divide by the noise power of 160 ms blocks in 200 Hz bands.
// "5/0*160/200": several scales at once. Each one brings the noise to the same
// level (square root of the power); then all the gains are applied once more,
// so that the total is again one over the noise power.
void weight (std::vector<float>& audio, std::string const& step, bool placebo)
{
  std::vector<NoiseGain> scales;
  std::istringstream parts (step);
  std::string part;
  while (std::getline (parts, part, '*'))
    {
      int ms = 0, band = 0;
      std::sscanf (part.c_str (), "%d/%d", &ms, &band);
      if (ms > 0) scales.push_back ({ms * kRate / 1000, band, {}});
    }
  bool const single = scales.size () == 1;
  for (NoiseGain& scale : scales) scale.run (audio, true, single ? 1. : .5, placebo);
  if (!single) for (NoiseGain& scale : scales) scale.run (audio, false, 0, false);
}

std::vector<short> quantise (std::vector<float> const& audio)
{
  double sum = 0;
  float peak = 0;
  for (float v : audio) { sum += double (v) * v; peak = std::max (peak, std::fabs (v)); }
  double const rms = std::sqrt (sum / audio.size ());
  // Enough level to make rounding irrelevant, without clipping.
  double const scale = rms > 0 ? std::min (2000. / rms, 32000. / peak) : 1;
  std::vector<short> out (audio.size ());
  for (size_t i = 0; i < audio.size (); ++i) out[i] = short (std::lround (audio[i] * scale));
  return out;
}

std::vector<short> read_wav (std::string const& path)
{
  std::ifstream file (path, std::ios::binary);
  std::vector<char> bytes ((std::istreambuf_iterator<char> (file)), {});
  std::string const tag = "data";
  auto const at = std::search (bytes.begin (), bytes.end (), tag.begin (), tag.end ());
  if (at == bytes.end ()) { std::fprintf (stderr, "not a WAV file: %s\n", path.c_str ()); std::exit (2); }
  size_t const from = size_t (at - bytes.begin ()) + 8;
  std::vector<short> samples ((bytes.size () - from) / 2);
  std::memcpy (samples.data (), bytes.data () + from, samples.size () * 2);
  return samples;
}
}

namespace
{
// The slot, its decodes, and everything estimated together: dd is what is left.
struct Search
{
  Mode mode;
  std::vector<float> dd;
  std::vector<Row> rows;
  std::set<std::string> seen;
  struct Fit { std::vector<int> tones; std::vector<float> wave; };
  std::vector<Fit> fits;
  double msPlain = 0;
  bool votes = false;

  void refit (int passes)
  {
    for (size_t i = fits.size (); i < rows.size (); ++i)
      {
        std::vector<int> tones (static_cast<size_t> (mode.tones));
        if (!ftx_ft2_message77_to_itone_c (rows[i].bits.data (), tones.data ())) tones.clear ();
        fits.push_back ({tones, {}});
      }
    std::vector<int> order (rows.size ());
    std::iota (order.begin (), order.end (), 0);
    std::stable_sort (order.begin (), order.end (), [&] (int a, int b) { return rows[a].snr > rows[b].snr; });
    for (int pass = 0; pass < passes; ++pass)
      for (int i : order)
        {
          if (int (fits[i].tones.size ()) < mode.tones) continue;
          for (size_t k = 0; k < fits[i].wave.size (); ++k) dd[k] += fits[i].wave[k];
          std::vector<float> const before = dd;
          subtract (mode, dd.data (), fits[i].tones.data (), rows[i]);
          fits[i].wave.resize (dd.size ());
          for (size_t k = 0; k < dd.size (); ++k) fits[i].wave[k] = before[k] - dd[k];
        }
  }

  // Ordinary decode, then the searches of the plan; found (pass, row) for each new message.
  template <typename Found>
  void run (std::vector<short> const& audio, std::string const& plan, int rounds, bool placebo, bool reverse, Found&& found)
  {
    auto const t0 = std::chrono::steady_clock::now ();
    std::vector<Row> const plain = decode (mode, audio);
    msPlain = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now () - t0).count ();
    for (Row const& row : plain)
      if (seen.insert (row.text).second) { found (0, row); rows.push_back (row); }
    dd.assign (audio.begin (), audio.end ());
    if (plan.empty ()) return;
    refit (rounds + 1);
    std::set<std::string> const ordinary = seen;
    std::istringstream steps (plan);
    std::string step;
    for (int pass = 1; steps >> step; ++pass)
      {
        bool const again = step[0] == 'R';
        if (again) { step.erase (0, 1); if (fits.size () < rows.size ()) refit (2); }
        std::vector<float> residual = dd;
        weight (residual, step, placebo);
        if (reverse) std::reverse (residual.begin (), residual.end ());
        for (Row const& row : decode (mode, quantise (residual)))
          if (votes ? !ordinary.count (row.text) : seen.insert (row.text).second)
            {
              found (pass, row);
              if (!reverse && !votes) rows.push_back (row);
            }
      }
  }
};

std::string call (std::mt19937& rng)
{
  static char const* prefixes[] = {"K", "W", "DL", "F", "G", "EA", "I", "JA", "PY", "SP", "OK", "UA"};
  std::string s = prefixes[rng () % 12];
  s += static_cast<char> ('0' + rng () % 10);
  for (int i = 0; i < 3; ++i) s += static_cast<char> ('A' + rng () % 26);
  return s;
}

// Mean noise power in 2500 Hz, from the spectrum between 300 and 2700 Hz.
double noise_power (std::vector<float> const& x)
{
  int const size = int (x.size ()), bins = size / 2 + 1;
  std::vector<float> work = x;
  std::vector<std::complex<float>> spectrum (static_cast<size_t> (bins));
  fftwf_plan plan = fftwf_plan_dft_r2c_1d (size, work.data (), reinterpret_cast<fftwf_complex*> (spectrum.data ()), FFTW_ESTIMATE);
  fftwf_execute (plan);
  fftwf_destroy_plan (plan);
  double const hz = double (kRate) / size;
  double sum = 0;
  for (int k = int (300 / hz); k < int (2700 / hz); ++k) sum += std::norm (spectrum[static_cast<size_t> (k)]);
  return 2 * sum / (double (size) * size) * 2500. / 2400.;
}

int mix (Mode const& mode, std::vector<std::string> const& files, std::string const& levels, std::string const& plan, int rounds)
{
  Mode const source {4, 72576, 103, 7.5, 3};
  struct Count { int sent = 0, plain = 0, added = 0, wrong = 0, wrongAdded = 0; };
  std::vector<double> snrs;
  { std::istringstream in (levels); double v; while (in >> v) snrs.push_back (v); }
  std::vector<Count> counts (snrs.size ());
  std::mt19937 rng (20261230);
  std::uniform_real_distribution<double> uni;
  for (std::string const& path : files)
    {
      std::vector<short> slot = read_wav (path);
      slot.resize (size_t (source.samples));
      Search clean {source, {}, {}, {}, {}};
      clean.run (slot, "0/0 160/200 5/0", 2, false, false, [] (int, Row const&) {});
      clean.refit (2);
      std::vector<float> noise = clean.dd;
      noise.resize (size_t (mode.samples));
      double const power = noise_power (noise);
      for (size_t level = 0; level < snrs.size (); ++level)
        {
          std::vector<float> x = noise;
          std::set<std::string> truth;
          double const amp = std::sqrt (2 * std::pow (10., snrs[level] / 10) * power);
          for (int k = 0; k < 8; ++k)
            {
              std::string const text = call (rng) + " " + call (rng) + " JN" + std::to_string (10 + rng () % 90);
              QString const message = QString::fromStdString (text);
              auto const enc = mode.id == 4 ? decodium::txmsg::encodeFt4 (message) : decodium::txmsg::encodeFt2 (message);
              if (!enc.ok) continue;
              float const hz = float (400 + 280 * k + 60 * uni (rng));
              auto const wave = mode.id == 4
                  ? decodium::txwave::generateFt4Wave (enc.tones.constData (), enc.tones.size (), 576, kRate, hz)
                  : decodium::txwave::generateFt2Wave (enc.tones.constData (), enc.tones.size (), 288, kRate, hz);
              int const start = int ((mode.id == 4 ? .3 + .5 * uni (rng) : .1 + .9 * uni (rng)) * kRate);
              for (int i = 0; i < wave.size () && start + i < mode.samples; ++i)
                x[size_t (start + i)] += float (amp * wave[i]);
              truth.insert (text);
            }
          Count& c = counts[level];
          c.sent += int (truth.size ());
          Search search {mode, {}, {}, {}, {}};
          search.run (quantise (x), plan, rounds, false, false, [&] (int pass, Row const& row) {
            if (truth.count (row.text)) ++(pass ? c.added : c.plain); else ++(pass ? c.wrongAdded : c.wrong);
          });
        }
    }
  for (size_t level = 0; level < snrs.size (); ++level)
    std::printf ("mix %.1f sent %d plain %d added %d other %d otherAdded %d\n", snrs[level], counts[level].sent,
                 counts[level].plain, counts[level].added, counts[level].wrong, counts[level].wrongAdded);
  return 0;
}
}

int main (int argc, char** argv)
{
  QCoreApplication app (argc, argv);
  if (argc < 3) { std::fprintf (stderr, "usage: ftx_residual_bench 2|4 [options] slot.wav ...\n"); return 2; }
  Mode mode = std::atoi (argv[1]) == 4 ? Mode {4, 72576, 103, 7.5, 3} : Mode {2, 45000, 103, 3.75, 3};
  int rounds = 2, rawCount = 0;
  double rawStart = 0;
  bool placebo = false, reverse = false, votes = false;
  std::string plan = "0/0 160/200 5/0", levels, pre, cleanTo;
  std::vector<std::string> files;
  for (int i = 2; i < argc; ++i)
    {
      std::string const arg = argv[i];
      if (arg == "--rounds" && i + 1 < argc) rounds = std::atoi (argv[++i]);
      else if (arg == "--plan" && i + 1 < argc) plan = argv[++i];
      else if (arg == "--mix" && i + 1 < argc) levels = argv[++i];
      else if (arg == "--pre" && i + 1 < argc) pre = argv[++i];
      else if (arg == "--depth" && i + 1 < argc) mode.depth = std::atoi (argv[++i]);
      else if (arg == "--clean" && i + 1 < argc) cleanTo = argv[++i];
      else if (arg == "--votes") votes = true;
      else if (arg == "--placebo") placebo = true;
      else if (arg == "--reverse") reverse = true;
      else if (arg == "--raw" && i + 2 < argc) { rawStart = std::atof (argv[++i]); rawCount = std::atoi (argv[++i]); }
      else files.push_back (arg);
    }

  struct Slot { std::string name; std::vector<short> audio; };
  std::vector<Slot> periods;
  for (std::string const& path : files)
    {
      std::vector<short> const samples = read_wav (path);
      std::string name = path.substr (path.find_last_of ("/\\") + 1);
      name = name.substr (0, name.find_last_of ('.'));
      if (!rawCount)
        {
          periods.push_back ({name, samples});
          periods.back ().audio.resize (size_t (mode.samples));
          continue;
        }
      for (int k = 0; k < rawCount; ++k)
        {
          size_t const from = size_t (std::llround ((rawStart + k * mode.period) * kRate));
          if (from + size_t (mode.samples) > samples.size ()) break;
          periods.push_back ({"s" + std::to_string (k), {samples.begin () + long (from), samples.begin () + long (from) + mode.samples}});
        }
    }

  if (!levels.empty ()) return mix (mode, files, levels, plan, rounds);
  if (!cleanTo.empty ())
    {
      std::vector<short> track;
      for (std::string const& path : files)
        {
          std::vector<short> slot = read_wav (path);
          slot.resize (std::clamp (slot.size (), size_t (mode.samples), size_t (mode.period * kRate)));
          Search search {mode, {}, {}, {}, {}};
          search.run ({slot.begin (), slot.begin () + mode.samples}, plan, rounds, false, false, [] (int, Row const&) {});
          search.refit (2);
          for (int i = 0; i < mode.samples; ++i)
            slot[size_t (i)] = short (std::lround (std::clamp (search.dd[size_t (i)], -32000.f, 32000.f)));
          track.insert (track.end (), slot.begin (), slot.end ());
        }
      std::uint32_t const bytes = std::uint32_t (track.size () * 2), rate = kRate, byteRate = kRate * 2, format = 16, riff = bytes + 36;
      std::uint16_t const pcm = 1, channels = 1, align = 2, depth = 16;
      std::ofstream out (cleanTo, std::ios::binary);
      auto const put = [&] (auto const& v) { out.write (reinterpret_cast<char const*> (&v), sizeof v); };
      out << "RIFF"; put (riff); out << "WAVEfmt "; put (format); put (pcm); put (channels); put (rate); put (byteRate);
      put (align); put (depth); out << "data"; put (bytes);
      out.write (reinterpret_cast<char const*> (track.data ()), bytes);
      return out ? 0 : 1;
    }

  int total = 0, added = 0;
  double msBase = 0, msExtra = 0;
  for (Slot const& slot : periods)
    {
      using clock = std::chrono::steady_clock;
      auto const t0 = clock::now ();
      Search search {mode, {}, {}, {}, {}};
      std::vector<short> audio = slot.audio;
      if (!pre.empty ())
        {
          std::vector<float> x (audio.begin (), audio.end ());
          weight (x, pre, false);
          audio = quantise (x);
        }
      search.votes = votes;
      // "date_hhmmss": the whole-message memory of FT4 needs the time of the slot.
      if (size_t const at = slot.name.find ('_'); at != std::string::npos && slot.name.size () >= at + 7)
        {
          int const t = std::atoi (slot.name.substr (at + 1, 6).c_str ());
          ftx_ft4_set_slot_ms_c ((t / 10000 * 3600LL + t / 100 % 100 * 60 + t % 100) * 1000);
        }
      search.run (audio, plan, rounds, placebo, reverse, [&] (int pass, Row const& row) {
        ++(pass ? added : total);
        std::printf ("%s %d %d %.2f %.1f %d %.2f %s\n", slot.name.c_str (), pass, row.snr, double (row.dt),
                     double (row.hz), row.nap, double (row.qual), row.text.c_str ());
      });
      msBase += search.msPlain;
      msExtra += std::chrono::duration<double, std::milli> (clock::now () - t0).count () - search.msPlain;
      std::fflush (stdout);
    }
  std::printf ("# periods %zu ordinary %d added %d ms %.0f + %.0f\n", periods.size (), total, added,
               msBase / std::max<size_t> (1, periods.size ()), msExtra / std::max<size_t> (1, periods.size ()));
}
