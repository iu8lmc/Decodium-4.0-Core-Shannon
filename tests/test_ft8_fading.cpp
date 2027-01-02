// The FT8 round that follows a fading signal (ftx_ft8_fading_*_c in
// Detector/FtxBitmetrics.cpp): the timing it finds, how much a right and a
// wrong word explain of the frame, and the messages that the decoder gets out
// of a fading channel, which the constant-amplitude tracker mostly misses
// (DECODIUM_FT8_FADING=0 makes that test fail).

#include <QtTest>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <random>
#include <string>
#include <vector>

#include "Detector/FtxResidualSearch.hpp"

extern "C"
{
  int ftx_encode_ft8_candidate_c (char const* message37, char* msgsent_out, int* itone_out,
                                  signed char* codeword_out);
  void ftx_prepare_ft8_ap_c (char const mycall[12], char const hiscall[12], int ncontest,
                             int* apsym, int* aph10);
  void ftx_ft8_stage4_reset_c ();
  int superldpc_active_tier_c ();
  void ftx_ft8_decode_candidate_stage4_c (
      float* dd0, int* newdat, int* nQSOProgress, int* nfqso, int* nftx, int* ndepth,
      int* nzhsym, int* lapon, int* lapcqonly, int* napwid, int* lsubtract,
      int* nagain, int* ncontest, int* imetric, char const* mycall12,
      char const* hiscall12, float const* candidate_values, float const* sbase,
      int* sbase_size, int const* apsym, int const* aph10, float* sync, float* f1,
      float* xdt, float* xbase, int* nharderrors, float* dmin, int* nbadcrc,
      int* ipass, int* iaptype, char* msg37, float* xsnr, int* itone,
      signed char* message77_out);
  int ftx_ft8_fading_align_c (std::complex<float> const* cd0, int np2, int ibest, float min_esn0,
                              std::complex<float>* cs, float* info);
  int ftx_ft8_fading_metrics_c (std::complex<float> const* cs, float scale, float const* la,
                                float* llr, float* info);
  float ftx_ft8_fading_information_c (std::complex<float> const* cs, signed char const* codeword,
                                      float unknown);
}

namespace
{
  constexpr int kRate {12000};
  constexpr int kSamples {180000};
  constexpr int kSymbols {79};
  constexpr double kTurn {6.283185307179586};

  struct Word
  {
    std::string text;
    std::array<int, kSymbols> tones {};
    std::array<signed char, 174> bits {};
  };

  Word encoded (std::string text)
  {
    Word word;
    word.text = text;
    text.resize (37, ' ');
    std::array<char, 37> sent {};
    ftx_encode_ft8_candidate_c (text.data (), sent.data (), word.tones.data (), word.bits.data ());
    return word;
  }

  // The same numbers with any standard library, unlike std::normal_distribution.
  // Calls stay in separate statements: the order inside an expression is free.
  class Random
  {
  public:
    explicit Random (unsigned seed) : m_generator {seed} {}
    double uniform () { return (static_cast<double> (m_generator ()) + 0.5) / 4294967296.0; }
    int below (int limit) { return static_cast<int> (uniform () * limit); }
    std::complex<double> normal ()      // unit variance on each axis
    {
      double const radius = std::sqrt (-2.0 * std::log (uniform ()));
      return std::polar (radius, kTurn * uniform ());
    }
  private:
    std::mt19937 m_generator;
  };

  std::string call (Random& random)
  {
    static char const* const prefix[] {"K", "W", "DL", "F", "EA", "IK", "JA", "SP", "G", "ON", "PA", "OH", "SM", "LZ"};
    std::string result = prefix[random.below (14)];
    result += static_cast<char> ('0' + random.below (10));
    for (int i = 0; i < 3; ++i) result += static_cast<char> ('A' + random.below (26));
    return result;
  }

  Word report (Random& random)
  {
    std::string const to = call (random);
    std::string const from = call (random);
    bool const roger = random.below (2) != 0;
    return encoded (to + " " + from + (roger ? " R-1" : " -1") + std::to_string (random.below (10)));
  }

  // Gain of a path with a Gaussian Doppler spectrum (`spread`: twice its
  // standard deviation, Hz) at `count` steps, with unit mean power.
  std::vector<std::complex<double>> fading (double spread, double step, int count, Random& random)
  {
    std::vector<std::complex<double>> gain (static_cast<size_t> (count));
    for (int ray = 0; ray < 32; ++ray)
      {
        double const hz = 0.5 * spread * random.normal ().real ();
        auto const start = random.normal ();
        for (int i = 0; i < count; ++i)
          gain[static_cast<size_t> (i)] += start * std::polar (1.0, kTurn * hz * step * i);
      }
    double power = 0.0;
    for (auto const& g : gain) power += std::norm (g) / count;
    for (auto& g : gain) g /= std::sqrt (power);
    return gain;
  }

  // Adds one message; the S/N is its mean, in 2500 Hz, over unit noise.
  void transmit (std::vector<float>& audio, Word const& word, double hz, double start, double snr,
                 double spread, Random& random)
  {
    constexpr int kStep = 96;           // the gain moves little in 8 ms
    int const samples = kSymbols * 1920;
    double const amplitude = std::sqrt (2.0 * 2500.0 / (kRate / 2)) * std::pow (10.0, 0.05 * snr);
    auto const gain = fading (spread, double (kStep) / kRate, samples / kStep + 1, random);
    double phase = 0.0;
    int const first = static_cast<int> (std::lround (start * kRate));
    for (int i = 0; i < samples; ++i)
      {
        phase += kTurn * (hz + 6.25 * word.tones[static_cast<size_t> (i / 1920)]) / kRate;
        int const at = first + i;
        if (at < 0 || at >= kSamples) continue;
        double const part = double (i % kStep) / kStep;
        size_t const step = static_cast<size_t> (i / kStep);
        auto const now = gain[step] * (1.0 - part) + gain[step + 1] * part;
        audio[static_cast<size_t> (at)] += static_cast<float> (amplitude * (now * std::polar (1.0, phase)).real ());
      }
  }

  std::vector<float> silence (Random& random)
  {
    std::vector<float> audio (kSamples);
    for (size_t i = 0; i < audio.size (); i += 2)
      {
        auto const pair = random.normal ();
        audio[i] = static_cast<float> (pair.real ());
        audio[i + 1] = static_cast<float> (pair.imag ());
      }
    return audio;
  }

  // What the decoder makes of one candidate; `mine` and `his` are a contact
  // that waits for his report on this frequency.
  std::string received (std::vector<float> audio, double hz, double start, std::string mine = {}, std::string his = {})
  {
    int newdat = 1, progress = mine.empty () ? 0 : 3, nfqso = static_cast<int> (hz), nftx = nfqso, depth = 3, nzhsym = 50,
        lapon = !mine.empty (), cqonly = 0, napwid = 50, subtract = 0, again = 0, contest = 0, metric = 1, hard = -1,
        badcrc = 1, pass = 0, type = 0;
    static std::vector<float> const noise (1920, 1.0f);
    int bins = static_cast<int> (noise.size ());
    mine.resize (12, ' ');
    his.resize (12, ' ');
    std::array<int, 58> apsym {};
    std::array<int, 10> aph10 {};
    ftx_prepare_ft8_ap_c (mine.data (), his.data (), contest, apsym.data (), aph10.data ());
    std::array<float, 4> const candidate {static_cast<float> (hz), static_cast<float> (start - 0.5), 3.0f, 0.0f};
    float sync = 0, f1 = 0, dt = 0, base = 0, distance = 0, snr = 0;
    std::array<char, 37> text;
    text.fill (' ');
    std::array<int, kSymbols> tones {};
    std::array<signed char, 77> bits {};
    ftx_ft8_decode_candidate_stage4_c (
        audio.data (), &newdat, &progress, &nfqso, &nftx, &depth, &nzhsym, &lapon, &cqonly, &napwid, &subtract,
        &again, &contest, &metric, mine.data (), his.data (), candidate.data (), noise.data (), &bins,
        apsym.data (), aph10.data (), &sync, &f1, &dt, &base, &hard, &distance, &badcrc, &pass, &type,
        text.data (), &snr, tones.data (), bits.data ());
    std::string result (text.begin (), text.end ());
    result.erase (result.find_last_not_of (' ') + 1);
    return badcrc == 0 ? result : std::string {};
  }
}

class TestFt8Fading : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase ()
  {
    // Otherwise the round waits until the PC has shown time to spare.
    if (!qEnvironmentVariableIsSet ("DECODIUM_FT8_TRELLIS")) qputenv ("DECODIUM_FT8_TRELLIS", "1");
    ftx_ft8_stage4_reset_c ();
  }

  // Symbol level, at 200 samples/s: the delay is found, and only the word that
  // was sent explains the frame.
  void timingAndInformation ()
  {
    constexpr int kStart = 100;
    Random random {1};
    int seen = 0;
    double error = 0.0;
    float least = 1000.0f, most = -1000.0f;
    for (int frame = 0; frame < 24; ++frame)
      {
        double const delay = 2.4 * random.uniform () - 1.2;            // samples of 5 ms
        double const power = 400.0 * std::pow (10.0, -1.7) / 16.0;     // -17 dB
        auto const gain = fading (1.0, 0.005, 32 * kSymbols, random);
        Word const word = report (random);
        std::vector<std::complex<float>> base (2812);
        for (size_t i = 0; i < base.size (); ++i)
          {
            double const at = static_cast<double> (i) - kStart - delay;
            std::complex<double> sample = random.normal ();
            if (at >= 0.0 && at < 32.0 * kSymbols)
              sample += std::sqrt (power) * gain[static_cast<size_t> (at)]
                * std::polar (1.0, kTurn * at / 32.0 * word.tones[static_cast<size_t> (at / 32.0)]);
            base[i] = std::complex<float> (sample);
          }
        std::array<std::complex<float>, 8 * kSymbols> spectra {};
        std::array<float, 2> found {};
        std::array<float, 174> llr {};
        std::array<float, 3> info {};
        if (!ftx_ft8_fading_align_c (base.data (), static_cast<int> (base.size ()), kStart, 1.6f, spectra.data (), found.data ())) continue;
        QVERIFY (ftx_ft8_fading_metrics_c (spectra.data (), 1.0f, nullptr, llr.data (), info.data ()));
        ++seen;
        error += std::fabs (found[1] - 5.0 * delay);
        least = std::min (least, ftx_ft8_fading_information_c (spectra.data (), word.bits.data (), info[2]));
        for (int other = 0; other < 20; ++other)
          most = std::max (most, ftx_ft8_fading_information_c (spectra.data (), report (random).bits.data (), info[2]));
      }
    qInfo ("%d frames, timing within %.1f ms, information %.0f (sent) and %.0f (others)", seen, error / seen, double (least), double (most));
    QVERIFY (seen >= 22);
    QVERIFY (error / seen < 2.0);
    QVERIFY (least > 48.0f);
    QVERIFY (most < 25.0f);
  }

  // Ten stations at -20 dB in each period, with a Doppler spread of 1 Hz.
  void fadingSignals ()
  {
    Random random {2};
    int right = 0, wrong = 0;
    for (int period = 0; period < 6; ++period)
      {
        struct Sent { Word word; double hz, start; };
        std::vector<Sent> sent;
        std::vector<float> audio = silence (random);
        for (int station = 0; station < 10; ++station)
          {
            Word const word = report (random);
            size_t const from = word.text.find (' ') + 1;
            decodium::ftx::heard_calls ().add_call (word.text.substr (from, word.text.find (' ', from) - from));
            sent.push_back ({word, 400.0 + 220.0 * station + 20.0 * random.uniform (), 0.3 + 0.8 * random.uniform ()});
            transmit (audio, word, sent.back ().hz, sent.back ().start, -20.0, 1.0, random);
          }
        for (auto const& s : sent)
          {
            double const hz = s.hz + 1.0 - 2.0 * random.uniform ();
            std::string const text = received (audio, hz, s.start + 0.02 - 0.04 * random.uniform ());
            ++(text == s.word.text ? right : wrong);
            if (text.empty ()) --wrong;
          }
      }
    qInfo ("%d of 60 messages, %d wrong", right, wrong);
    QCOMPARE (wrong, 0);
    // Fewer where only the original LDPC decoder runs: CPU without its SIMD levels.
    QVERIFY (right >= (superldpc_active_tier_c () > 0 ? 30 : 11));
  }

  // Noise gives no message, and no answer from the station of a contact.
  void nothingFromNoise ()
  {
    Random random {3};
    int found = 0;
    for (int period = 0; period < 4; ++period)
      {
        std::vector<float> const audio = silence (random);
        for (int i = 0; i < 15; ++i)
          {
            double const hz = 300.0 + 2400.0 * random.uniform (), start = 0.2 + random.uniform ();
            found += !received (audio, hz, start).empty ();
            found += !received (audio, hz, start, "IK2ABC", "K1XYZ").empty ();
          }
      }
    QCOMPARE (found, 0);
  }
};

QTEST_GUILESS_MAIN (TestFt8Fading)

#include "test_ft8_fading.moc"
