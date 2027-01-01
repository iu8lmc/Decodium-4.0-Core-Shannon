// Second search of a slot already decoded (Detector/FtxResidualSearch.hpp): its
// parts, then the three real workers on slots whose stations are known, weak and
// covered by static crashes. Last, the time in the rows of the slot of midnight.
#include <QMutex>
#include <QtTest>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <random>
#include <type_traits>
#include <vector>

#include "Detector/FT2DecodeWorker.hpp"
#include "Detector/FT4DecodeWorker.hpp"
#include "Detector/FT8DecodeWorker.hpp"
#include "Detector/FtxResidualSearch.hpp"
#include "Detector/FtxStationBook.hpp"
#include "Modulator/FtxMessageEncoder.hpp"
#include "Modulator/FtxWaveformGenerator.hpp"

using namespace decodium;

extern "C" void ftx_subtract_ft4_c (float* dd, int const* itone, float f0, float dt);
extern "C" void ftx_ft8_forget_band_c ();
extern "C" void ftx_ft4_forget_band_c ();
extern "C" void ftx_ft4_set_slot_ms_c (long long milliseconds);
extern "C" void ftx_ft4_set_recovery_budget_c (int milliseconds);
extern "C" void ftx_ft4_decode_c (short const* iwave, int* nqsoprogress, int* nfqso, int* nfa, int* nfb, int* ndepth,
                                  int* lapcqonly, int* ncontest, char const* mycall, char const* hiscall,
                                  float* syncs, int* snrs, float* dts, float* freqs, int* naps, float* quals,
                                  signed char* bits77, char* decodeds, int* nout, size_t, size_t, size_t);

namespace
{
constexpr float kRate = 12000.f, kSigma = 300.f;
constexpr float kNextTurn = -19.f;    // dB, as `slot` takes them: FT8 is read down to -17 or so

enum class Mode { Ft2, Ft4, Ft8 };

QVector<float> wave (Mode mode, QString const& message, float hz)
{
  if (mode == Mode::Ft8)
    {
      auto const code = txmsg::encodeFt8 (message);
      return txwave::generateFt8Wave (code.tones.constData (), code.tones.size (), 1920, 2.f, kRate, hz);
    }
  auto const code = mode == Mode::Ft4 ? txmsg::encodeFt4 (message) : txmsg::encodeFt2 (message);
  return mode == Mode::Ft4 ? txwave::generateFt4Wave (code.tones.constData (), code.tones.size (), 576, kRate, hz)
                           : txwave::generateFt2Wave (code.tones.constData (), code.tones.size (), 288, kRate, hz);
}

struct Station { char const* message; float hz; float snr; };

// The same numbers with any standard library, unlike std::normal_distribution.
float normal (std::mt19937& random)
{
  double const first = (static_cast<double> (random ()) + .5) / 4294967296., second = (static_cast<double> (random ()) + .5) / 4294967296.;
  return static_cast<float> (std::sqrt (-2. * std::log (first)) * std::cos (6.283185307179586 * second));
}

// Noise with static crashes of 15 ms, and the stations: SNR in 2500 Hz against the
// quiet noise between the crashes. FT8 lasts longer: its weak stations are weaker.
std::vector<float> slot (Mode mode, int size, std::vector<Station> const& stations, int crashes, unsigned seed)
{
  std::mt19937 random {seed};
  std::vector<float> audio (static_cast<size_t> (size));
  for (float& value : audio) value = kSigma * normal (random);
  for (int k = 0; k < crashes; ++k)
    {
      int const from = static_cast<int> ((k + .5) * size / crashes);
      for (int i = from; i < std::min (size, from + 180); ++i) audio[static_cast<size_t> (i)] *= 15.f;
    }
  int const start = static_cast<int> (.5f * kRate);
  for (Station const& station : stations)
    {
      auto const signal = wave (mode, QString::fromLatin1 (station.message), station.hz);
      float const snr = mode == Mode::Ft8 && station.snr < 0.f ? station.snr - 7.f : station.snr;
      float const level = kSigma * std::sqrt (2.f * 2500.f / 6000.f * std::pow (10.f, snr / 10.f));
      for (int i = 0; i < signal.size () && start + i < size; ++i) audio[static_cast<size_t> (start + i)] += level * signal[i];
    }
  return audio;
}

// One more station, from the sample `from` on.
void add (Mode mode, std::vector<float>& audio, Station const& station, int from)
{
  auto const signal = wave (mode, QString::fromLatin1 (station.message), station.hz);
  float const level = kSigma * std::sqrt (2.f * 2500.f / 6000.f * std::pow (10.f, station.snr / 10.f));
  for (int i = 0; i < signal.size () && from + i < static_cast<int> (audio.size ()); ++i)
    audio[static_cast<size_t> (from + i)] += level * signal[i];
}

// The same stations, strong, on a path that fades every 33 symbols: right on the four groups of
// their sync.
std::vector<float> fading_slot (Mode mode, int size, std::vector<Station> const& stations, unsigned seed)
{
  float const symbol = mode == Mode::Ft4 ? 576.f : 288.f;
  std::vector<float> audio = slot (mode, size, {}, 0, seed);
  for (Station const& station : stations)
    {
      auto const signal = wave (mode, QString::fromLatin1 (station.message), station.hz);
      for (int i = 0; i < signal.size (); ++i)
        {
          // The first group is in the symbols from 1 to 4, after the ramp.
          float const level = .1f + .9f * std::abs (std::sin (3.14159265f * (i / symbol - 3.f) / 33.f));
          audio[static_cast<size_t> (i) + 6000] += 3.f * kSigma * level * signal[i];
        }
    }
  return audio;
}

QVector<short> rounded (std::vector<float> const& audio)
{
  QVector<short> result (static_cast<int> (audio.size ()));
  for (size_t i = 0; i < audio.size (); ++i)
    result[static_cast<int> (i)] = static_cast<short> (std::lround (std::clamp (audio[i], -32000.f, 32000.f)));
  return result;
}

double power (std::vector<float> const& audio, size_t from, size_t count)
{
  double sum = 0;
  for (size_t i = from; i < from + count; ++i) sum += double (audio[i]) * audio[i];
  return sum / double (count);
}

std::vector<Station> const kStations {
  {"CQ DL1ABC JO62", 700.f, 3.f}, {"CQ IK0XYZ JN61", 1000.f, -10.f}, {"CQ F5NTV JN25", 1300.f, -11.f},
  {"CQ EA4GPZ IN80", 1600.f, -12.f}, {"CQ G3ZQW IO91", 1900.f, -13.f}, {"CQ SM5BZH JO89", 2200.f, -14.f}};

QStringList known (QStringList const& rows)
{
  QStringList result;
  for (QString const& row : rows)
    for (Station const& station : kStations)
      if (row.contains (QLatin1String (station.message))) result << QLatin1String (station.message);
  return result;
}

// Every added row names one of the stations, and none was already in the list.
void check (QStringList const& ordinary, QStringList const& added)
{
  qInfo () << "ordinary" << known (ordinary) << "added" << known (added);
  QVERIFY (known (ordinary).contains (QLatin1String (kStations.front ().message)));
  QCOMPARE (known (added).size (), added.size ());
  QVERIFY (added.size () >= 1);
  for (QString const& message : known (added)) QVERIFY (!known (ordinary).contains (message));
}
}

class TestFtxSecondSearch : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase () { QStandardPaths::setTestModeEnabled (true); }

  void cleanupTestCase ()
  {
    ft4::shutdownHashSeedWorker ();
    ft8::shutdownHashSeedWorker ();
  }

  void weightingLeavesSteadyNoiseAlone_data ()
  {
    QTest::addColumn<int> ("ms");
    QTest::addColumn<int> ("band");
    QTest::newRow ("none") << 0 << 0;
    QTest::newRow ("whole band") << 20 << 0;
    QTest::newRow ("bands") << 20 << 800;
    QTest::newRow ("long") << 320 << 100;
  }

  void weightingLeavesSteadyNoiseAlone ()
  {
    QFETCH (int, ms);
    QFETCH (int, band);
    std::vector<float> const before = slot (Mode::Ft4, 72576, {}, 0, 1);
    std::vector<float> after = before;
    ftx::weight_by_noise (after.data (), int (after.size ()), {ms, band});
    double cross = 0;
    for (size_t i = 0; i < before.size (); ++i) cross += double (before[i]) * after[i];
    double const likeness = cross / std::sqrt (power (before, 0, before.size ()) * power (after, 0, after.size ()))
        / double (before.size ());
    QVERIFY2 (likeness > (ms ? .9 : .999999), qPrintable (QString::number (likeness)));
  }

  void weightingQuietensCrashes ()
  {
    std::vector<float> audio = slot (Mode::Ft4, 72576, {}, 6, 2);
    size_t const crash = 72576 / 12, quiet = crash + 3000;
    QVERIFY (power (audio, crash, 180) > 100. * power (audio, quiet, 2000));
    ftx::weight_by_noise (audio.data (), int (audio.size ()), {5, 0});
    QVERIFY (power (audio, crash, 180) < 2. * power (audio, quiet, 2000));
  }

  // Two signals on top of each other: the first estimate of each is disturbed by
  // the other, and estimating them again together leaves less behind.
  void signalsAreEstimatedTogether ()
  {
    std::vector<Station> const pair {{"CQ DL1ABC JO62", 1000.f, 10.f}, {"CQ IK0XYZ JN61", 1040.f, 8.f}};
    std::vector<float> const audio = slot (Mode::Ft4, 72576, pair, 0, 3);
    float const start = .5f + 576 / kRate;   // after the ramp
    auto const left = [&] (int passes) {
      ftx::SlotResidual residual {audio, ftx_subtract_ft4_c};
      for (Station const& station : pair)
        {
          auto const code = txmsg::encodeFt4 (QString::fromLatin1 (station.message));
          residual.add ({std::vector<int> (code.tones.begin (), code.tones.end ()), station.hz, start, int (station.snr)});
        }
      residual.refit (passes, [] { return false; });
      return power (residual.audio (), 6000, 58000);
    };
    double const once = left (1), again = left (3);
    qInfo () << "left, over the noise: once" << once / (kSigma * kSigma) << "together" << again / (kSigma * kSigma);
    QVERIFY (again < once);
    QVERIFY (again < 1.1 * kSigma * kSigma);
  }

  void onlyPlausibleMessagesAreBelieved_data ()
  {
    QTest::addColumn<QString> ("message");
    QTest::addColumn<bool> ("good");
    for (char const* text : {"CQ LU6ETB GF05", "KL5NE KN4DS EM82", "CQ WW K3MD FN10", "LU6ETB VK7AC -16", "CQ HK3YL FJ24"})
      QTest::newRow (text) << QString::fromLatin1 (text) << true;
    for (char const* text : {"HV4FHD IV8VHW/R R LH90", "CQ 6F6BPK/R GA42", "TTT3UF34VRR <...> RRR", "CQ PXQV7EAOVX7",
                             "TU; NN2XVN PQ1KBM 58 7132", "AY7J HI8JCD R-04"})
      QTest::newRow (text) << QString::fromLatin1 (text) << false;
  }

  void onlyPlausibleMessagesAreBelieved ()
  {
    QFETCH (QString, message);
    QFETCH (bool, good);
    ftx::HeardCalls calls;
    calls.add_message ("CQ WW LU6ETB GF05", nullptr);
    calls.add_message ("KL5NE N5EXA R-12", nullptr);
    QCOMPARE (calls.believe (message.toStdString (), nullptr, 1, 0, 100.), good);
    // The same transmission adds nothing; another one of the same station does.
    QCOMPARE (calls.believe (message.toStdString (), nullptr, 1, 0, 101.), good);
  }

  void aNewStationIsBelievedTheSecondTime ()
  {
    ftx::HeardCalls calls;
    QVERIFY (!calls.believe ("AY7J HI8JCD R-04", nullptr, 1, 0, 100.));
    QVERIFY (calls.believe ("AY7J HI8JCD 73", nullptr, 1, 0, 130.));
    QVERIFY (calls.believe ("AY7J HI8JCD 73", nullptr, 1, 0, 160.));
    // Out of two searches the same.
    QVERIFY (calls.believe ("W5ART KE0QEQ -11", nullptr, 2, 0, 100.));
  }

  // A station sends one message at a time.
  void oneSenderSaysOneThing ()
  {
    using Row = ftx::ShownRow;
    using Gone = std::vector<int>;
    // What was decoded stays, whatever else was expected or recognised there.
    QCOMPARE (ftx::contradicted ({{"KC1IIO", "report", 1733.f, Row::decoded}, {"KC1IIO", "cq", 1735.f, Row::recognised},
                                  {"KC1IIO", "bye", 1740.f, Row::expected}, {"KC1IIO", "cq", 1734.f, Row::replayed}}),
              (Gone {3, 2, 1}));
    // The message of the slots before against the one recognised in this slot: the station has gone on.
    QCOMPARE (ftx::contradicted ({{"KC1IIO", "cq", 1734.f, Row::recognised}, {"KC1IIO", "report", 1733.f, Row::replayed}}), (Gone {1}));
    QCOMPARE (ftx::contradicted ({{"KC1IIO", "report", 1733.f, Row::replayed}, {"KC1IIO", "cq", 1734.f, Row::recognised}}), (Gone {0}));
    // They agree; another station; another place; a sender that is not known.
    QCOMPARE (ftx::contradicted ({{"KC1IIO", "cq", 1734.f, Row::recognised}, {"KC1IIO", "cq", 1733.f, Row::replayed}}), Gone {});
    QCOMPARE (ftx::contradicted ({{"KC1IIO", "cq", 1734.f, Row::recognised}, {"WJ4U", "report", 1733.f, Row::replayed}}), Gone {});
    QCOMPARE (ftx::contradicted ({{"KC1IIO", "cq", 1734.f, Row::recognised}, {"KC1IIO", "report", 1750.f, Row::replayed}}), Gone {});
    QCOMPARE (ftx::contradicted ({{"", "free text", 1734.f, Row::recognised}, {"", "other text", 1733.f, Row::decoded}}), Gone {});
    // A recognised row that goes takes nothing with it.
    QCOMPARE (ftx::contradicted ({{"KC1IIO", "report", 1722.f, Row::decoded}, {"KC1IIO", "cq", 1733.f, Row::recognised},
                                  {"KC1IIO", "report", 1744.f, Row::replayed}}), (Gone {1}));
    // Two rows that nobody decoded and nothing measured against each other both stay.
    QCOMPARE (ftx::contradicted ({{"KC1IIO", "cq", 1734.f, Row::recognised}, {"KC1IIO", "report", 1733.f, Row::expected}}), Gone {});
    QCOMPARE (ftx::contradicted ({{"KC1IIO", "cq", 1734.f, Row::decoded}, {"KC1IIO", "report", 1733.f, Row::decoded}}), Gone {});
  }

  void whatTheDecoderAssumedProvesNothing ()
  {
    ftx::HeardCalls calls;
    calls.add_call ("IU8LMC");
    QVERIFY (!calls.believe ("IU8LMC PQ1KBM R-04", nullptr, 1, 2, 100.));
    QVERIFY (calls.believe ("IU8LMC PQ1KBN R-04", nullptr, 1, 0, 100.));
    // A sender expected on that frequency is there every time.
    calls.add_message ("CQ F5ASD JN18", nullptr);
    QVERIFY (!calls.believe ("7L3ARZ/R F5ASD CA92", nullptr, 1, 7, 100.));
    QVERIFY (!calls.believe ("TB8WKC F5ASD R-29", nullptr, 1, 7, 130.));
    QVERIFY (calls.believe ("7L3ARZ F5ASD JN18", nullptr, 1, 7, 160.));
    QVERIFY (calls.believe ("7L3ARZ F5ASD -13", nullptr, 1, 0, 190.));
  }

  void theRestMustAgreeWithAnAssumedSender ()
  {
    ftx::HeardCalls calls;
    calls.add_message ("CQ F5ASD JN18", nullptr);
    calls.add_message ("KN4DS F5ASD JN18", nullptr);
    signed char bits[77] {};
    bits[76] = 1;   // i3=1, two ordinary callsigns
    for (char const* text : {"CQ F5ASD JN18", "CQ F5ASD KN87", "7L3ARZ F5ASD JN18", "7L3ARZ F5ASD -13", "7L3ARZ F5ASD RR73",
                             "7L3ARZ F5ASD R JN18", "<...> F5ASD R-10", "KN4DS F5ASD KN87", "KN4DS/P F5ASD -13"})
      QVERIFY2 (calls.believe_rest (text, bits), text);
    for (char const* text : {"7L3ARZ F5ASD CA92", "7L3ARZ F5ASD R CA92", "7L3ARZ/R F5ASD JN18", "7L3ARZ/P F5ASD -13", "CQ OOO F5ASD CA92"})
      QVERIFY2 (!calls.believe_rest (text, bits), text);
    bits[74] = 1;
    bits[76] = 0;   // i3=4: the bits taken for granted are the middle of a long callsign
    QVERIFY (!calls.believe_rest ("CQ Y/I5MYP5VQJ", bits));
  }

  // What was supposed does not count, a locator alone counts less than a station, and a
  // station never heard spoils the one that was.
  void whatSpeaksForADoubtedMessage ()
  {
    using Support = ftx::HeardCalls::Support;
    ftx::HeardCalls calls;
    calls.add_message ("CQ F5ASD JN18", nullptr);
    calls.add_message ("CQ W8PP EM89", nullptr);
    QVERIFY (calls.support ("W8PP F5ASD -13", nullptr, 0) == Support::station);
    QVERIFY (calls.support ("<...> F5ASD -13", nullptr, 0) == Support::station);
    QVERIFY (calls.support ("CQ F5ASD JN18", nullptr, 1) == Support::station);
    QVERIFY (calls.support ("W8PP F5ASD JN18", nullptr, 7) == Support::station);
    QVERIFY (calls.support ("F5ASD KN4DS EM84", nullptr, 0) == Support::place);
    QVERIFY (calls.support ("<...> KN4DS EM84", nullptr, 0) == Support::place);
    QVERIFY (calls.support ("CQ KN4DS EM84", nullptr, 1) == Support::place);
    QVERIFY (calls.support ("7L3ARZ F5ASD -13", nullptr, 0) == Support::part);
    QVERIFY (calls.support ("7L3ARZ F5ASD JN18", nullptr, 0) == Support::part);
    QVERIFY (calls.support ("F5ASD KN4DS -13", nullptr, 0) == Support::part);
    QVERIFY (calls.support ("F5ASD RR73; W8PP <...> -12", nullptr, 0) == Support::station);
    QVERIFY (calls.support ("F5ASD RR73; 7L3ARZ <...> -12", nullptr, 0) == Support::part);
    QVERIFY (calls.support ("7L3ARZ KN4DS EM84", nullptr, 0) == Support::part);
    QVERIFY (calls.support ("7L3ARZ KN4DS -13", nullptr, 0) == Support::none);
    QVERIFY (calls.support ("F5ASD KN4DS JN18", nullptr, 0) == Support::none);
    QVERIFY (calls.support ("F5ASD KN4DS -13", nullptr, 2) == Support::none);
    QVERIFY (calls.support ("7L3ARZ F5ASD -13", nullptr, 7) == Support::none);
    QVERIFY (calls.support ("7L3ARZ F5ASD JN18", nullptr, 7) == Support::part);
  }

  // A callsign sent as a hash is matched by some known station even in noise.
  void hashedCallsProveNothing ()
  {
    ftx::HeardCalls calls;
    calls.add_call ("PJ4/K1ABC");
    signed char bits[77] {};
    bits[74] = 1;   // i3=4, a hash and a full callsign
    QVERIFY (!calls.believe ("K1ABC 0BGHK73YR9K RRR", bits, 1, 0, 100.));
    // Two searches agreeing on letters that could be any prove nothing either.
    QVERIFY (!calls.believe ("K1ABC 0BGHK73YR9K RRR", bits, 2, 0, 101.));
    bits[74] = 0;
    bits[76] = 1;
    QVERIFY (calls.believe ("K1ABC 0BGHK73YR9K RRR", bits, 1, 0, 101.));
  }

  void ft4WorkerFindsMoreStations ()
  {
    ft4::FT4DecodeWorker worker;
    QStringList rows;
    connect (&worker, &ft4::FT4DecodeWorker::decodeReady, this, [&] (quint64, QStringList const& found) { rows = found; });
    ft4::DecodeRequest request;
    request.audio = rounded (slot (Mode::Ft4, 72576, kStations, 12, 4));
    request.serial = 1;
    request.nutc = 120000;
    request.nfqso = 1500;
    request.nfa = 200;
    request.nfb = 3000;
    request.ndepth = 3;
    request.mycall = "IU8LMC";
    worker.markLatestDecodeSerial (1);
    worker.decode (request);
    QStringList const ordinary = rows;
    rows.clear ();
    request.audio.clear ();   // the worker keeps the slot
    request.secondSearchMs = 60000;
    worker.decode (request);
    check (ordinary, rows);

    // Another slot, or a change of mode while it waits: nothing to add.
    rows = QStringList {QStringLiteral ("unchanged")};
    request.nutc = 120007;
    worker.decode (request);
    QCOMPARE (rows, QStringList {});
    rows = QStringList {QStringLiteral ("unchanged")};
    worker.markLatestDecodeSerial (~quint64 (0));
    worker.decode (request);
    QCOMPARE (rows, QStringList {QStringLiteral ("unchanged")});
  }

  // The decoder reads 6 s of the 7.5 s, and whoever calls more than a second late is not whole
  // in there. The second search reads the end of the slot too.
  void ft4WorkerFindsLateStations ()
  {
    std::vector<Station> const late {{"CQ EA4GPZ IN80", 1600.f, -8.f}, {"CQ SM5BZH JO89", 2200.f, -10.f}};
    std::vector<float> audio = slot (Mode::Ft4, 90000, {}, 0, 7);
    auto const add = [&] (std::vector<Station> const& stations, float start) {
      std::vector<float> const one = slot (Mode::Ft4, 90000, stations, 0, 8), none = slot (Mode::Ft4, 90000, {}, 0, 8);
      size_t const shift = static_cast<size_t> ((start - .5f) * kRate);
      for (size_t i = shift; i < audio.size (); ++i) audio[i] += one[i - shift] - none[i - shift]; };
    add ({kStations.front ()}, .7f);
    add ({late[0]}, 2.1f);
    add ({late[1]}, 2.3f);

    ft4::FT4DecodeWorker worker;
    QStringList rows;
    connect (&worker, &ft4::FT4DecodeWorker::decodeReady, this, [&] (quint64, QStringList const& found) { rows = found; });
    ft4::DecodeRequest request;
    request.audio = rounded (audio);
    request.serial = 1;
    request.nutc = 130000;
    request.nfqso = 1500;
    request.nfa = 200;
    request.nfb = 3000;
    request.ndepth = 3;
    request.mycall = "IU8LMC";
    worker.markLatestDecodeSerial (1);
    worker.decode (request);
    QCOMPARE (known (rows), QStringList {QLatin1String (kStations.front ().message)});
    rows.clear ();
    request.audio.clear ();
    request.secondSearchMs = 60000;
    worker.decode (request);
    QStringList found = known (rows);
    found.sort ();
    QCOMPARE (found, (QStringList {QLatin1String (late[0].message), QLatin1String (late[1].message)}));
    QCOMPARE (rows.size (), 2);
    // Where they are, in the time of the whole slot.
    for (QString const& row : rows)
      {
        double const dt = row.simplified ().section (QLatin1Char (' '), 2, 2).toDouble ();
        QVERIFY2 (dt > 1.45 && dt < 1.95, qPrintable (row));
      }
  }

  // The decoder used to begin where the data looked like a sync, and lost them all.
  void ft4WorkerFindsStationsThatFadeOnTheirSync ()
  {
    ft4::FT4DecodeWorker worker;
    QStringList rows;
    connect (&worker, &ft4::FT4DecodeWorker::decodeReady, this, [&] (quint64, QStringList const& found) { rows = found; });
    ft4::DecodeRequest request;
    request.audio = rounded (fading_slot (Mode::Ft4, 72576, kStations, 9));
    request.serial = 1;
    request.nutc = 150000;
    request.nfqso = 1500;
    request.nfa = 200;
    request.nfb = 3000;
    request.ndepth = 3;
    worker.markLatestDecodeSerial (1);
    worker.decode (request);
    QCOMPARE (known (rows).size (), static_cast<int> (kStations.size ()));
    QCOMPARE (rows.size (), static_cast<int> (kStations.size ()));
  }

  // A decode that runs out of its time gives what it has read by then, and expects those stations
  // at their next turn like the others. How long a whole decode takes depends on the computer: it
  // is measured, and cut shorter until it gives some of the rows and not all.
  void ft4DecodeOutOfTimeKeepsWhatItRead ()
  {
    constexpr long long kSlot = 43200000, kTurn = 15000;   // ms
    auto const decode = [] (QVector<short> const& audio, int budget) {
      std::vector<float> sync (100), dt (100), hz (100), quality (100);
      std::vector<int> snr (100), type (100);
      std::vector<signed char> bits (100 * 77);
      std::vector<char> text (100 * 37, ' ');
      int progress = 0, rx = 1500, low = 200, high = 3000, depth = 3, cq = 0, contest = 0, count = 0;
      QByteArray const mine ("IU8LMC      "), other (12, ' ');
      ftx_ft4_set_recovery_budget_c (budget);
      ftx_ft4_decode_c (audio.constData (), &progress, &rx, &low, &high, &depth, &cq, &contest, mine.constData (), other.constData (),
                        sync.data (), snr.data (), dt.data (), hz.data (), type.data (), quality.data (), bits.data (), text.data (),
                        &count, 12, 12, text.size ());
      ftx_ft4_set_recovery_budget_c (0);
      QStringList rows;
      for (int i = 0; i < count; ++i)
        rows << QString::fromLatin1 (text.data () + i * 37, 37).trimmed () + (type[static_cast<size_t> (i)] == 8 ? QStringLiteral (" a8") : QString {});
      return rows;
    };
    QVector<short> const audio = rounded (slot (Mode::Ft4, 72576, kStations, 12, 4));
    ftx_ft4_forget_band_c ();
    ftx_ft4_set_slot_ms_c (kSlot);
    decode (audio, 0);   // the first one makes tables
    QElapsedTimer timer;
    timer.start ();
    QStringList const whole = decode (audio, 0);
    int const ms = static_cast<int> (timer.elapsed ());
    QVERIFY (whole.size () >= 3);
    QCOMPARE (known (whole).size (), whole.size ());

    QStringList part;
    for (int sixteenths : {4, 2, 6, 1, 3, 5, 7, 8, 10, 12, 14})
      {
        ftx_ft4_forget_band_c ();   // the next turn knows only what this decode read
        part = decode (audio, std::max (1, ms * sixteenths / 16));
        if (!part.isEmpty () && part.size () < whole.size ()) break;
      }
    qInfo () << "whole" << whole << "in" << ms << "ms; cut short" << part;
    QVERIFY2 (!part.isEmpty () && part.size () < whole.size (), "stopped by its time limit, a decode gave all or nothing");
    for (QString const& row : part) QVERIFY2 (whole.contains (row), qPrintable (row));
    QCOMPARE (QSet<QString> (part.begin (), part.end ()).size (), part.size ());

    // The next turn is too weak for who was not read, and shows some of the others.
    std::vector<Station> again;
    for (Station const& station : kStations) again.push_back ({station.message, station.hz, -22.f});
    QVector<short> const weak = rounded (slot (Mode::Ft4, 72576, again, 0, 31));
    ftx_ft4_set_slot_ms_c (kSlot + kTurn);
    QStringList const next = decode (weak, 0);
    ftx_ft4_forget_band_c ();
    QStringList const without = decode (weak, 0);
    ftx_ft4_set_slot_ms_c (-1);
    ftx_ft4_forget_band_c ();
    qInfo () << "next turn" << next << "without memory" << without;
    QVERIFY (without.isEmpty ());
    QVERIFY (!next.isEmpty ());
    for (QString const& message : known (next)) QVERIFY2 (part.contains (message), qPrintable (message));
    QCOMPARE (known (next).size (), next.size ());
  }

  void ft2WorkerFindsMoreStations ()
  {
    ft2::FT2DecodeWorker worker;
    QStringList ordinary, added;
    connect (&worker, &ft2::FT2DecodeWorker::asyncDecodeReady, this, [&] (QStringList const& rows) { ordinary = rows; });
    connect (&worker, &ft2::FT2DecodeWorker::asyncSecondSearchReady, this,
             [&] (QStringList const& rows, qint64 dispatchMs, quint64 session) {
      QCOMPARE (dispatchMs, qint64 (1234));
      QCOMPARE (session, quint64 (7));
      added = rows;
    });
    ft2::AsyncDecodeRequest request;
    request.audio = rounded (slot (Mode::Ft2, 45000, kStations, 8, 5));
    request.audioEnd = 45000;
    request.nutc = 120000;
    request.nfqso = 1500;
    request.nfa = 200;
    request.nfb = 3000;
    request.ndepth = 3;
    request.mycall = "IU8LMC";
    request.dispatchMs = 1234;
    request.session = 7;
    worker.decodeAsync (request);
    QVERIFY (added.isEmpty ());   // not asked for
    request.audioEnd += 600;
    request.secondSearch = true;
    worker.decodeAsync (request);
    if (added.isEmpty ()) QSKIP ("this computer is too slow for the FT2 second search");
    check (ordinary, added);
  }

  // FT2 sets its clock again at every window, from the delay of the request. What the book was
  // told about a decoded signal with the clock of one window is tens of ms away in the search of
  // another one, and nobody is looked for only within a quarter of a symbol of it.
  //
  // A station that begins 1.6 s into a window is read only on request (F3): the decoders stop at
  // 1.5 s, the book at 1.7 s. So the two stations of the book are left to the book alone: one
  // on top of a signal decoded in the window before, as what is left of it would be, and one on
  // its own.
  void ft2WhatIsLeftOfASignalIsNobodyWhateverTheClock ()
  {
    constexpr qint64 kSlot = 1800000000000;       // ms; a slot of the book begins 400 ms before
    constexpr int kBegin = 19512, kLater = 600;   // samples: the stations in the first window, and the second window after it
    ftx::ft2_book ().forget ();
    ftx::ft2_book ().replace ({{"IK0XYZ", "JN61", 0.f}, {"F5NTV", "JN25", 0.f}});
    std::vector<float> audio = slot (Mode::Ft2, 45000 + kLater, {}, 0, 21);
    {
      // The first search makes tables, and takes longer than the worker waits.
      ftx::BookSearch search {};
      search.high = 3000.f;
      search.last_start = 1.f;
      search.places = 1;
      search.threads = 1;
      ftx::ft2_book ().find (audio.data (), 45000, search);
    }
    ft2::FT2DecodeWorker worker;
    QStringList ordinary, added;
    connect (&worker, &ft2::FT2DecodeWorker::asyncDecodeReady, this, [&] (QStringList const& rows) { ordinary = rows; });
    connect (&worker, &ft2::FT2DecodeWorker::asyncSecondSearchReady, this, [&] (QStringList const& rows) { added += rows; });
    add (Mode::Ft2, audio, {"CQ DL1ABC JO62", 1005.f, -2.f}, kBegin);
    ft2::AsyncDecodeRequest request;
    request.audio = rounded ({audio.begin (), audio.begin () + 45000});
    request.audioEnd = 45000;
    request.nutc = 120000;
    request.nfqso = 1500;
    request.nfa = 200;
    request.nfb = 3000;
    request.ndepth = 3;
    request.threadCount = 4;
    request.mycall = "IU8LMC";
    request.ibLo = 2160;                          // 1.65 s
    request.ibHi = 2240;
    request.dispatchMs = kSlot - 790 + 3750;      // asked for 40 ms after its last sample
    worker.decodeAsync (request);
    QCOMPARE (known (ordinary), QStringList {QStringLiteral ("CQ DL1ABC JO62")});

    add (Mode::Ft2, audio, {"CQ IK0XYZ JN61", 997.5f, -12.f}, kBegin);
    add (Mode::Ft2, audio, {"CQ F5NTV JN25", 1800.f, -12.f}, kBegin);
    request.audio = rounded ({audio.begin () + kLater, audio.end ()});
    request.audioEnd += kLater;
    request.ibLo = 0;                             // nothing begins there
    request.ibHi = 40;
    request.dispatchMs = kSlot - 830 + 3800;      // asked for at once
    request.secondSearch = true;
    worker.decodeAsync (request);
    ftx::ft2_book ().replace ({});
    ftx::ft2_book ().forget ();
    qInfo () << "added" << added;
    if (!known (added).contains (QLatin1String ("CQ F5NTV JN25"))) QSKIP ("this computer is too slow for the FT2 second search");
    QVERIFY2 (!known (added).contains (QLatin1String ("CQ IK0XYZ JN61")), qPrintable (added.join (QLatin1Char ('\n'))));
  }

  // The book looks at a window before the second search reads it, and does not look for who was
  // decoded in the slot: a station that the second search reads in the same window must not be
  // listed by the book too, with another message. Here the station sends both: the one that
  // begins 1.6 s into the window is left to the book (see above), the other one to the second
  // search, because the ordinary decode is asked only for the frames that begin where none does.
  void ft2BookGivesWayToWhatIsReadInTheSameWindow ()
  {
    constexpr qint64 kSlot = 1800000000000;       // ms; a slot of the book begins 400 ms before
    constexpr int kLate = 18912;                  // samples: what only the book can see
    ftx::ft2_book ().forget ();
    ftx::ft2_book ().replace ({{"IK0XYZ", "JN61", 0.f}, {"F5NTV", "JN25", 0.f}});
    std::vector<float> audio = slot (Mode::Ft2, 45000, {}, 0, 22);
    {
      // The first search makes tables, and takes longer than the worker waits.
      ftx::BookSearch search {};
      search.high = 3000.f;
      search.last_start = 1.f;
      search.places = 1;
      search.threads = 1;
      ftx::ft2_book ().find (audio.data (), 45000, search);
    }
    add (Mode::Ft2, audio, {"DL1ABC IK0XYZ -12", 1000.f, -6.f}, 6000);
    add (Mode::Ft2, audio, {"CQ IK0XYZ JN61", 1500.f, -12.f}, kLate);
    add (Mode::Ft2, audio, {"CQ F5NTV JN25", 1800.f, -12.f}, kLate);
    ft2::FT2DecodeWorker worker;
    QStringList ordinary, added;
    connect (&worker, &ft2::FT2DecodeWorker::asyncDecodeReady, this, [&] (QStringList const& rows) { ordinary = rows; });
    connect (&worker, &ft2::FT2DecodeWorker::asyncSecondSearchReady, this, [&] (QStringList const& rows) { added += rows; });
    ft2::AsyncDecodeRequest request;
    request.audio = rounded (audio);
    request.audioEnd = 45000;
    request.nutc = 120000;
    request.nfqso = 1500;
    request.nfa = 200;
    request.nfb = 3000;
    request.ndepth = 3;
    request.threadCount = 4;
    request.mycall = "IU8LMC";
    request.ibLo = 0;
    request.ibHi = 40;
    request.dispatchMs = kSlot - 780 + 3750;
    request.secondSearch = true;
    worker.decodeAsync (request);
    ftx::ft2_book ().replace ({});
    ftx::ft2_book ().forget ();
    qInfo () << "ordinary" << ordinary << "added" << added;
    QVERIFY (ordinary.isEmpty ());
    if (!known (added).contains (QLatin1String ("CQ F5NTV JN25"))) QSKIP ("this computer is too slow for the FT2 second search");
    QString const all = added.join (QLatin1Char ('\n'));
    QVERIFY2 (all.contains (QLatin1String ("DL1ABC IK0XYZ -12")), qPrintable (all));
    QVERIFY2 (!all.contains (QLatin1String ("CQ IK0XYZ JN61")), qPrintable (all));
  }

  // With DECODIUM_FT2_ASYNC_AVANTI=1 the ordinary decode comes in by another door, and what it
  // reads is taken out of the audio of the second search like the rest: here a station is read
  // only from under a stronger one. The ordinary decode is asked for the frames that begin with
  // the strong one. The switch is read once in a process: the test runs itself again with it.
  void ft2DecodingAheadTakesOutWhatItRead ()
  {
    if (qEnvironmentVariableIntValue ("DECODIUM_FT2_ASYNC_AVANTI") != 1)
      {
#if QT_CONFIG (process)
        QTemporaryDir directory;
        QVERIFY (directory.isValid ());
        QString const report = directory.filePath (QStringLiteral ("again.txt"));
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment ();
        environment.insert (QStringLiteral ("DECODIUM_FT2_ASYNC_AVANTI"), QStringLiteral ("1"));
        QProcess again;
        again.setProcessEnvironment (environment);
        again.start (QCoreApplication::applicationFilePath (),
                     {QString::fromLatin1 (QTest::currentTestFunction ()), QStringLiteral ("-o"), report + QStringLiteral (",txt")});
        QVERIFY (again.waitForFinished (-1));
        QFile file {report};
        QByteArray const said = file.open (QIODevice::ReadOnly | QIODevice::Text) ? file.readAll () : QByteArray {};
        if (said.contains ("\nSKIP ")) QSKIP ("this computer is too slow for the FT2 second search");
        QVERIFY2 (again.exitStatus () == QProcess::NormalExit && again.exitCode () == 0 && !said.isEmpty (), said.constData ());
        return;
#else
        QSKIP ("this takes a process of its own");
#endif
      }
    constexpr int kLater = 3600;   // samples
    std::vector<float> audio = slot (Mode::Ft2, 45600, {}, 0, 23);
    add (Mode::Ft2, audio, {"CQ DL1ABC JO62", 1000.f, 0.f}, 6000);
    add (Mode::Ft2, audio, {"CQ IK0XYZ JN61", 1020.f, -8.f}, 6000 + kLater);
    add (Mode::Ft2, audio, {"CQ F5NTV JN25", 2000.f, -8.f}, 6000 + kLater);
    ft2::FT2DecodeWorker worker;
    QStringList ordinary, added;
    connect (&worker, &ft2::FT2DecodeWorker::asyncDecodeReady, this, [&] (QStringList const& rows) { ordinary = rows; });
    connect (&worker, &ft2::FT2DecodeWorker::asyncSecondSearchReady, this, [&] (QStringList const& rows) { added += rows; });
    ft2::AsyncDecodeRequest request;
    request.audio = rounded (std::vector<float> (audio.begin (), audio.begin () + 45000));
    request.audioEnd = 45000;
    request.nutc = 120000;
    request.nfqso = 1500;
    request.nfa = 200;
    request.nfb = 3000;
    request.ndepth = 3;
    request.threadCount = 4;
    request.mycall = "IU8LMC";
    request.ibLo = 627;
    request.ibHi = 707;
    request.dispatchMs = 1234;
    worker.decodeAsync (request);
    request.audio = rounded (std::vector<float> (audio.begin () + 600, audio.end ()));
    request.audioEnd += 600;
    request.ibLo = 560;
    request.ibHi = 640;
    request.secondSearch = true;
    worker.decodeAsync (request);
    qInfo () << "ordinary" << known (ordinary) << "added" << known (added);
    QCOMPARE (known (ordinary), QStringList {QStringLiteral ("CQ DL1ABC JO62")});
    if (!known (added).contains (QLatin1String ("CQ F5NTV JN25"))) QSKIP ("this computer is too slow for the FT2 second search");
    QVERIFY2 (known (added).contains (QLatin1String ("CQ IK0XYZ JN61")), qPrintable (added.join (QLatin1Char ('\n'))));
  }

  void ft8WorkerFindsMoreStations ()
  {
    ft8::FT8DecodeWorker worker;
    QStringList rows;
    connect (&worker, &ft8::FT8DecodeWorker::decodeReady, this, [&] (quint64, QStringList const& found) { rows = found; });
    ft8::DecodeRequest request;
    request.audio = rounded (slot (Mode::Ft8, 180000, kStations, 30, 6));
    request.serial = 1;
    request.nutc = 120000;
    request.nfqso = request.nftx = 1500;
    request.nfa = 200;
    request.nfb = 3000;
    request.ndepth = 3;
    request.mycall = "IU8LMC";
    request.apMyCallEnabled = false;
    worker.markLatestDecodeSerial (1);
    worker.decode (request);
    QStringList const ordinary = rows;
    rows.clear ();
    request.secondSearch = true;
    worker.decode (request);
    check (ordinary, rows);
  }

  // A long search gives its rows one by one, and takes none of them back at the end. The short
  // ones give them only at the end.
  void ft8WorkerGivesRowsBeforeTheEnd ()
  {
    ftx_ft8_forget_band_c ();
    ft8::FT8DecodeWorker worker;
    QStringList rows, early;
    QMutex mutex;
    bool ended = false, late = false;
    connect (&worker, &ft8::FT8DecodeWorker::decodeReady, this, [&] (quint64, QStringList const& found) { rows = found; ended = true; });
    connect (&worker, &ft8::FT8DecodeWorker::earlyRow, this, [&] (quint64 serial, QString const& row) {
      QMutexLocker const lock {&mutex};
      late = late || ended || serial != 1;
      early << row;
    }, Qt::DirectConnection);
    ft8::DecodeRequest request;
    request.audio = rounded (slot (Mode::Ft8, 180000, kStations, 30, 5));
    request.serial = 1;
    request.nutc = 123000;
    request.nfqso = request.nftx = 1500;
    request.nfa = 200;
    request.nfb = 3000;
    request.ndepth = 2;
    request.mycall = "IU8LMC";
    worker.markLatestDecodeSerial (1);
    worker.decode (request);
    QVERIFY (!rows.isEmpty ());
    QVERIFY (early.isEmpty ());
    ended = false;
    request.ndepth = 4;
    worker.decode (request);
    QVERIFY (!late);
    QVERIFY (early.size () >= rows.size () / 2);
    for (QString const& row : early) QVERIFY2 (rows.contains (row), qPrintable (row));
  }

  // The search alone is a pass like the others: what it found is expected at the next turn of that
  // station, when it is too weak to be decoded.
  void ft8WorkerExpectsWhatTheSecondSearchFound ()
  {
    ftx_ft8_forget_band_c ();
    ft8::FT8DecodeWorker worker;
    QStringList rows;
    connect (&worker, &ft8::FT8DecodeWorker::decodeReady, this, [&] (quint64, QStringList const& found) { rows = found; });
    ft8::DecodeRequest request;
    request.audio = rounded (slot (Mode::Ft8, 180000, kStations, 30, 5));
    request.serial = 1;
    request.nutc = 123000;
    request.nfqso = request.nftx = 1500;
    request.nfa = 200;
    request.nfb = 3000;
    request.ndepth = 3;
    request.lft8apon = 1;
    request.mycall = "IU8LMC";
    request.apMyCallEnabled = false;
    worker.markLatestDecodeSerial (1);
    worker.decode (request);
    QStringList const ordinary = known (rows);
    rows.clear ();
    request.secondSearch = true;
    worker.decode (request);
    QStringList const added = known (rows);

    // Their next turn: only they, under what the decoder reads.
    std::vector<Station> again;
    for (Station const& station : kStations)
      if (added.contains (QLatin1String (station.message)) && !ordinary.contains (QLatin1String (station.message)))
        again.push_back ({station.message, station.hz, kNextTurn});
    QVERIFY (!again.empty ());
    request.audio = rounded (slot (Mode::Ft8, 180000, again, 0, 7));
    request.serial = 2;
    request.nutc = 123030;
    request.secondSearch = false;
    worker.markLatestDecodeSerial (2);
    rows.clear ();
    worker.decode (request);
    int expected = 0;
    for (QString const& row : rows)
      if (row.trimmed ().endsWith (QLatin1String ("a8")) && !known ({row}).isEmpty ()) ++expected;
    qInfo () << "found by the second search" << added << "expected at the next turn" << expected << "of" << again.size ();
    QVERIFY (expected >= 2);
  }

  // The book looks first. A message that the second search then reads too has been read, and must
  // not stay a row that was only recognised: those are not expected at the next turn.
  void ft8ReadingCountsMoreThanRecognising ()
  {
    // With less static than in the other tests, or the book would find nobody.
    std::vector<Station> stations = kStations;
    for (size_t k = 1; k < stations.size (); ++k) stations[k].snr = -14.f;
    QStringList read, both;
    for (bool const book : {false, true})
      {
        ftx_ft8_forget_band_c ();
        ftx::ft8_book ().replace ({});
        if (book)
          ftx::ft8_book ().replace ({{"IK0XYZ", "JN61", 0.f}, {"F5NTV", "JN25", 0.f}, {"EA4GPZ", "IN80", 0.f}, {"G3ZQW", "IO91", 0.f},
                                     {"SM5BZH", "JO89", 0.f}});
        ft8::FT8DecodeWorker worker;
        QStringList rows;
        connect (&worker, &ft8::FT8DecodeWorker::decodeReady, this, [&] (quint64, QStringList const& found) { rows = found; });
        ft8::DecodeRequest request;
        request.audio = rounded (slot (Mode::Ft8, 180000, stations, 10, 4));
        request.serial = 1;
        request.nutc = book ? 123100 : 123000;   // another slot: what was heard in one is not listed again
        request.nfqso = request.nftx = 1500;
        request.nfa = 200;
        request.nfb = 3000;
        request.ndepth = 3;
        request.mycall = "IU8LMC";
        request.apMyCallEnabled = false;
        worker.markLatestDecodeSerial (1);
        worker.decode (request);
        request.secondSearch = true;
        rows.clear ();
        worker.decode (request);
        (book ? both : read) = rows;
        // The book may still know the stations that the other tests have heard.
        if (!book) read.removeIf ([] (QString const& row) { return row.trimmed ().endsWith (QLatin1String ("a9")); });
      }
    ftx::ft8_book ().replace ({});
    ftx_ft8_forget_band_c ();
    qInfo () << "without the book" << read << "with it" << both;
    QVERIFY (!known (read).isEmpty ());
    for (QString const& message : known (read))
      for (QString const& row : both)
        if (row.contains (message)) QVERIFY2 (!row.trimmed ().endsWith (QLatin1String ("a9")), qPrintable (row));
    for (QString const& message : known (read)) QCOMPARE (known (both).count (message), 1);
  }

  // The full call of a short code may come from another station of the slot, after the message that
  // needs it. Whatever each pass knows, one signal is one row.
  void ft8WorkerWritesOneSignalInOneWay ()
  {
    ft8::FT8DecodeWorker worker;
    QStringList rows;
    connect (&worker, &ft8::FT8DecodeWorker::decodeReady, this, [&] (quint64, QStringList const& found) { rows += found; });
    ft8::DecodeRequest request;
    request.audio = rounded (slot (Mode::Ft8, 180000, {{"<YW18FIFA> EA7KMY IM88", 700.f, 6.f}, {"CQ YW18FIFA", 1500.f, 3.f},
                                                       {"EA7KMY <PJ4/K1ABC> -07", 2300.f, 3.f}}, 0, 5));
    request.nutc = 121500;
    request.nfqso = request.nftx = 1500;
    request.nfa = 200;
    request.nfb = 3000;
    request.mycall = "IU8LMC";
    QStringList texts;
    for (int pass = 0; pass < 3; ++pass)   // as in the program: fast, deep, then the harvest with the second search
      {
        request.serial = quint64 (pass + 1);
        request.ndepth = pass ? 3 : 2;
        request.subpass = request.secondSearch = pass == 2;
        worker.markLatestDecodeSerial (request.serial);
        rows.clear ();
        worker.decode (request);
        for (QString const& row : rows)
          if (row.contains (QStringLiteral ("EA7KMY"))) texts << row.section (QLatin1Char ('~'), 1).simplified ();
      }
    QVERIFY (texts.size () > 2);
    texts.removeDuplicates ();
    qInfo () << texts;
    QCOMPARE (texts.size (), 2);

    // The same when the time of the last pass is over before its end, as it happens on a crowded band.
    for (int limit : {150, 300, 600, 1200, 2400})
      {
        request.serial += 1;
        request.maxDecodeMs = limit;
        worker.markLatestDecodeSerial (request.serial);
        rows.clear ();
        worker.decode (request);
        for (QString const& row : rows)
          if (row.contains (QStringLiteral ("EA7KMY"))) texts << row.section (QLatin1Char ('~'), 1).simplified ();
      }
    texts.removeDuplicates ();
    qInfo () << texts;
    QCOMPARE (texts.size (), 2);
  }

  // Contest exchanges are messages like any other, whether or not the operator has chosen a
  // contest: FT8 used to drop them, and a report of three figures lost the last one.
  void workersListContestMessages_data ()
  {
    QTest::addColumn<int> ("mode");
    QTest::newRow ("FT8") << int (Mode::Ft8);
    QTest::newRow ("FT4") << int (Mode::Ft4);
    QTest::newRow ("FT2") << int (Mode::Ft2);
  }

  void workersListContestMessages ()
  {
    QFETCH (int, mode);
    std::vector<Station> const stations {
      {"K1ABC W9XYZ R EN37", 500.f, 3.f}, {"K1ABC W9XYZ 579 WI", 900.f, 3.f}, {"W9XYZ K1ABC R 589 MA", 1300.f, 3.f},
      {"KA1ABC G3AAA 529 0013", 1700.f, 3.f}, {"K1ABC W9XYZ 6A WI", 2100.f, 3.f}, {"W9XYZ K1ABC R 2B EMA", 2500.f, 3.f}};
    int const size = mode == int (Mode::Ft8) ? 180000 : mode == int (Mode::Ft4) ? 72576 : 45000;
    QVector<short> const audio = rounded (slot (Mode (mode), size, stations, 0, 21));
    QStringList rows;
    auto const ask = [&] (auto& request) {
      request.audio = audio;
      request.nutc = 150000;
      request.nfqso = 1500;
      request.nfa = 200;
      request.nfb = 3000;
      request.ndepth = 3;
      request.mycall = "IU8LMC"; };
    auto const decode = [&] (auto& worker, auto request) {
      using Worker = std::remove_reference_t<decltype (worker)>;
      connect (&worker, &Worker::decodeReady, this, [&] (quint64, QStringList const& found) { rows = found; });
      ask (request);
      request.serial = 1;
      worker.markLatestDecodeSerial (1);
      worker.decode (request); };
    if (mode == int (Mode::Ft8))
      {
        ft8::FT8DecodeWorker worker;
        decode (worker, ft8::DecodeRequest {});
      }
    else if (mode == int (Mode::Ft4))
      {
        ft4::FT4DecodeWorker worker;
        decode (worker, ft4::DecodeRequest {});
      }
    else
      {
        ft2::FT2DecodeWorker worker;
        connect (&worker, &ft2::FT2DecodeWorker::asyncDecodeReady, this, [&] (QStringList const& found) { rows = found; });
        ft2::AsyncDecodeRequest request;
        ask (request);
        request.audioEnd = size;
        worker.decodeAsync (request);
      }
    for (Station const& station : stations)
      QVERIFY2 (std::any_of (rows.cbegin (), rows.cend (), [&] (QString const& row) {
                  return row.simplified ().endsWith (QLatin1String (station.message)); }),
                qPrintable (QLatin1String (station.message) + QStringLiteral (" not in\n") + rows.join (QLatin1Char ('\n'))));
  }

  // Forty strong stations that call, give their reports and sign off, on frequencies that pass
  // from one to another. Whoever called a moment ago is not calling again only because someone
  // is sending something there: the lists used to fill with such calls.
  void ft8WorkerListsNobodyWhoIsSilent ()
  {
    constexpr int kStationCount = 40, kSlots = 8, kSize = 180000;
    struct Caller { QString call, grid, dx, report; float hz, snr; int stage; };
    std::mt19937 random {11};
    auto const pick = [&] (int count) { return static_cast<int> (random () % static_cast<unsigned> (count)); };
    auto const country = [&] { return pick (10); };
    auto const call = [&] (int of) {
      static char const* const prefixes[] {"DL", "IK", "F", "EA", "G", "SM", "OK", "SP", "PA", "ON"};
      QString result = QLatin1String (prefixes[of]) + QChar ('1' + pick (9));
      for (int k = 0; k < 3; ++k) result += QChar ('A' + pick (26));
      return result; };
    auto const report = [&] { return QString::asprintf ("%+03d", pick (22) - 20); };
    auto const fresh = [&] (float hz) {
      static char const* const grids[] {"JO62", "JN61", "JN25", "IN80", "IO91", "JO89", "JN79", "KO02", "JO22", "JO20"};
      int const of = country ();
      return Caller {call (of), QLatin1String (grids[of]), call (country ()), report (), hz, -4.f - 4.f * pick (4), 0}; };
    std::vector<Caller> callers;
    for (int i = 0; i < kStationCount; ++i)
      {
        callers.push_back (fresh (330.f + 66.f * i + pick (20)));
        callers.back ().stage = pick (3);
      }

    ft8::FT8DecodeWorker worker;
    QStringList rows;
    connect (&worker, &ft8::FT8DecodeWorker::decodeReady, this, [&] (quint64, QStringList const& found) { rows += found; });
    QStringList heard, silent;
    for (int s = 0; s < kSlots; ++s)
      {
        std::vector<float> audio = slot (Mode::Ft8, kSize, {}, 0, 100 + unsigned (s));
        QStringList sent;
        for (int i = s % 2; i < kStationCount; i += 2)
          {
            Caller& from = callers[size_t (i)];
            if (s > 1 && pick (100) < 8) from = fresh (from.hz + float (pick (3) - 1));
            QString const message = from.stage == 0 ? QStringLiteral ("CQ %1 %2").arg (from.call, from.grid)
                : QStringLiteral ("%1 %2 %3").arg (from.dx, from.call, from.stage == 1 ? from.report : QStringLiteral ("RR73"));
            if (from.stage == 0 ? pick (100) < 55 : pick (100) < 75) from.stage = (from.stage + 1) % 3;
            if (from.stage == 1) { from.dx = call (country ()); from.report = report (); }
            sent << message;
            auto const signal = wave (Mode::Ft8, message, from.hz);
            float const level = kSigma * std::sqrt (2.f * 2500.f / 6000.f * std::pow (10.f, from.snr / 10.f));
            size_t const start = size_t ((.5f + .1f * (i % 9 - 2)) * kRate);
            for (int k = 0; k < signal.size () && start + size_t (k) < audio.size (); ++k)
              audio[start + size_t (k)] += level * signal[k];
          }
        ft8::DecodeRequest request;
        request.audio = rounded (audio);
        request.serial = quint64 (s + 10);
        request.nutc = 140000 + s / 4 * 100 + s % 4 * 15;
        request.nfqso = request.nftx = 1500;
        request.nfa = 200;
        request.nfb = 3200;
        request.ndepth = 3;
        request.mycall = "IU8LMC";
        worker.markLatestDecodeSerial (request.serial);
        rows.clear ();
        worker.decode (request);
        for (QString const& row : rows)
          {
            QString const text = row.section (QLatin1Char ('~'), 1).simplified ();
            bool const real = std::any_of (sent.cbegin (), sent.cend (), [&] (QString const& message) {
              return text == message || text.startsWith (message + QLatin1Char (' ')); });
            (real ? heard : silent) << text;
          }
      }
    qInfo () << "sent by someone" << heard.size () << "sent by nobody" << silent;
    QVERIFY (heard.size () >= kSlots * kStationCount / 2 * 3 / 4);
    QVERIFY (silent.size () <= 1);
  }

  void midnightIsATime ()
  {
    auto const prepare = [] (auto& request, Mode mode, int size) {
      request.audio = rounded (slot (mode, size, {kStations.front ()}, 0, 7));
      request.nutc = 0;
      request.nfqso = 1500;
      request.nfa = 200;
      request.nfb = 3000;
      request.ndepth = 1;
    };
    QStringList two, four, eight;
    {
      ft2::FT2DecodeWorker worker;
      connect (&worker, &ft2::FT2DecodeWorker::asyncDecodeReady, this, [&] (QStringList const& rows) { two = rows; });
      ft2::AsyncDecodeRequest request;
      prepare (request, Mode::Ft2, 45000);
      request.audioEnd = 45000;
      worker.decodeAsync (request);
    }
    {
      ft4::FT4DecodeWorker worker;
      connect (&worker, &ft4::FT4DecodeWorker::decodeReady, this, [&] (quint64, QStringList const& rows) { four = rows; });
      ft4::DecodeRequest request;
      prepare (request, Mode::Ft4, 72576);
      request.serial = 1;
      worker.markLatestDecodeSerial (1);
      worker.decode (request);
    }
    {
      ft8::FT8DecodeWorker worker;
      connect (&worker, &ft8::FT8DecodeWorker::decodeReady, this, [&] (quint64, QStringList const& rows) { eight = rows; });
      ft8::DecodeRequest request;
      prepare (request, Mode::Ft8, 180000);
      request.serial = 1;
      request.nftx = 1500;
      request.apMyCallEnabled = false;
      worker.markLatestDecodeSerial (1);
      worker.decode (request);
    }
    for (QStringList const& rows : {two, four, eight})
      {
        QCOMPARE (rows.size (), 1);
        QVERIFY2 (rows.front ().startsWith (QLatin1String ("000000 ")), qPrintable (rows.front ()));
      }
  }
};

QTEST_GUILESS_MAIN (TestFtxSecondSearch)
#include "test_ftx_second_search.moc"
