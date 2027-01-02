// The fading tracker of FT4 and FT2 (ftx_short_fading_*_c in Detector/FtxBitmetrics.cpp) and its
// rounds with the corrector (Detector/FtxShortFading.hpp), at symbol level: the place it finds, how
// much a right and a wrong word explain of the frame, the messages that it gets out of a fading
// channel, and what it makes of noise and of a station seen away from its place. Last, whole slots
// through the FT4 decoder, which uses it on what its ordinary passes leave.

#include <QtTest>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include "Detector/FtxShortFading.hpp"
#include "Modulator/FtxMessageEncoder.hpp"

extern "C"
{
  void gen_ft4wave_ (int* itone, int* nsym, int* nsps, float* fsample, float* f0, std::complex<float>* cwave,
                     float* wave, int* icmplx, int* nwave);
  void ftx_ft4_bitmetrics_c (std::complex<float> const* cd, float* bitmetrics_out, int* badsync_out);
  void ftx_ft4_decode_c (short const* iwave, int* nqsoprogress, int* nfqso, int* nfa, int* nfb, int* ndepth,
                         int* lapcqonly, int* ncontest, char const* mycall, char const* hiscall, float* syncs,
                         int* snrs, float* dts, float* freqs, int* naps, float* quals, signed char* bits77,
                         char* decodeds, int* nout, size_t mycall_len, size_t hiscall_len, size_t decodeds_len);
  void ftx_ft4_set_slot_ms_c (long long milliseconds);
  void ftx_ft4_set_sync_candidates_c (int mode);
  void ftx_ft4_forget_band_c ();
  int superldpc_active_tier_c ();
}

namespace
{
  using decodium::ftx::ShortFading;

  constexpr int kSymbols {103};
  constexpr int kRate {32};               // samples per symbol
  constexpr int kStart {64};              // of the frame in the window
  constexpr int kWindow {kSymbols * kRate + 2 * kStart};
  constexpr double kTurn {6.283185307179586};
  constexpr float kNeed {56.0f};          // nats; a message is worth 53.4
  constexpr float kNeedCq {48.0f};        // with 32 of its 77 bits supposed

  // The same numbers with any standard library, unlike std::normal_distribution.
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

  struct Message
  {
    std::array<signed char, 174> codeword {};
    std::vector<std::complex<float>> wave;      // tone 0 at 0 Hz, with a ramp symbol at each end
  };

  Message encoded (std::string const& text)
  {
    static int const pair[4] = {0, 1, 3, 2};    // bits of a tone
    Message message;
    auto const encoded = decodium::txmsg::encodeFt4 (QString::fromStdString (text));
    if (!encoded.ok || encoded.tones.size () != kSymbols) qFatal ("cannot encode %s", text.c_str ());
    std::vector<int> tones (encoded.tones.begin (), encoded.tones.end ());
    for (int k = 0, bit = 0; k < kSymbols; ++k)
      if (k % 33 >= 4)
        {
          message.codeword[static_cast<size_t> (bit++)] = static_cast<signed char> (pair[tones[static_cast<size_t> (k)]] >> 1);
          message.codeword[static_cast<size_t> (bit++)] = static_cast<signed char> (pair[tones[static_cast<size_t> (k)]] & 1);
        }
    int symbols = kSymbols, samples = kRate, is_complex = 1, count = (kSymbols + 2) * kRate;
    float rate = kRate, tone0 = 0.0f;
    message.wave.resize (static_cast<size_t> (count));
    gen_ft4wave_ (tones.data (), &symbols, &samples, &rate, &tone0, message.wave.data (), nullptr, &is_complex, &count);
    return message;
  }

  std::string call (Random& random)
  {
    static char const* const prefix[] {"K", "W", "DL", "F", "EA", "IK", "JA", "SP", "G", "ON", "PA", "OH", "SM", "LZ"};
    std::string result = prefix[random.below (14)] + std::to_string (random.below (10));
    for (int i = 0; i < 3; ++i) result += static_cast<char> ('A' + random.below (26));
    return result;
  }

  Message report (Random& random)
  {
    std::string const to = call (random);
    std::string const from = call (random);
    return encoded (to + " " + from + (random.below (2) ? " -1" : " R-1") + std::to_string (random.below (10)));
  }

  struct Signal
  {
    double symbol;              // seconds: 0.048 in FT4, 0.024 in FT2
    double snr;                 // dB in 2500 Hz, mean over the message
    double spread;              // Hz, twice the deviation of a Gaussian Doppler spectrum; 0: a still channel
    double delay {0.0};         // samples
    double tones {0.0};         // frequency error
  };

  // A window of noise with, perhaps, one message that starts near kStart.
  std::vector<std::complex<float>> received (Message const* message, Signal const& s, Random& random)
  {
    std::vector<std::complex<double>> window (kWindow);
    for (auto& sample : window) sample = random.normal ();
    if (message)
      {
        int const count = static_cast<int> (message->wave.size ());
        std::vector<std::complex<double>> gain (static_cast<size_t> (count));
        for (int ray = 0; ray < 32; ++ray)
          {
            double const turns = 0.5 * s.spread * random.normal ().real () * s.symbol / kRate;
            auto const start = random.normal ();
            for (int i = 0; i < count; ++i) gain[static_cast<size_t> (i)] += start * std::polar (1.0, kTurn * turns * i);
          }
        double power = 0.0;
        for (auto const& g : gain) power += std::norm (g) / count;
        double const amplitude = std::sqrt (2.0 * 2500.0 * s.symbol / kRate / power) * std::pow (10.0, 0.05 * s.snr);
        for (int i = 0; i < kWindow; ++i)
          {
            // The generator turns the phase after each sample: its symbols start half a sample early.
            double const at = i - (kStart - kRate) - s.delay - 0.5;
            int const before = static_cast<int> (std::floor (at));
            if (before < 0 || before + 1 >= count) continue;
            // Between two samples the phase moves by a third of a turn at most: turn the nearer one.
            auto const a = std::complex<double> (message->wave[static_cast<size_t> (before)]);
            auto const b = std::complex<double> (message->wave[static_cast<size_t> (before + 1)]);
            auto const wave = std::polar (std::abs (a) + (at - before) * (std::abs (b) - std::abs (a)),
                                          std::arg (a) + (at - before) * std::arg (b * std::conj (a)));
            window[static_cast<size_t> (i)] += amplitude * gain[static_cast<size_t> (before)] * wave
                                               * std::polar (1.0, kTurn * s.tones / kRate * i);
          }
      }
    return {window.begin (), window.end ()};
  }

  // Adds one FT4 message to a slot at 12000 samples/s with noise of unit variance: SNR in 2500 Hz,
  // on a path with a Gaussian Doppler spectrum of `spread` Hz.
  void transmit (std::vector<double>& slot, QString const& text, float hz, double snr, double spread, Random& random)
  {
    auto const encoded = decodium::txmsg::encodeFt4 (text);
    if (!encoded.ok || encoded.tones.size () != kSymbols) qFatal ("cannot encode %s", qPrintable (text));
    std::vector<int> tones (encoded.tones.begin (), encoded.tones.end ());
    int symbols = kSymbols, samples = 576, is_complex = 1, count = (kSymbols + 2) * samples;
    float rate = 12000.0f;
    std::vector<std::complex<float>> wave (static_cast<size_t> (count));
    gen_ft4wave_ (tones.data (), &symbols, &samples, &rate, &hz, wave.data (), nullptr, &is_complex, &count);
    constexpr int kRays = 32, kBlock = 96;
    std::array<double, kRays> turns {};
    std::array<std::complex<double>, kRays> phase {};
    for (size_t ray = 0; ray < kRays; ++ray)
      {
        turns[ray] = 0.5 * spread * random.normal ().real () * kBlock / 12000.0;
        phase[ray] = random.normal ();
      }
    std::vector<std::complex<double>> gain (static_cast<size_t> (count / kBlock));
    double power = 0.0;
    for (size_t i = 0; i < gain.size (); ++i)
      {
        for (size_t ray = 0; ray < kRays; ++ray) gain[i] += phase[ray] * std::polar (1.0, kTurn * turns[ray] * static_cast<double> (i));
        power += std::norm (gain[i]) / static_cast<double> (gain.size ());
      }
    double const amplitude = std::sqrt (2.0 * 2500.0 / 6000.0 / power) * std::pow (10.0, 0.05 * snr);
    for (size_t i = 0; i < wave.size (); ++i)
      if (size_t const at = i + 5400; at < slot.size ())
        slot[at] += amplitude * (gain[i / kBlock] * std::complex<double> (wave[i])).real ();
  }

  std::vector<double> noise (Random& random)
  {
    std::vector<double> slot (72576);
    for (double& value : slot) value = random.normal ().real ();
    return slot;
  }

  // The messages that the decoder reads in a slot that began at `ms`.
  QStringList decoded (std::vector<double> const& slot, long long ms)
  {
    ftx_ft4_set_sync_candidates_c (1);      // as the application does, DecodiumBridge::applyLowCpuRuntimeProfile
    ftx_ft4_set_slot_ms_c (ms);
    std::vector<short> audio (slot.size ());
    for (size_t i = 0; i < slot.size (); ++i) audio[i] = static_cast<short> (std::lround (300.0 * slot[i]));
    constexpr size_t kLines = 100, kChars = 37;
    int progress = 0, rx = 1500, low = 200, high = 3000, depth = 3, cq_only = 0, contest = 0, count = 0;
    std::array<char, 13> call {"            "};
    std::array<float, kLines> sync {}, start {}, hz {}, quality {};
    std::array<int, kLines> snr {}, type {};
    std::vector<signed char> bits (77 * kLines);
    std::vector<char> text (kChars * kLines, ' ');
    ftx_ft4_decode_c (audio.data (), &progress, &rx, &low, &high, &depth, &cq_only, &contest, call.data (), call.data (),
                      sync.data (), snr.data (), start.data (), hz.data (), type.data (), quality.data (), bits.data (),
                      text.data (), &count, 12, 12, text.size ());
    QStringList result;
    for (int i = 0; i < count; ++i)
      result << QString::fromLatin1 (text.data () + static_cast<size_t> (i) * kChars, kChars).simplified ();
    return result;
  }

  // Bits of the message decoded by the metrics of today and the same corrector.
  bool ordinary (std::vector<std::complex<float>> const& window, Message const& message)
  {
    std::vector<std::complex<float>> frame (window.begin () + kStart, window.end ());
    frame.resize (4032);
    std::array<float, 3 * 2 * kSymbols> metrics {};
    int bad = 0;
    ftx_ft4_bitmetrics_c (frame.data (), metrics.data (), &bad);
    std::array<signed char, 174> const mask {};
    for (size_t pass = 0; !bad && pass < 3; ++pass)
      {
        std::array<float, 174> llr {};
        for (size_t k = 0, bit = 0; k < kSymbols; ++k)
          if (k % 33 >= 4)
            for (size_t i = 0; i < 2; ++i) llr[bit++] = 2.83f * metrics[pass * 2 * kSymbols + 2 * k + i];
        std::array<signed char, 91> bits {};
        std::array<signed char, 174> codeword {};
        int type = 0, flipped = -1;
        float distance = 0.0f;
        superldpc_decode174_91_c (llr.data (), 91, 2, 2, mask.data (), bits.data (), codeword.data (), &type,
                                  &flipped, &distance);
        if (type != 0 && codeword == message.codeword) return true;
      }
    return false;
  }
}

class TestFtxShortFading : public QObject
{
  Q_OBJECT

private:
  ShortFading m_fading;

  // The word that the tracker accepts, or a codeword of zeros.
  std::array<signed char, 174> found (std::vector<std::complex<float>> const& window, signed char const* known = nullptr,
                                      float need = kNeed)
  {
    std::array<signed char, 174> result {};
    if (m_fading.lock (window.data (), kWindow, kStart))
      m_fading.decode (known, [&] (ShortFading::Word const& word) {
        if (word.information < need) return false;
        result = word.codeword;
        return true;
      });
    return result;
  }

private Q_SLOTS:
  // The search leaves an error of some samples and of a fraction of a tone.
  void placeAndInformation ()
  {
    Random random {1};
    int seen = 0;
    double error = 0.0;
    float least = 1000.0f, most = -1000.0f;
    for (int frame = 0; frame < 24; ++frame)
      {
        Message const message = report (random);
        Signal const signal {0.048, -14.0, 0.5, 5.0 * random.uniform () - 2.5, 0.1 * random.uniform () - 0.05};
        auto const window = received (&message, signal, random);
        std::array<std::complex<float>, 4 * kSymbols> spectra {};
        std::array<float, 6> power {};
        std::array<float, 3> place {};
        std::array<float, 174> llr {};
        std::array<float, 2> info {};
        if (!ftx_short_fading_align_c (window.data (), kWindow, kStart, spectra.data (), power.data (), place.data ()))
          continue;
        QVERIFY (ftx_short_fading_metrics_c (spectra.data (), power.data (), 1.0f, nullptr, llr.data (), info.data ()));
        ++seen;
        error += std::fabs (place[1] - signal.delay);
        auto const information = [&] (Message const& word) {
          return ftx_short_fading_information_c (spectra.data (), power.data (), word.codeword.data (), info[1]);
        };
        least = std::min (least, information (message));
        for (int other = 0; other < 20; ++other) most = std::max (most, information (report (random)));
      }
    qInfo ("%d frames, delay within %.2f samples, information %.0f (sent) and %.0f (others)", seen, error / seen,
           double (least), double (most));
    QCOMPARE (seen, 24);
    QVERIFY (error / seen < 0.5);
    QVERIFY (least > 54.0f);
    QVERIFY (most < 25.0f);
  }

  void fadingSignals_data ()
  {
    QTest::addColumn<double> ("symbol");
    QTest::addColumn<double> ("snr");
    QTest::addColumn<double> ("spread");
    QTest::newRow ("FT4 still") << 0.048 << -18.0 << 0.0;
    QTest::newRow ("FT4 1 Hz") << 0.048 << -16.0 << 1.0;
    QTest::newRow ("FT2 1 Hz") << 0.024 << -13.0 << 1.0;
  }

  void fadingSignals ()
  {
    QFETCH (double, symbol);
    QFETCH (double, snr);
    QFETCH (double, spread);
    Random random {2};
    int right = 0, wrong = 0, today = 0;
    for (int frame = 0; frame < 40; ++frame)
      {
        Message const message = report (random);
        Signal const signal {symbol, snr, spread, 2.0 * random.uniform () - 1.0, 0.04 * random.uniform () - 0.02};
        auto const window = received (&message, signal, random);
        auto const word = found (window);
        right += word == message.codeword;
        wrong += word != message.codeword && word != std::array<signed char, 174> {};
        today += ordinary (window, message);
      }
    qInfo ("%d of 40 messages, %d wrong; %d with the ordinary metrics", right, wrong, today);
    QCOMPARE (wrong, 0);
    // Fewer where only the original corrector runs: CPU without its SIMD levels.
    QVERIFY (right >= (superldpc_active_tier_c () > 0 ? 25 : 10));
    QVERIFY (right > today + (superldpc_active_tier_c () > 0 ? 8 : 0));
  }

  // "CQ ? ?" takes 32 of the 77 bits off the message.
  void supposedBits ()
  {
    Random random {3};
    std::array<signed char, 77> scrambling {}, known;
    ftx_ft2_rvec_c (scrambling.data ());
    Message const model = encoded ("CQ K1ABC FN42");
    for (size_t i = 0; i < known.size (); ++i)
      known[i] = static_cast<signed char> (i < 29 || i >= 74 ? model.codeword[i] != scrambling[i] : -1);
    int plain = 0, supposed = 0, wrong = 0;
    for (int frame = 0; frame < 40; ++frame)
      {
        Message const message = encoded ("CQ " + call (random) + " JN" + std::to_string (10 + random.below (90)));
        auto const window = received (&message, {0.048, -18.0, 1.0}, random);
        plain += found (window) == message.codeword;
        auto const word = found (window, known.data (), kNeedCq);
        supposed += word == message.codeword;
        wrong += word != message.codeword && word != std::array<signed char, 174> {};
      }
    qInfo ("%d of 40 messages without suppositions, %d with, %d wrong", plain, supposed, wrong);
    QVERIFY (supposed > plain + 3);
    QVERIFY (wrong <= 1);       // a neighbour of the right word may pass, about one in 1000
  }

  void nothingFromNoise ()
  {
    Random random {4};
    int held = 0, words = 0;
    for (int frame = 0; frame < 400; ++frame)
      {
        words += found (received (nullptr, {0.048, 0.0, 0.0}, random)) != std::array<signed char, 174> {};
        held += m_fading.sync_information () > 0.0f;
      }
    qInfo ("%d of 400 windows of noise reached the corrector", held);
    QVERIFY (held <= 4);
    QCOMPARE (words, 0);
  }

  // Seen some symbols late, or a tone too high, a strong station still sends symbols that are
  // clear one by one: only the pilots tell that this is not its place.
  void imagesOfAStation ()
  {
    Random random {5};
    int held = 0, words = 0, images = 0;
    for (int frame = 0; frame < 10; ++frame)
      {
        Message const message = report (random);
        for (int tones = -1; tones <= 1; ++tones)
          for (int late = -30; late <= 30; late += 5)
            {
              if (!tones && !late) continue;
              Signal const signal {0.024, -8.0, 0.5, double (kRate) * late, double (tones)};
              auto const window = received (&message, signal, random);
              ++images;
              words += found (window) != std::array<signed char, 174> {};
              held += m_fading.lock (window.data (), kWindow, kStart);
            }
      }
    qInfo ("%d of %d images reached the corrector", held, images);
    QVERIFY (held <= images / 5);
    QCOMPARE (words, 0);
  }

  // Twelve weak stations at a time, each on a path that fades on its own.
  void ft4DecoderFollowsFadingStations ()
  {
    Random random {6};
    int right = 0;
    QStringList wrong;
    for (int period = 0; period < 2; ++period)
      {
        std::vector<double> slot = noise (random);
        QStringList messages;
        for (int k = 0; k < 12; ++k)
          {
            messages << QString::fromStdString (call (random) + " " + call (random) + (k % 2 ? " R-1" : " -1")
                                                + std::to_string (random.below (10)));
            transmit (slot, messages.back (), 400.0f + 200.0f * static_cast<float> (k), -16.0, 1.0, random);
          }
        for (QString const& text : decoded (slot, 0))
          if (messages.contains (text)) ++right;
          else wrong << text;
        ftx_ft4_forget_band_c ();
      }
    qInfo () << right << "of 24 messages, not sent:" << wrong;
    QVERIFY (wrong.isEmpty ());
    // 4 without the tracker; 18 with it, 12 where only the original corrector runs.
    QVERIFY (right >= 9);
  }

  // A station that was just heard is understood from less: who sends is known already.
  void ft4DecoderKnowsWhoItHeard ()
  {
    static char const* const stations[] {"K1ABC FN42", "W2XYZ FN20", "DL3EFG JO62", "F5HIJ JN25", "EA4KLM IN80", "IK0NOP JN61",
                                         "G3QRS IO91", "SM5TUV JO89", "SP9WXY JO90", "ON4ZAB JO20", "PA3CDE JO22", "OH2FGH KP20"};
    Random random {7};
    std::vector<double> before = noise (random), after = noise (random);
    QStringList messages;
    float hz = 400.0f;
    for (QString const station : stations)
      {
        transmit (before, "LZ1IJK " + station, hz, 0.0, 0.0, random);
        messages << "CQ " + station;
        transmit (after, messages.back (), hz, -18.5, 1.0, random);
        hz += 200.0f;
      }
    auto const right = [&] {
      int count = 0;
      for (QString const& text : decoded (after, 15000)) count += messages.contains (text) ? 1 : -100;
      return count; };
    ftx_ft4_forget_band_c ();
    int const heard = static_cast<int> (decoded (before, 0).size ()), known = right ();
    ftx_ft4_forget_band_c ();
    int const unknown = right ();
    qInfo () << heard << "stations heard, then" << known << "of 12 messages;" << unknown << "without having heard them";
    QCOMPARE (heard, 12);
    QVERIFY (known > unknown);
  }
};

QTEST_GUILESS_MAIN (TestFtxShortFading)

#include "test_ftx_short_fading.moc"
