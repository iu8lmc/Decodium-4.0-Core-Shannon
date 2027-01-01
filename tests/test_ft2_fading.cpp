// The fading tracker (Detector/FtxShortFading.hpp) in the live FT2 decoder: the stations that it
// adds in a fading channel, how many times it goes to the same place, and what it makes of noise
// and of strong stations. DECODIUM_FT2_FADING=0 shows the decoder without it.

#include <QtTest>
#include <QStandardPaths>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <random>
#include <vector>

#include "Detector/FT2DecodeWorker.hpp"
#include "Modulator/FtxMessageEncoder.hpp"

using namespace decodium;

extern "C"
{
  void gen_ft4wave_ (int* itone, int* nsym, int* nsps, float* fsample, float* f0, std::complex<float>* cwave,
                     float* wave, int* icmplx, int* nwave);
  int superldpc_active_tier_c ();
}

namespace
{
  constexpr int kWindow {45000};          // 3.75 s
  constexpr int kSymbols {103};
  constexpr int kSymbol {288};            // samples at 12 kHz
  constexpr double kNoise {300.0};
  constexpr double kTurn {6.283185307179586};

  // The same numbers with any standard library, unlike std::normal_distribution.
  class Random
  {
  public:
    explicit Random (unsigned seed) : m_generator {seed} {}
    double uniform () { return (static_cast<double> (m_generator ()) + 0.5) / 4294967296.0; }
    int below (int limit) { return static_cast<int> (uniform () * limit); }
    std::complex<double> normal () { return std::polar (std::sqrt (-2.0 * std::log (uniform ())), kTurn * uniform ()); }
    QString call ()
    {
      static char const* const prefix[] {"K", "W", "DL", "F", "EA", "IK", "JA", "SP", "G", "ON", "PA", "OH", "SM", "LZ"};
      QString result = QLatin1String (prefix[below (14)]) + QString::number (below (10));
      for (int i = 0; i < 3; ++i) result += QChar ('A' + below (26));
      return result;
    }
  private:
    std::mt19937 m_generator;
  };

  struct Station { QString message; double hz; };

  std::vector<double> noise (Random& random)
  {
    std::vector<double> audio (kWindow);
    for (double& sample : audio) sample = kNoise * random.normal ().real ();
    return audio;
  }

  // snr: dB in 2500 Hz, mean over the message; spread: Hz, twice the deviation of the Doppler spectrum.
  void send (std::vector<double>& audio, Station const& station, double snr, double spread, Random& random)
  {
    auto const encoded = txmsg::encodeFt2 (station.message);
    if (!encoded.ok || encoded.tones.size () != kSymbols) qFatal ("cannot encode %s", qPrintable (station.message));
    std::vector<int> tones (encoded.tones.begin (), encoded.tones.end ());
    int symbols = kSymbols, samples = kSymbol, is_complex = 1, count = (kSymbols + 2) * kSymbol;
    float rate = 12000.0f, hz = static_cast<float> (station.hz);
    std::vector<std::complex<float>> wave (static_cast<size_t> (count));
    gen_ft4wave_ (tones.data (), &symbols, &samples, &rate, &hz, wave.data (), nullptr, &is_complex, &count);

    // The channel changes little in a symbol: its gain at the ends of each, and a line between.
    std::vector<std::complex<double>> gain (kSymbols + 3);
    for (int ray = 0; ray < 24; ++ray)
      {
        double const turns = 0.5 * spread * random.normal ().real () * kSymbol / rate;
        auto const amplitude = random.normal ();
        for (size_t k = 0; k < gain.size (); ++k) gain[k] += amplitude * std::polar (1.0, kTurn * turns * double (k));
      }
    double power = 0.0;
    for (auto const& g : gain) power += std::norm (g) / double (gain.size ());
    double const level = kNoise * std::sqrt (2.0 * 2500.0 / 6000.0 / power) * std::pow (10.0, 0.05 * snr);
    int const first = static_cast<int> ((0.1 + random.uniform ()) * rate);
    for (int i = 0; i < count && first + i < kWindow; ++i)
      {
        size_t const k = static_cast<size_t> (i / kSymbol);
        double const part = double (i % kSymbol) / kSymbol;
        std::complex<double> const g = (1.0 - part) * gain[k] + part * gain[k + 1];
        audio[static_cast<size_t> (first + i)] += level * (g * std::complex<double> (wave[static_cast<size_t> (i)])).real ();
      }
  }

  QVector<short> rounded (std::vector<double> const& audio)
  {
    QVector<short> result (static_cast<int> (audio.size ()));
    for (size_t i = 0; i < audio.size (); ++i)
      result[static_cast<int> (i)] = static_cast<short> (std::lround (std::clamp (audio[i], -32000.0, 32000.0)));
    return result;
  }
}

class TestFt2Fading : public QObject
{
  Q_OBJECT

private:
  ft2::FT2DecodeWorker m_worker;
  QStringList m_rows;

  // The messages of the window that ends at sample `end` of the audio, in a QSO with `partner`.
  QStringList decode (QVector<short> const& window, qint64 end, QString const& partner = {})
  {
    ft2::AsyncDecodeRequest request;
    request.audio = window;
    request.audioEnd = end;
    request.nutc = 120000;
    request.nfqso = 1500;
    request.nfa = 200;
    request.nfb = 3600;
    request.ndepth = 3;
    request.mycall = "IU8LMC";
    request.hiscall = partner.toLatin1 ();
    request.nqsoprogress = partner.isEmpty () ? 0 : 3;
    request.dispatchMs = 43200000 + end / 12;
    m_rows.clear ();
    m_worker.decodeAsync (request);
    QStringList messages;
    // The message has 37 characters; what was supposed to read it comes after.
    for (QString const& row : m_rows)
      messages << row.mid (row.indexOf (QLatin1Char ('~')) + 3, 37).simplified ().remove (QStringLiteral (" ?"));
    return messages;
  }

private Q_SLOTS:
  void initTestCase ()
  {
    QStandardPaths::setTestModeEnabled (true);
    connect (&m_worker, &ft2::FT2DecodeWorker::asyncDecodeReady, this, [this] (QStringList const& rows) { m_rows = rows; });
  }

  // Ten weak stations in each window, in a channel that fades about once a second. The windows
  // are slices of the same audio, far apart.
  void readsFadingStations ()
  {
    Random random {21};
    int sent = 0, right = 0, again = 0;
    for (int slice = 0; slice < 5; ++slice)
      {
        std::vector<double> audio = noise (random);
        QStringList messages;
        for (int i = 0; i < 10; ++i)
          {
            messages << random.call () + QLatin1Char (' ') + random.call () + QStringLiteral (" -1") + QString::number (random.below (10));
            send (audio, {messages.back (), 400.0 + 310.0 * i + 40.0 * random.uniform ()}, -11.5, 1.0, random);
          }
        QVector<short> const window = rounded (audio);
        qint64 const end = kWindow * qint64 (slice + 1);
        QStringList const found = decode (window, end);
        for (QString const& message : found) QVERIFY2 (messages.contains (message), qPrintable (message));
        sent += messages.size ();
        right += found.size ();
        // The same transmissions in the next window: only the ordinary passes repeat themselves.
        again += decode (window, end).size ();
      }
    qInfo ("%d of %d messages, %d of them again", right, sent, again);
    QVERIFY (right >= 40);
    // The original corrector, for a CPU without the SIMD levels of the other, needs less help.
    QVERIFY (right >= again + (superldpc_active_tier_c () > 0 ? 10 : 1));
  }

  // In a QSO the station on the RX frequency may be the only one that the ordinary passes decode.
  // They look for another one under it, with a deadline that must not be the tracker's.
  void readsDuringQso ()
  {
    Random random {24};
    int right = 0;
    for (int slice = 0; slice < 12; ++slice)
      {
        std::vector<double> audio = noise (random);
        QString const partner = QStringLiteral ("IU8LMC ") + random.call () + QStringLiteral (" R-05");
        QString const other = random.call () + QLatin1Char (' ') + random.call () + QStringLiteral (" RR73");
        send (audio, {partner, 1500.0}, 0.0, 0.0, random);
        send (audio, {other, 2300.0}, -13.5, 1.0, random);
        QStringList const found = decode (rounded (audio), kWindow * qint64 (slice + 50));
        QVERIFY2 (found.contains (partner), qPrintable (found.join (QStringLiteral (", "))));
        right += found.contains (other);
      }
    qInfo ("%d of 12 messages", right);
    QVERIFY (right >= (superldpc_active_tier_c () > 0 ? 7 : 5));
  }

  // Weak answers to my call, from the station that I am working and from others: what is known
  // already of these messages leaves less to read.
  void readsWeakAnswers ()
  {
    Random random {25};
    int partners = 0, others = 0;
    for (int slice = 0; slice < 40; ++slice)
      {
        std::vector<double> audio = noise (random);
        QString const partner = random.call (), other = QStringLiteral ("IU8LMC ") + random.call () + QStringLiteral (" R-12");
        QString const answer = QStringLiteral ("IU8LMC ") + partner + (slice % 2 ? QStringLiteral (" RR73") : QStringLiteral (" R-08"));
        send (audio, {answer, 1500.0}, -17.5, 1.0, random);
        send (audio, {other, 2300.0}, -15.5, 1.0, random);
        QStringList const found = decode (rounded (audio), kWindow * qint64 (slice + 300), partner);
        for (QString const& message : found) QVERIFY2 (message == answer || message == other, qPrintable (message));
        partners += found.contains (answer);
        others += found.contains (other);
      }
    qInfo ("%d of 40 messages from the partner, %d of 40 from the others", partners, others);
    QVERIFY (partners + others >= (superldpc_active_tier_c () > 0 ? 28 : 18));
  }

  void nothingFromNoise ()
  {
    Random random {22};
    for (int slice = 0; slice < 8; ++slice)
      {
        QStringList const found = decode (rounded (noise (random)), kWindow * qint64 (slice + 100));
        QVERIFY2 (found.isEmpty (), qPrintable (found.join (QStringLiteral (", "))));
      }
  }

  // Around a strong station there are places that look like others. One window in about
  // eighty misses a station, whatever its strength, and not the same one on every processor:
  // the application searches ten windows a second. What was not sent must never be there.
  void nothingBesideStrongStations ()
  {
    Random random {23};
    int read = 0;
    for (int slice = 0; slice < 4; ++slice)
      {
        std::vector<double> audio = noise (random);
        QStringList messages;
        for (int i = 0; i < 8; ++i)
          {
            messages << QStringLiteral ("CQ ") + random.call () + QStringLiteral (" JN") + QString::number (10 + random.below (90));
            send (audio, {messages.back (), 400.0 + 380.0 * i}, 5.0, 1.0, random);
          }
        QStringList found = decode (rounded (audio), kWindow * qint64 (slice + 200));
        QCOMPARE (found.removeDuplicates (), 0);
        for (QString const& message : found) QVERIFY2 (messages.contains (message), qPrintable (message));
        read += int (found.size ());
      }
    QVERIFY2 (read >= 30, qPrintable (QStringLiteral ("%1 of 32").arg (read)));
  }
};

QTEST_GUILESS_MAIN (TestFt2Fading)

#include "test_ft2_fading.moc"
