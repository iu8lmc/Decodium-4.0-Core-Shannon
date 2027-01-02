// The stations heard in the past (Detector/FtxStationBook.hpp) and what the decoders remember
// of the last minutes (Detector/FtxKnownMessages.hpp, Detector/FtxSlotClock.hpp).
#include <functional>
#include <QtTest>

#include <algorithm>
#include <cmath>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "Detector/FtxKnownMessages.hpp"
#include "Detector/FtxResidualSearch.hpp"
#include "Detector/FtxSlotClock.hpp"
#include "Detector/FtxStationBook.hpp"
#include "Modulator/FtxMessageEncoder.hpp"
#include "Modulator/FtxWaveformGenerator.hpp"

// The callsigns that the decoders of this thread know by their hash.
extern "C"
{
  void legacy_pack77_save_hash_call_c (char const c13[13], int* n10, int* n12, int* n22);
  void legacy_pack77_unpack28_c (int n28, char c13[13], bool* success);
}

using namespace decodium;

Q_DECLARE_METATYPE (ftx::StationBook*)

namespace
{
constexpr float kRate = 12000.f, kSigma = 300.f;
constexpr long long kNoon = 12LL * 3600 * 1000;

struct Mode
{
  char const* name;
  ftx::StationBook& (*book) ();
  int size;             // samples of one slot
  int turn;             // ms
  float start;          // s
  float first;          // s, of the first symbol: FT4 and FT2 have one of ramp before it
  float weak;           // dB: below what the decoder can read
  QVector<float> (*wave) (QString const& message, float hz);
};

QVector<float> ft8_wave (QString const& message, float hz)
{
  auto const code = txmsg::encodeFt8 (message);
  return txwave::generateFt8Wave (code.tones.constData (), code.tones.size (), 1920, 2.f, kRate, hz);
}

QVector<float> ft4_wave (QString const& message, float hz)
{
  auto const code = txmsg::encodeFt4 (message);
  return txwave::generateFt4Wave (code.tones.constData (), code.tones.size (), 576, kRate, hz);
}

QVector<float> ft2_wave (QString const& message, float hz)
{
  auto const code = txmsg::encodeFt2 (message);
  return txwave::generateFt2Wave (code.tones.constData (), code.tones.size (), 288, kRate, hz);
}

Mode const kModes[] {
  {"FT8", ftx::ft8_book, 180000, 30000, .5f, .5f, -23.f, ft8_wave},
  {"FT4", ftx::ft4_book, 72576, 15000, .5f, .548f, -19.f, ft4_wave},
  {"FT2", ftx::ft2_book, 45000, 7500, .5f, .524f, -16.f, ft2_wave}};

// The same numbers with any standard library, unlike std::normal_distribution.
float normal (std::mt19937& random)
{
  double const first = (static_cast<double> (random ()) + .5) / 4294967296., second = (static_cast<double> (random ()) + .5) / 4294967296.;
  return static_cast<float> (std::sqrt (-2. * std::log (first)) * std::cos (6.283185307179586 * second));
}

struct Sent { char const* message; float hz; float snr; };

std::vector<float> slot (Mode const& mode, std::vector<Sent> const& sent, unsigned seed)
{
  std::mt19937 random {seed};
  std::vector<float> audio (static_cast<size_t> (mode.size));
  for (float& value : audio) value = kSigma * normal (random);
  size_t const start = static_cast<size_t> (mode.start * kRate);
  for (Sent const& one : sent)
    {
      auto const signal = mode.wave (QString::fromLatin1 (one.message), one.hz);
      float const level = kSigma * std::sqrt (2.f * 2500.f / 6000.f * std::pow (10.f, one.snr / 10.f));
      for (int i = 0; i < signal.size () && start + static_cast<size_t> (i) < audio.size (); ++i)
        audio[start + static_cast<size_t> (i)] += level * signal[i];
    }
  return audio;
}

// Stations that do not exist, and the ones of the test.
std::vector<ftx::BookStation> stations (std::vector<ftx::BookStation> list, int count)
{
  std::mt19937 random {7};
  auto const pick = [&] (unsigned n) { return static_cast<char> (random () % n); };
  static char const* const prefixes[] {"DL", "IK", "F", "EA", "G", "SM", "OK", "SP", "K", "W", "JA", "PY"};
  for (int i = 0; i < count; ++i)
    {
      std::string call = prefixes[static_cast<size_t> (pick (12))];
      call += static_cast<char> ('0' + pick (10));
      for (int k = 0; k < 3; ++k) call += static_cast<char> ('A' + pick (26));
      list.push_back ({call, std::string {static_cast<char> ('A' + pick (18)), static_cast<char> ('A' + pick (18)),
                                          static_cast<char> ('0' + pick (10)), static_cast<char> ('0' + pick (10))}, 0.f});
    }
  return list;
}

QStringList found (Mode const& mode, std::vector<float> const& audio, long long now, char const* mine = "", float low = 200.f, float high = 3000.f)
{
  QStringList result;
  for (ftx::Sighting const& one : mode.book ().find (audio.data (), static_cast<int> (audio.size ()),
                                                     {low, high, 0.f, 1.1f, 500, 4, now, mine, {}, false}))
    result << QStringLiteral ("%1 @%2").arg (QString::fromStdString (one.message)).arg (qRound (one.hz / 10.f) * 10);
  result.sort ();
  return result;
}

// What the decoders print, and what they should never print.
char const* const kAnyText[] {
  "", " ", "    ", "A", "R", "R ", "CQ", "CQ ", "<...>", "<...> <...>", "cq k1abc fn42", "w9xyz k1abc r-07",
  "CQ K1ABC R 1", "TU K1ABC R 5", "CQ K1ABC R", "CQ K1ABC R ", "W9XYZ K1ABC R", "W9XYZ K1ABC R-", "W9XYZ K1ABC -", "W9XYZ K1ABC +", "W9XYZ K1ABC R+1",
  "W9XYZ K1ABC R FN4", "W9XYZ K1ABC R FN42", "W9XYZ K1ABC R RR73", "W9XYZ K1ABC FN42", "W9XYZ K1ABC RR73", "W9XYZ K1ABC RRR", "W9XYZ K1ABC 73", "W9XYZ K1ABC",
  "W9XYZ K1ABC -07", "W9XYZ K1ABC R-07", "W9XYZ K1ABC +QRP", "W9XYZ K1ABC R 73",
  "W9XYZ K1ABC 1D EMA", "W9XYZ K1ABC R 1D EMA", "K1ABC W9XYZ 6A WI", "W9XYZ K1ABC R 17B EMA",                         // Field Day
  "TU; W9XYZ K1ABC 579 MA", "TU; W9XYZ K1ABC R 579 MA", "W9XYZ K1ABC 559 0013", "W9XYZ K1ABC R 559 0013",             // RTTY Roundup
  "<G4ABC> <PA9XYZ> R 570007 JO22DB", "<PA9XYZ> <G4ABC> 570007 JO22DB", "<...> <...> R 570007 JO22DB",                // EU VHF
  "123456789ABCDEF012", "0",                                                                                          // telemetry
  "TNX BOB 73 GL", "CQ K1ABC TEST", "5NN K1ABC TU", "K1ABC  W9XYZ", "W9XYZ  K1ABC  R 1", "K1ABC K1ABC K1ABC", "K1ABC K1ABC FN42", "AB K1ABC FN42",
  "<...> K1ABC -11", "<...> K1ABC FN42", "<PJ4/K1ABC> W9XYZ -11", "<W9XYZ> PJ4/K1ABC RR73", "CQ PJ4/K1ABC", "PJ4/K1ABC <W9XYZ> 73", "<W9XYZ> YW18FIFA RR73",
  "W9XYZ K1ABC/P R-11", "W9XYZ/R K1ABC/R R FN42", "CQ K1ABC/P FN42", "K1ABC/P K1ABC FN42",
  "K1ABC RR73; W9XYZ <KH1/KH7Z> -08", "W9XYZ RR73; K1ABC <...> +02", "CQ DX K1ABC FN42", "CQ 313 K1ABC FN42", "CQ TEST K1ABC FN42 ?", "CQ K1ABC FN42 a1",
  "K1ABC FN42 37", "<PJ4/K1ABC> FK52UD", "CQ K1ABC FN42 AND MUCH MORE THAN 37 CHARACTERS OF TEXT"};

// Who the decoders say has sent a text, and every other word of it.
std::vector<std::string> senders_of (std::string const& text)
{
  std::vector<std::string> result {ftx::sender_of (text, nullptr), "K1ABC"};
  std::istringstream in {text};
  for (std::string word; in >> word;) result.push_back (word);
  return result;
}

ftx::KnownMessage message (char const* text, long long slot)
{
  ftx::KnownMessage result {slot, 1000.f, .1f, {}, text};
  auto const code = txmsg::encodeFt8 (QString::fromLatin1 (text));
  for (int i = 0; i < 77; ++i) result.bits[static_cast<size_t> (i)] = static_cast<signed char> (code.msgbits.at (i));
  return result;
}
}

class TestFtxStationBook : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void init () { for (Mode const& mode : kModes) mode.book ().forget (); }

  void onlyStationsOfTheBookAreFound_data ()
  {
    QTest::addColumn<int> ("which");
    for (int i = 0; i < 3; ++i) QTest::newRow (kModes[i].name) << i;
  }

  void onlyStationsOfTheBookAreFound ()
  {
    QFETCH (int, which);
    Mode const& mode = kModes[which];
    int seen = 0;
    for (unsigned seed = 1; seed <= 6; ++seed)
      {
        mode.book ().forget ();
        mode.book ().replace (stations ({{"IK0XYZ", "JN61", 1.f}, {"DL1ABC", "JO62", 1.f}}, 2000));
        auto const audio = slot (mode, {{"CQ IK0XYZ JN61", 900.f, mode.weak}, {"CQ F5NTV JN25", 1800.f, 0.f}}, seed);
        QStringList const rows = found (mode, audio, kNoon);
        QVERIFY2 (rows.isEmpty () || rows == QStringList {"CQ IK0XYZ JN61 @900"}, qPrintable (rows.join (", ")));
        seen += static_cast<int> (rows.size ());
        // The same audio, once nobody knows of that station.
        mode.book ().forget ();
        mode.book ().replace (stations ({{"DL1ABC", "JO62", 1.f}}, 2000));
        QCOMPARE (found (mode, audio, kNoon), QStringList {});
      }
    qInfo () << mode.name << "seen" << seen << "times of 6";
    QVERIFY (seen >= 3);
  }

  // Somebody who has just been called may be called again: the first word is learnt on the air.
  void theStationsBeingCalledAreLearnt_data () { onlyStationsOfTheBookAreFound_data (); }

  void theStationsBeingCalledAreLearnt ()
  {
    QFETCH (int, which);
    Mode const& mode = kModes[which];
    mode.book ().replace (stations ({{"IK0XYZ", "JN61", 1.f}}, 500));
    auto const audio = slot (mode, {{"PJ4AA IK0XYZ JN61", 900.f, mode.weak + 3.f}}, 3);
    QCOMPARE (found (mode, audio, kNoon), QStringList {});
    mode.book ().decoded ("CQ PJ4AA FK52", "PJ4AA", 1200.f, .5f, kNoon - mode.turn / 2);
    QCOMPARE (found (mode, audio, kNoon), QStringList {"PJ4AA IK0XYZ JN61 @900"});
    // Who has no ordinary callsign is called by its hash.
    mode.book ().forget ();
    auto const hashed = slot (mode, {{"<PJ4/K1ABC> IK0XYZ JN61", 900.f, mode.weak + 3.f}}, 3);
    QCOMPARE (found (mode, hashed, kNoon), QStringList {});
    mode.book ().decoded ("<PJ4/K1ABC> SM5XYZ JO89", "SM5XYZ", 1200.f, .5f, kNoon - mode.turn);
    QCOMPARE (found (mode, hashed, kNoon), QStringList {"<PJ4/K1ABC> IK0XYZ JN61 @900"});
  }

  // The echo of our own transmission is not a station.
  void ourOwnCallIsNeverFound_data () { onlyStationsOfTheBookAreFound_data (); }

  void ourOwnCallIsNeverFound ()
  {
    QFETCH (int, which);
    Mode const& mode = kModes[which];
    mode.book ().replace (stations ({{"IK0XYZ", "JN61", 1.f}}, 500));
    auto const audio = slot (mode, {{"CQ IK0XYZ JN61", 900.f, mode.weak + 4.f}}, 5);
    QCOMPARE (found (mode, audio, kNoon), QStringList {"CQ IK0XYZ JN61 @900"});
    mode.book ().forget ();
    QCOMPARE (found (mode, audio, kNoon, "IK0XYZ"), QStringList {});
  }

  // A new list keeps the stations learnt on the air, and what it had already worked out.
  void aNewListForgetsNobody_data () { onlyStationsOfTheBookAreFound_data (); }

  void aNewListForgetsNobody ()
  {
    QFETCH (int, which);
    Mode const& mode = kModes[which];
    auto const audio = slot (mode, {{"CQ IK0XYZ JN61", 900.f, mode.weak + 4.f}, {"CQ DL1ABC JO62", 1700.f, mode.weak + 4.f}}, 9);
    mode.book ().replace (stations ({}, 500));
    QCOMPARE (found (mode, audio, kNoon), QStringList {});
    mode.book ().decoded ("CQ IK0XYZ JN61", "IK0XYZ", 2500.f, .5f, kNoon - 2 * mode.turn);
    // In another order, with one station more.
    auto list = stations ({}, 400);
    std::reverse (list.begin (), list.end ());
    list.push_back ({"DL1ABC", "JO62", 1.f});
    mode.book ().replace (list);
    QCOMPARE (found (mode, audio, kNoon), (QStringList {"CQ DL1ABC JO62 @1700", "CQ IK0XYZ JN61 @900"}));
    mode.book ().replace (list);
    QCOMPARE (found (mode, audio, kNoon + 4 * mode.turn), (QStringList {"CQ DL1ABC JO62 @1700", "CQ IK0XYZ JN61 @900"}));
  }

  // Too weak for one turn, but it is there in every one. Its place must be the same.
  void theTurnsAddUp_data () { onlyStationsOfTheBookAreFound_data (); }

  void theTurnsAddUp ()
  {
    QFETCH (int, which);
    Mode const& mode = kModes[which];
    mode.book ().replace (stations ({{"IK0XYZ", "JN61", 0.f}}, 2000));
    int alone = 0, together = 0;
    for (unsigned seed = 1; seed <= 4; ++seed)
      {
        mode.book ().forget ();
        for (int turn = 0; turn < 5; ++turn)
          {
            auto const audio = slot (mode, {{"CQ IK0XYZ JN61", 900.f, mode.weak - 3.f}}, 100 * seed + static_cast<unsigned> (turn));
            QStringList const rows = found (mode, audio, kNoon + turn * mode.turn);
            QVERIFY2 (rows.isEmpty () || rows == QStringList {"CQ IK0XYZ JN61 @900"}, qPrintable (rows.join (", ")));
            together += static_cast<int> (rows.size ());
          }
        for (int turn = 0; turn < 5; ++turn)
          {
            mode.book ().forget ();
            auto const audio = slot (mode, {{"CQ IK0XYZ JN61", 900.f, mode.weak - 3.f}}, 100 * seed + static_cast<unsigned> (turn));
            alone += static_cast<int> (found (mode, audio, kNoon + turn * mode.turn).size ());
          }
      }
    qInfo () << mode.name << "alone" << alone << "together" << together << "of 20";
    QVERIFY (together > alone);
  }

  // A turn in which a station was not looked for says nothing of it, and a turn searched many times
  // is one turn.
  void onlyASilentTurnCounts_data () { onlyStationsOfTheBookAreFound_data (); }

  void onlyASilentTurnCounts ()
  {
    QFETCH (int, which);
    Mode const& mode = kModes[which];
    mode.book ().replace (stations ({{"IK0XYZ", "JN61", 0.f}}, 2000));
    int alone = 0, elsewhere = 0, repeated = 0;
    for (unsigned seed = 1; seed <= 6; ++seed)
      {
        auto const strong = slot (mode, {{"CQ IK0XYZ JN61", 900.f, mode.weak + 3.f}}, 200 * seed);
        auto const noise = slot (mode, {}, 200 * seed + 1);
        auto const faint = slot (mode, {{"CQ IK0XYZ JN61", 900.f, mode.weak - 3.f}}, 200 * seed + 2);
        mode.book ().forget ();
        alone += static_cast<int> (found (mode, faint, kNoon + 2 * mode.turn).size ());
        for (int& count : {std::ref (elsewhere), std::ref (repeated)})
          {
            mode.book ().forget ();
            QCOMPARE (found (mode, strong, kNoon), QStringList {"CQ IK0XYZ JN61 @900"});
            bool const narrow = &count == &elsewhere;
            for (int k = 0; k < 70; ++k)
              QVERIFY (found (mode, noise, kNoon + mode.turn, "", narrow ? 1500.f : 850.f, narrow ? 1600.f : 950.f).isEmpty ());
            count += static_cast<int> (found (mode, faint, kNoon + 2 * mode.turn).size ());
          }
      }
    qInfo () << mode.name << "alone" << alone << "after a narrow search" << elsewhere << "after many of the same turn" << repeated << "of 6";
    QVERIFY (elsewhere > alone);
    QVERIFY (repeated > alone);
  }

  // The next message of a station heard a moment ago, even if nobody had ever heard it before.
  void theNextMessageIsRecognised_data () { onlyStationsOfTheBookAreFound_data (); }

  void theNextMessageIsRecognised ()
  {
    QFETCH (int, which);
    Mode const& mode = kModes[which];
    int seen = 0;
    for (unsigned seed = 1; seed <= 6; ++seed)
      {
        mode.book ().forget ();
        auto const audio = slot (mode, {{"DL1ABC IK0XYZ R-12", 900.f, mode.weak}, {"CQ F5NTV JN25", 1800.f, 0.f}}, seed);
        QCOMPARE (found (mode, audio, kNoon), QStringList {});
        mode.book ().decoded ("DL1ABC IK0XYZ JN61", "IK0XYZ", 900.f, mode.first, kNoon - mode.turn);
        QStringList const rows = found (mode, audio, kNoon);
        QVERIFY2 (rows.isEmpty () || rows == QStringList {"DL1ABC IK0XYZ R-12 @900"}, qPrintable (rows.join (", ")));
        // The same slot is searched more than once.
        QCOMPARE (found (mode, audio, kNoon), rows);
        seen += static_cast<int> (rows.size ());
      }
    qInfo () << mode.name << "seen" << seen << "times of 6";
    QVERIFY (seen >= 4);
  }

  // What is not in the list must not become the most similar message of the list.
  void anotherMessageIsNotMadeUp_data () { onlyStationsOfTheBookAreFound_data (); }

  void anotherMessageIsNotMadeUp ()
  {
    QFETCH (int, which);
    Mode const& mode = kModes[which];
    for (char const* sent : {"VK9ZZ IK0XYZ R-12",        // a station never heard
                             "DL1ABC F5NTV R-12",        // somebody else in the same place
                             "TNX DL 73 GL"})
      for (unsigned seed = 1; seed <= 3; ++seed)
        {
          mode.book ().forget ();
          mode.book ().decoded ("CQ DL1ABC JO62", "DL1ABC", 1500.f, mode.first, kNoon - 3 * mode.turn / 2);
          mode.book ().decoded ("DL1ABC IK0XYZ JN61", "IK0XYZ", 900.f, mode.first, kNoon - mode.turn);
          QStringList const rows = found (mode, slot (mode, {{sent, 900.f, mode.weak + 6.f * static_cast<float> (seed)}}, seed), kNoon);
          QVERIFY2 (rows.isEmpty (), qPrintable (QStringLiteral ("%1: %2").arg (sent, rows.join (", "))));
        }
  }

  // One message was lost: the contact goes on, and the next one may still be expected.
  void aLostMessageDoesNotStopTheDialogue_data () { onlyStationsOfTheBookAreFound_data (); }

  void aLostMessageDoesNotStopTheDialogue ()
  {
    QFETCH (int, which);
    Mode const& mode = kModes[which];
    int seen = 0;
    for (unsigned seed = 1; seed <= 6; ++seed)
      {
        mode.book ().forget ();
        mode.book ().decoded ("CQ IK0XYZ JN61", "IK0XYZ", 900.f, mode.first, kNoon - 2 * mode.turn);
        mode.book ().decoded ("IK0XYZ DL1ABC JO62", "DL1ABC", 1500.f, mode.first, kNoon - 3 * mode.turn / 2);
        QStringList rows = found (mode, slot (mode, {{"DL1ABC IK0XYZ -07", 900.f, mode.weak - 6.f}}, seed), kNoon - mode.turn);
        QVERIFY2 (rows.isEmpty () || rows == QStringList {"DL1ABC IK0XYZ -07 @900"}, qPrintable (rows.join (", ")));
        mode.book ().decoded ("IK0XYZ DL1ABC R-03", "DL1ABC", 1500.f, mode.first, kNoon - mode.turn / 2);
        rows = found (mode, slot (mode, {{"DL1ABC IK0XYZ RR73", 900.f, mode.weak}}, 100 + seed), kNoon);
        QVERIFY2 (rows.isEmpty () || rows == QStringList {"DL1ABC IK0XYZ RR73 @900"}, qPrintable (rows.join (", ")));
        seen += static_cast<int> (rows.size ());
      }
    qInfo () << mode.name << "seen" << seen << "times of 6";
    QVERIFY (seen >= 4);
  }

  // A station calls CQ, then answers another one that was calling too: it has moved to the other
  // slots. What was thought of it in the slots it has left knows nothing of what it has said since.
  void whatWasReadIsNewerThanWhatWasThought_data () { onlyStationsOfTheBookAreFound_data (); }

  void whatWasReadIsNewerThanWhatWasThought ()
  {
    QFETCH (int, which);
    Mode const& mode = kModes[which];
    long long const half = mode.turn / 2;
    int seen = 0;
    for (unsigned seed = 1; seed <= 8; ++seed)
      {
        QStringList rows[2];
        for (int searched = 0; searched < 2; ++searched)     // the slots it has left: not searched, searched
          {
            mode.book ().forget ();
            mode.book ().decoded ("CQ DL1ABC JO62", "DL1ABC", 1500.f, mode.first, kNoon - 2 * mode.turn);
            mode.book ().decoded ("CQ IK0XYZ JN61", "IK0XYZ", 900.f, mode.first, kNoon - 2 * mode.turn);
            if (searched) found (mode, slot (mode, {}, 500 + seed), kNoon - mode.turn);
            mode.book ().decoded ("DL1ABC IK0XYZ R-12", "IK0XYZ", 900.f, mode.first, kNoon - half);
            if (searched) found (mode, slot (mode, {}, 700 + seed), kNoon);
            rows[searched] = found (mode, slot (mode, {{"DL1ABC IK0XYZ 73", 900.f, mode.weak - 5.f}}, seed), kNoon + half);
          }
        QVERIFY2 (rows[0].isEmpty () || rows[0] == QStringList {"DL1ABC IK0XYZ 73 @900"}, qPrintable (rows[0].join (", ")));
        QVERIFY2 (rows[1] == rows[0], qPrintable (QStringLiteral ("seed %1: [%2] and not [%3]").arg (seed).arg (rows[1].join (", "), rows[0].join (", "))));
        seen += static_cast<int> (rows[0].size ());
      }
    qInfo () << mode.name << "seen" << seen << "times of 8";
    QVERIFY (seen >= 3);
  }

  // Who was calling CQ answers one of the stations of the band with a report, at the level where
  // the odds of the message decide.
  void whoWasCalledAnswersWithAReport ()
  {
    int seen = 0;
    for (Mode const& mode : kModes)
      for (unsigned seed = 1001; seed <= 1040; ++seed)
        {
          mode.book ().forget ();
          mode.book ().decoded ("CQ IK0XYZ JN61", "IK0XYZ", 900.f, mode.first, kNoon - mode.turn);
          mode.book ().decoded ("IK0XYZ DL1ABC JO62", "DL1ABC", 1500.f, mode.first, kNoon - mode.turn / 2);
          QStringList const rows = found (mode, slot (mode, {{"DL1ABC IK0XYZ -07", 900.f, mode.weak - 4.f}}, seed), kNoon);
          QVERIFY2 (rows.isEmpty () || rows == QStringList {"DL1ABC IK0XYZ -07 @900"}, qPrintable (rows.join (", ")));
          seen += static_cast<int> (rows.size ());
        }
    qInfo () << "seen" << seen << "times of 120";
    QVERIFY (seen >= 52);      // 59; 43 with the odds of who was calling
  }

  // The station is there and says something else. Its locator, its call and the usual first word
  // fit well enough, in these slots, to make up for the rest.
  void theCallIsNotMadeUp_data () { onlyStationsOfTheBookAreFound_data (); }

  void theCallIsNotMadeUp ()
  {
    QFETCH (int, which);
    Mode const& mode = kModes[which];
    for (unsigned seed : {19u, 27u, 41u, 45u, 61u, 97u, 101u, 111u, 113u})
      {
        mode.book ().forget ();
        mode.book ().replace (stations ({{"HK3YL", "FJ24", 1.f}, {"HI8JCD", "FK58", 1.f}}, 2000));
        mode.book ().decoded ("CQ WW KL5NE BP51", "KL5NE", 300.f, mode.first, kNoon - 60000);
        QCOMPARE (found (mode, slot (mode, {{"K9OM HK3YL R FJ24", 900.f, mode.weak + 3.f}}, seed), kNoon, "IU8LMC"), QStringList {});
      }
  }

  // A signal that was decoded and removed leaves something in its place: it is not another station.
  void whatIsLeftOfASignalIsNobody_data () { onlyStationsOfTheBookAreFound_data (); }

  void whatIsLeftOfASignalIsNobody ()
  {
    QFETCH (int, which);
    Mode const& mode = kModes[which];
    mode.book ().replace (stations ({{"IK0XYZ", "JN61", 1.f}}, 2000));
    std::vector<float> const audio = slot (mode, {{"CQ IK0XYZ JN61", 900.f, mode.weak + 4.f}}, 3);
    float const tone = kRate / (which == 0 ? 1920.f : which == 1 ? 576.f : 288.f);
    mode.book ().decoded ("CQ DL1ABC JO62", "DL1ABC", 900.f + tone, mode.first, kNoon);   // near, but another place
    mode.book ().decoded ("CQ F5NTV JN25", "F5NTV", 900.f, mode.first, kNoon - mode.turn);   // another slot
    QCOMPARE (found (mode, audio, kNoon), QStringList {QStringLiteral ("CQ IK0XYZ JN61 @900")});
    mode.book ().decoded ("CQ G3ZQW IO91", "G3ZQW", 900.f + tone / 10.f, mode.first, kNoon);
    QCOMPARE (found (mode, audio, kNoon), QStringList {});
  }

  // Whatever is decoded goes through the book, in threads that catch no exception. And the encoder
  // forgets the callsigns that the thread knows by their hash when it is given what it cannot pack.
  void noTextStopsTheSearch_data () { onlyStationsOfTheBookAreFound_data (); }

  void noTextStopsTheSearch ()
  {
    QFETCH (int, which);
    Mode const& mode = kModes[which];
    mode.book ().replace (stations ({}, 20));
    auto const audio = slot (mode, {{"W9XYZ K1ABC RR73", 900.f, mode.weak + 6.f}}, 1);
    char call[13];
    std::fill_n (call, sizeof call, ' ');
    std::copy_n ("PJ4/K1ABC", 9, call);
    int hash = -1;
    legacy_pack77_save_hash_call_c (call, nullptr, nullptr, &hash);
    auto const known = [hash] {
      constexpr int kWords = 2063592;   // the hashes come after the words that are not callsigns
      char text[13];
      bool ok = false;
      legacy_pack77_unpack28_c (kWords + hash, text, &ok);
      return ok && std::string (text, sizeof text).compare (0, 11, "<PJ4/K1ABC>") == 0; };
    QVERIFY (known ());
    for (char const* text : kAnyText)
      {
        mode.book ().forget ();
        for (std::string const& sender : senders_of (text))
          {
            mode.book ().decoded (text, sender, 900.f, mode.first, kNoon - mode.turn);          // it transmits in this slot
            mode.book ().decoded (text, sender, 1500.f, mode.first, kNoon - mode.turn / 2);     // and listens in the other
          }
        try
          {
            QStringList const rows = found (mode, audio, kNoon, "", 800.f, 1000.f);
            QVERIFY2 (rows.isEmpty () || rows == QStringList {"W9XYZ K1ABC RR73 @900"}, qPrintable (QStringLiteral ("\"%1\": %2").arg (text, rows.join (", "))));
            QVERIFY2 (known (), qPrintable (QStringLiteral ("\"%1\": the hashed callsigns are forgotten").arg (text)));
          }
        catch (std::exception const& error)
          {
            QFAIL (qPrintable (QStringLiteral ("\"%1\": %2").arg (text, error.what ())));
          }
      }
    // Our own call is looked for as a first word, whatever was typed there.
    for (char const* mine : {" ", "iu8lmc", "K1ABC/P", "PJ4/K1ABC", "<...>", "TU;", "CQ", "K1ABC W9XYZ"})
      try
        {
          found (mode, audio, kNoon, mine, 800.f, 1000.f);
          QVERIFY2 (known (), qPrintable (QStringLiteral ("our call \"%1\": the hashed callsigns are forgotten").arg (mine)));
        }
      catch (std::exception const& error)
        {
          QFAIL (qPrintable (QStringLiteral ("our call \"%1\": %2").arg (mine, error.what ())));
        }
  }

  void theClockOfTheSlots ()
  {
    constexpr long long kDay = 24LL * 3600 * 1000;
    QCOMPARE (ftx::since (kNoon, kNoon + 15000), 15000LL);
    QCOMPARE (ftx::since (kNoon + 15000, kNoon), -15000LL);     // a late pass over the slot before
    QCOMPARE (ftx::since (kDay - 15000, 15000), 30000LL);       // over midnight
    QCOMPARE (ftx::since (0, kDay - 15000), -15000LL);
    QVERIFY (ftx::same_side (60000, 30000) && ftx::same_side (-30000, 30000) && ftx::same_side (31000, 30000));
    QVERIFY (!ftx::same_side (15000, 30000) && !ftx::same_side (-15000, 30000));

    long long dial = 0;
    QVERIFY (!ftx::band_left (dial, 14074000));
    QVERIFY (!ftx::band_left (dial, 14073500));   // split
    QVERIFY (!ftx::band_left (dial, 0));          // not known
    QVERIFY (ftx::band_left (dial, 7074000));
    QVERIFY (!ftx::band_left (dial, 7074000));
  }

  void aLatePassForgetsNothing ()
  {
    ftx::KnownMessages memory {30000, 300000};
    memory.add (message ("CQ IK0XYZ JN61", kNoon));
    memory.add (message ("CQ DL1ABC JO62", kNoon + 15000));
    memory.add (message ("CQ F5NTV JN25", kNoon));
    QCOMPARE (memory.expected (kNoon + 30000).size (), size_t {2});
    QCOMPARE (memory.expected (kNoon + 45000).size (), size_t {1});
    // After a long silence nothing is expected. The clock begins again at midnight.
    memory.add (message ("CQ EA4GPZ IN80", 2 * kNoon - 30000));
    QCOMPARE (memory.expected (0).size (), size_t {1});
    QCOMPARE (memory.expected (400000).size (), size_t {0});
    // The station has just sent something else.
    memory.add (message ("CQ IK0XYZ JN61", kNoon));
    memory.add (message ("F5NTV IK0XYZ -10", kNoon + 30000));
    QCOMPARE (memory.expected (kNoon + 30000).size (), size_t {0});
  }
};

QTEST_GUILESS_MAIN (TestFtxStationBook)
#include "test_ftx_station_book.moc"
