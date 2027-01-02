// The stations on the air, from the logs of decodes (Detector/FtxStationLog.hpp): what counts,
// logs that grow or are replaced, the file it keeps, and the thread that does it.
#include <QtTest>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <atomic>
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "Detector/FtxStationLog.hpp"

using namespace decodium::ftx;

namespace
{

QDate const kDate {2026, 12, 30};

qint64 noon (QDate const& date) { return 86400 * (date.toJulianDay () - 2440588) + 43200; }     // seconds since 1970
bool go_on () { return true; }

QByteArray wsjtx (QDate const& date, QByteArray const& message, char const* time = "101500")
{
  return date.toString (QStringLiteral ("yyMMdd")).toLatin1 () + '_' + time + "    14.074 Rx FT8    -12  0.1 1500 " + message + "\r\n";
}

QByteArray jtdx (QDate const& date, QByteArray const& message, char const* time = "101500")
{
  return date.toString (QStringLiteral ("yyyyMMdd")).toLatin1 () + '_' + time + " -12  0.1 1500 ~ " + message + "\r\n";
}

// Always the same `count` stations, in FN42, one row each, until there are this many rows.
QByteArray long_log (QDate const& date, int rows, int count = 500)
{
  QByteArray text;
  for (int i = 0; i < rows; ++i)
    {
      int const n = i % count;
      QByteArray const call {QByteArray {"K"} + static_cast<char> ('0' + n % 10) + static_cast<char> ('A' + n / 10 % 26) + static_cast<char> ('A' + n / 260 % 26)};
      text += wsjtx (date.addDays (-(i / count % 7)), "CQ " + call + " FN42");
    }
  return text;
}

std::map<std::string, BookStation> by_call (std::vector<BookStation> const& stations)
{
  std::map<std::string, BookStation> result;
  for (BookStation const& station : stations) result.emplace (station.call, station);
  return result;
}

// Called by a StationLog: how many times, and the shortest time between one and the next.
struct Notices
{
  std::atomic<int> count {0};
  std::atomic<size_t> stations {0};
  std::atomic<qint64> closest {1000000};
  QElapsedTimer last;

  void operator() (std::vector<BookStation> const& list)
  {
    if (last.isValid ()) closest = std::min<qint64> (closest, last.elapsed ());
    last.start ();
    stations = list.size ();
    ++count;
  }
};

bool same (std::vector<BookStation> const& a, std::vector<BookStation> const& b)
{
  return a.size () == b.size () && std::equal (a.begin (), a.end (), b.begin (), [] (BookStation const& x, BookStation const& y) {
    return x.call == y.call && x.grid == y.grid && std::fabs (x.odds - y.odds) < 1e-4f; });
}

}

class TestFtxStationLog : public QObject
{
  Q_OBJECT

private:
  QTemporaryDir m_dir;
  int m_files {0};
  qint64 const m_now = noon (kDate);

  QString log (QByteArray const& text)
  {
    QString const path = m_dir.filePath (QStringLiteral ("%1_ALL.TXT").arg (++m_files));
    put (path, text);
    return path;
  }

  static void put (QString const& path, QByteArray const& text, QIODevice::OpenMode mode = QIODevice::WriteOnly)
  {
    QFile file {path};
    QVERIFY (file.open (mode));
    QCOMPARE (file.write (text), qint64 {text.size ()});
  }

  // Of a station last heard when K1REF was, which was heard on one day only.
  int days (StationTally const& tally, char const* call) const
  {
    auto const stations = by_call (tally.stations (m_now));
    if (!stations.count (call) || !stations.count ("K1REF")) return 0;
    return static_cast<int> (std::lround (std::exp ((stations.at (call).odds - stations.at ("K1REF").odds) / .64f)));
  }

private slots:
  void initTestCase ()
  {
    QVERIFY (m_dir.isValid ());
    QStandardPaths::setTestModeEnabled (true);
    QCoreApplication::setOrganizationName (QStringLiteral ("Decodium"));
    QCoreApplication::setApplicationName (QStringLiteral ("Decodium station log test"));
    for (char const* name : {"DECODIUM_HASH_SEED_PATHS", "DECODIUM_EXTERNAL_LOG_DIRS", "DECODIUM_DISABLE_FT8_HASH_LOG_REFRESH"})
      qunsetenv (name);
  }

  void rows_data ()
  {
    QTest::addColumn<QByteArray> ("row");
    QTest::addColumn<QByteArray> ("station");

    QTest::newRow ("WSJT-X") << QByteArray {"261230_135145    14.074 Rx FT8      4 -0.4 2016 CQ EA5KT IM99"} << QByteArray {"EA5KT IM99"};
    QTest::newRow ("Decodium") << QByteArray {"261230_101541      14.084  Rx  FT2      -26    0.1   1492  CQ PD2WL JO21"} << QByteArray {"PD2WL JO21"};
    QTest::newRow ("Decodium, narrow") << QByteArray {"261230_101541     14.084  Rx  FT4    -26  0.1 1492  CQ PD2WL JO21"} << QByteArray {"PD2WL JO21"};
    QTest::newRow ("JTDX") << QByteArray {"20261230_023945  -4  0.0 1001 ~ CQ DL1RB JO41"} << QByteArray {"DL1RB JO41"};
    QTest::newRow ("JTDX, FT4") << QByteArray {"20261230_023945  -4  0.0 1001 : CQ DL1RB JO41"} << QByteArray {"DL1RB JO41"};
    QTest::newRow ("a hound") << QByteArray {"261230_135145    14.074 Rx FT8_SH   4 -0.4 2016 CQ EA5KT IM99"} << QByteArray {"EA5KT IM99"};
    QTest::newRow ("CQ DX") << wsjtx (kDate, "CQ DX 9A1AA JN75") << QByteArray {"9A1AA JN75"};
    QTest::newRow ("CQ POTA") << wsjtx (kDate, "CQ POTA K1A FN42") << QByteArray {"K1A FN42"};
    QTest::newRow ("CQ 145") << wsjtx (kDate, "CQ 145 A71AB LL55") << QByteArray {"A71AB LL55"};
    QTest::newRow ("an answer") << wsjtx (kDate, "K1ABC W9XYZ EN37") << QByteArray {"W9XYZ EN37"};
    QTest::newRow ("an answer to a portable") << wsjtx (kDate, "K1ABC/P W9XYZ EN37") << QByteArray {"W9XYZ EN37"};
    QTest::newRow ("an answer to a compound") << wsjtx (kDate, "<PJ4/K1ABC> W9XYZ EN37") << QByteArray {"W9XYZ EN37"};
    QTest::newRow ("an answer to nobody knows whom") << jtdx (kDate, "<...> W9XYZ EN37  *") << QByteArray {"W9XYZ EN37"};
    QTest::newRow ("a call that looks like a locator") << wsjtx (kDate, "CQ SP6A JO90") << QByteArray {"SP6A JO90"};
    QTest::newRow ("doubtful") << wsjtx (kDate, "CQ K1ABC FN42                       ?") << QByteArray {"K1ABC FN42"};
    QTest::newRow ("a priori") << wsjtx (kDate, "CQ K1ABC FN42                       a1") << QByteArray {"K1ABC FN42"};
    QTest::newRow ("doubtful, a priori") << wsjtx (kDate, "CQ K1ABC FN42                       ? a1") << QByteArray {"K1ABC FN42"};
    QTest::newRow ("a priori in JTDX") << jtdx (kDate, "CQ K1ABC FN42         *") << QByteArray {"K1ABC FN42"};

    // Recognised, because the program was expecting it.
    for (char const* mark : {"a7", "a8", "a9", "? a7", "^", "#", "\xe2\x94\xbc"})
      QTest::newRow (mark) << wsjtx (kDate, QByteArray {"CQ K1ABC FN42   "} + mark) << QByteArray {};
    QTest::newRow ("expected in JTDX") << jtdx (kDate, "CQ K1ABC FN42         ^") << QByteArray {};

    QTest::newRow ("no locator") << wsjtx (kDate, "CQ K1ABC") << QByteArray {};
    QTest::newRow ("not a locator") << wsjtx (kDate, "CQ K1ABC RR73") << QByteArray {};
    QTest::newRow ("no such station") << wsjtx (kDate, "TNX W9XYZ EN37") << QByteArray {};
    QTest::newRow ("an answer in a contest") << wsjtx (kDate, "K1ABC W9XYZ R EN37") << QByteArray {};
    QTest::newRow ("the end of an answer") << wsjtx (kDate, "K1ABC W9XYZ RR73") << QByteArray {};
    QTest::newRow ("a report") << wsjtx (kDate, "K1ABC W9XYZ -10") << QByteArray {};
    QTest::newRow ("nobody") << wsjtx (kDate, "<> W9XYZ EN37") << QByteArray {};
    QTest::newRow ("compound") << wsjtx (kDate, "CQ PJ4/K1ABC FK52") << QByteArray {};
    QTest::newRow ("portable") << wsjtx (kDate, "CQ K1ABC/P FN42") << QByteArray {};
    QTest::newRow ("too long") << wsjtx (kDate, "CQ II8IHBC JN70") << QByteArray {};
    QTest::newRow ("four letters after the digit") << wsjtx (kDate, "CQ K1ABCD FN42") << QByteArray {};
    QTest::newRow ("no letter after the digit") << wsjtx (kDate, "CQ K11 FN42") << QByteArray {};
    QTest::newRow ("no digit") << wsjtx (kDate, "CQ KABC FN42") << QByteArray {};
    QTest::newRow ("hashed") << wsjtx (kDate, "CQ <K1ABC> FN42") << QByteArray {};
    QTest::newRow ("CQ and too long a word") << wsjtx (kDate, "CQ TESTS K1ABC FN42") << QByteArray {};
    QTest::newRow ("sent, not heard") << QByteArray {"261230_135145    14.074 Tx FT8      0  0.0 1500 CQ K1ABC FN42"} << QByteArray {};
    QTest::newRow ("sent, JTDX") << QByteArray {"20261230_135145  Transmitting 14.074 MHz  FT8:  CQ K1ABC FN42"} << QByteArray {};
    QTest::newRow ("another mode") << QByteArray {"261230_135145    14.074 Rx JTTY     4 -0.4 2016 CQ K1ABC FN42"} << QByteArray {};
    QTest::newRow ("no such day") << QByteArray {"261331_135145    14.074 Rx FT8      4 -0.4 2016 CQ K1ABC FN42"} << QByteArray {};
    QTest::newRow ("no date") << QByteArray {"xxxxxx_135145    14.074 Rx FT8      4 -0.4 2016 CQ K1ABC FN42"} << QByteArray {};
    QTest::newRow ("cut") << QByteArray {"261230_135145    14.074 Rx FT8      4 -0.4 2016 CQ K1ABC"} << QByteArray {};
    QTest::newRow ("nothing") << QByteArray {} << QByteArray {};
  }

  void rows ()
  {
    QFETCH (QByteArray, row);
    QFETCH (QByteArray, station);
    StationTally tally {100};
    QVERIFY (tally.read ({log ("\r\n" + row + "\n")}, m_now, go_on));
    auto const stations = tally.stations (m_now);
    QCOMPARE (stations.size (), station.isEmpty () ? size_t {0} : size_t {1});
    if (!stations.empty ()) QCOMPARE (QByteArray::fromStdString (stations[0].call + ' ' + stations[0].grid), station);
  }

  void whateverTheProgramsADayCountsOnce ()
  {
    StationTally tally {100};
    QString const one = log (wsjtx (kDate, "CQ K1REF FN31") + wsjtx (kDate, "CQ K1ABC FN42", "001500") + wsjtx (kDate, "CQ K1ABC FN42", "101500")
                             + wsjtx (kDate.addDays (-1), "CQ K1ABC FN42"));
    QString const two = log (jtdx (kDate, "CQ K1ABC FN42", "001500") + jtdx (kDate.addDays (-2), "CQ DX K1ABC FN42"));
    QVERIFY (tally.read ({one, two}, m_now, go_on));
    QCOMPARE (days (tally, "K1ABC"), 3);

    // The same rows again: a copy of the log.
    QString const copy = m_dir.filePath (QStringLiteral ("copy_ALL.TXT"));
    QVERIFY (QFile::copy (one, copy));
    QVERIFY (tally.read ({one, two, copy}, m_now, go_on));
    QCOMPARE (days (tally, "K1ABC"), 3);
  }

  void oddsAndLocator ()
  {
    StationTally tally {100};
    QByteArray text = wsjtx (kDate.addDays (-9), "CQ W9OLD EN37") + wsjtx (kDate.addDays (-12), "CQ W9OLD EN38");
    for (int i = 0; i < 5; ++i) text += wsjtx (kDate.addDays (-i), i ? "CQ K1ABC FN42" : "CQ K1ABC FN43");
    QVERIFY (tally.read ({log (text)}, m_now, go_on));
    auto const stations = tally.stations (m_now);
    QCOMPARE (stations.size (), size_t {2});
    QCOMPARE (stations[0].call, std::string {"K1ABC"});     // the likeliest first
    QCOMPARE (stations[0].grid, std::string {"FN43"});      // the last one, not the last in the file
    QCOMPARE (stations[1].grid, std::string {"EN37"});
    QVERIFY (std::fabs (std::exp (stations[0].odds) + std::exp (stations[1].odds) - 2.) < 1e-4);

    // Heard at 10:15. The clock that wrote the row may also be ahead of this one.
    for (double days : {0., .5, -.5})
      {
        auto const then = by_call (tally.stations (m_now + static_cast<qint64> (86400 * days)));
        double const age = days + 1.75 / 24.;
        double const expected = .64 * std::log (5. / 2.) + .47 * std::log ((9. + age + .05) / (std::max (age, 0.) + .05));
        QVERIFY (std::fabs (then.at ("K1ABC").odds - then.at ("W9OLD").odds - expected) < 1e-4);
      }
  }

  void daysTooFarAway ()
  {
    StationTally tally {100};
    QString const path = log (wsjtx (kDate, "CQ K1REF FN31") + wsjtx (kDate.addDays (-500), "CQ K1OLD FN42") + wsjtx (kDate.addDays (3), "CQ K1NEW FN42")
                              + wsjtx (kDate.addDays (-399), "CQ K1ABC FN42") + wsjtx (kDate.addDays (-1), "CQ K1ABC FN42") + wsjtx (kDate, "CQ K1ABC FN42"));
    QVERIFY (tally.read ({path}, m_now, go_on));
    QCOMPARE (by_call (tally.stations (m_now)).size (), size_t {2});
    QCOMPARE (days (tally, "K1ABC"), 3);

    // Two days later the oldest day does not count any more; much later, nobody does.
    QVERIFY (tally.read ({path}, m_now + 2 * 86400, go_on));
    QCOMPARE (days (tally, "K1ABC"), 2);
    QVERIFY (tally.read ({path}, m_now + 1000 * 86400, go_on));
    QVERIFY (tally.stations (m_now + 1000 * 86400).empty ());
  }

  void aLogThatGrows ()
  {
    StationTally tally {100};
    QByteArray const first = wsjtx (kDate, "CQ K1REF FN31");
    QString const path = log (first);
    QVERIFY (tally.read ({path}, m_now, go_on));
    QCOMPARE (tally.bytes_read (), qint64 {first.size ()});

    // Half a row is read when it is whole, and what was already read is not read again.
    QByteArray const second = wsjtx (kDate, "CQ K1ABC FN42");
    put (path, second.left (50), QIODevice::Append);
    QVERIFY (tally.read ({path}, m_now, go_on));
    QCOMPARE (tally.stations (m_now).size (), size_t {1});
    put (path, second.mid (50) + wsjtx (kDate.addDays (-1), "CQ K1ABC FN42"), QIODevice::Append);
    QVERIFY (tally.read ({path}, m_now, go_on));
    QCOMPARE (days (tally, "K1ABC"), 2);
    QCOMPARE (tally.bytes_read (), QFileInfo {path}.size ());
    QVERIFY (tally.read ({path}, m_now, go_on));
    QCOMPARE (tally.bytes_read (), QFileInfo {path}.size ());
  }

  void aLogThatIsNotTheSameAnyMore_data ()
  {
    QTest::addColumn<QByteArray> ("later");
    QByteArray const row = wsjtx (kDate, "CQ W9NEW EN37");
    QTest::newRow ("cut short") << row;
    QTest::newRow ("as long as before") << row + QByteArray (row.size () - 2, 'x') + "\r\n";
    QTest::newRow ("longer than before") << row + long_log (kDate, 100, 10);
  }

  void aLogThatIsNotTheSameAnyMore ()
  {
    QFETCH (QByteArray, later);
    StationTally tally {100};
    QByteArray const before = wsjtx (kDate, "CQ K1REF FN31") + wsjtx (kDate, "CQ K1ABC FN42");
    QString const path = log (before);
    QVERIFY (tally.read ({path}, m_now, go_on));
    put (path, later);
    if (QByteArray {QTest::currentDataTag ()} == "as long as before") QCOMPARE (later.size (), before.size ());
    QVERIFY (tally.read ({path}, m_now, go_on));
    auto const stations = by_call (tally.stations (m_now));
    QVERIFY (stations.count ("W9NEW"));        // at the beginning of the new one
    QCOMPARE (days (tally, "K1ABC"), 1);       // from the old one, once
    QCOMPARE (tally.bytes_read (), qint64 {before.size () + later.size ()});
  }

  void theClockIsWrongOnce_data ()
  {
    QTest::addColumn<bool> ("later");
    QTest::addColumn<QDate> ("wrong");
    QTest::newRow ("years ago at first") << false << QDate {2015, 1, 1};
    QTest::newRow ("two weeks ago at first") << false << kDate.addDays (-14);
    QTest::newRow ("years ahead later on") << true << QDate {2031, 1, 1};
  }

  // Once it is right again nothing is missing, also if the program was closed in between.
  void theClockIsWrongOnce ()
  {
    QFETCH (bool, later);
    QFETCH (QDate, wrong);
    QString const path = log (wsjtx (kDate.addDays (-3), "CQ K1REF FN31") + wsjtx (kDate.addDays (-2), "CQ K1ABC FN42"));
    StationTally before {100};
    if (later) QVERIFY (before.read ({path}, m_now, go_on));
    QVERIFY (before.read ({path}, noon (wrong), go_on));
    QCOMPARE (before.stations (m_now).size (), size_t {0});
    qint64 const once = before.bytes_read ();
    QVERIFY (before.read ({path}, noon (wrong) + 300, go_on));
    QCOMPARE (before.bytes_read (), once);
    QString const store = m_dir.filePath (QStringLiteral ("clock.dat"));
    QVERIFY (before.save (store));

    StationTally after {100};
    QVERIFY (after.load (store));
    QVERIFY (after.read ({path}, m_now, go_on));
    QCOMPARE (after.stations (m_now).size (), size_t {2});
    QVERIFY (after.read ({path}, m_now + 86400, go_on));
    QCOMPARE (after.bytes_read (), QFileInfo {path}.size ());
  }

  // A short row added by itself: what tells this file from another is also in the rows before it.
  void anotherLogWithTheSameLastRow ()
  {
    StationTally tally {100};
    QByteArray const rows = long_log (kDate, 30, 10), last = "73\r\n";
    QByteArray const before = rows + wsjtx (kDate, "CQ K1ABC FN42"), after = rows + wsjtx (kDate, "CQ W9NEW EN37");
    QCOMPARE (after.size (), before.size ());
    QString const path = log (before);
    QVERIFY (tally.read ({path}, m_now, go_on));
    put (path, last, QIODevice::Append);
    QVERIFY (tally.read ({path}, m_now, go_on));
    QCOMPARE (tally.bytes_read (), qint64 {before.size () + last.size ()});
    put (path, after + last);
    QVERIFY (tally.read ({path}, m_now, go_on));
    QVERIFY (by_call (tally.stations (m_now)).count ("W9NEW"));
    QCOMPARE (tally.bytes_read (), 2 * qint64 {before.size () + last.size ()});
  }

  void somethingThatIsNotALog ()
  {
    StationTally tally {100};
    QString const path = log (QByteArray (2500000, '\0') + '\n' + wsjtx (kDate, "CQ K1ABC FN42"));
    QVERIFY (tally.read ({path, m_dir.filePath (QStringLiteral ("no such file")), m_dir.path ()}, m_now, go_on));
    QCOMPARE (tally.stations (m_now).size (), size_t {1});
  }

  void tooManyStations ()
  {
    QByteArray text;
    for (int i = 0; i < 10; ++i)
      {
        QByteArray const n = QByteArray::number (i);
        text += wsjtx (kDate.addDays (-100), "CQ A" + n + "OLD FN42") + wsjtx (kDate, "CQ K" + n + "NEW FN42");
        for (int k = 0; k < 3; ++k) text += wsjtx (kDate.addDays (-k), "CQ W" + n + "ALL FN42");
      }
    QString const path = log (text);
    for (size_t most : {10, 20, 30, 40})
      {
        StationTally tally {most};
        QVERIFY (tally.read ({path}, m_now, go_on));
        auto const stations = tally.stations (m_now);
        QCOMPARE (stations.size (), std::min<size_t> (most, 30));
        for (size_t i = 0; i < stations.size (); ++i) QCOMPARE (stations[i].call[0], i < 10 ? 'W' : i < 20 ? 'K' : 'A');
      }
  }

  void aLongLogInPieces ()
  {
    QByteArray const text = long_log (kDate, 60000);
    QVERIFY (text.size () > 3 << 20);
    QString const path = log (text);
    StationTally whole {1000};
    QVERIFY (whole.read ({path}, m_now, go_on));
    QCOMPARE (whole.stations (m_now).size (), size_t {500});
    QCOMPARE (whole.bytes_read (), qint64 {text.size ()});

    // Stopped at the second piece, saved, and taken up again by somebody else.
    StationTally stopped {1000};
    int rests = 0;
    QVERIFY (!stopped.read ({path}, m_now, [&rests] { return ++rests < 2; }));
    QVERIFY (stopped.bytes_read () > 1 << 20 && stopped.bytes_read () <= 2 << 20);
    QVERIFY (!stopped.complete ());
    QString const store = m_dir.filePath (QStringLiteral ("half/way.dat"));
    QVERIFY (stopped.save (store));
    StationTally resumed {1000};
    QVERIFY (resumed.load (store));
    QVERIFY (!resumed.complete ());
    QVERIFY (resumed.read ({path}, m_now, go_on));
    QVERIFY (resumed.complete ());
    QCOMPARE (resumed.bytes_read (), text.size () - stopped.bytes_read ());
    QVERIFY (same (resumed.stations (m_now), whole.stations (m_now)));
  }

  void whatItKeeps_data ()
  {
    QTest::addColumn<int> ("damage");
    int damage = 0;
    for (char const* name : {"whole", "absent", "empty", "cut", "one more byte", "one wrong byte", "another version", "something else"})
      QTest::newRow (name) << damage++;
  }

  void whatItKeeps ()
  {
    QFETCH (int, damage);
    QString const path = log (wsjtx (kDate, "CQ K1REF FN31") + wsjtx (kDate, "CQ K1ABC FN42") + wsjtx (kDate.addDays (-3), "CQ K1ABC FN42"));
    QString const store = m_dir.filePath (QStringLiteral ("stations%1.dat").arg (damage));
    StationTally first {100};
    QVERIFY (first.read ({path}, m_now, go_on));
    QVERIFY (first.save (store));
    QFile file {store};
    QVERIFY (file.open (QIODevice::ReadOnly));
    QByteArray kept = file.readAll ();
    file.close ();
    switch (damage)
      {
      case 1: QVERIFY (QFile::remove (store)); break;
      case 2: kept.clear (); break;
      case 3: kept.chop (7); break;
      case 4: kept += '\0'; break;
      case 5: kept[kept.size () / 2] = static_cast<char> (kept[kept.size () / 2] ^ 1); break;
      case 6: kept[kept.indexOf ('\n') - 1] = '9'; break;
      case 7: kept = QByteArray (5000, 'x'); break;
      }
    if (damage > 1) put (store, kept);

    StationTally second {100};
    QVERIFY (second.read ({log (wsjtx (kDate, "CQ W9NOT EN37"))}, m_now, go_on));     // to be forgotten
    QCOMPARE (second.load (store), !damage);
    QCOMPARE (second.stations (m_now).size (), damage ? size_t {0} : size_t {2});
    qint64 const before = second.bytes_read ();
    QVERIFY (second.read ({path}, m_now, go_on));
    QCOMPARE (second.bytes_read () - before, damage ? QFileInfo {path}.size () : qint64 {0});
    QVERIFY (same (first.stations (m_now), second.stations (m_now)));
  }

  void theLogsOfThisProgram ()
  {
    auto const setup = StationLog::for_this_program ();
    QString const own = QStandardPaths::writableLocation (QStandardPaths::AppLocalDataLocation);
    QString const data = QStandardPaths::writableLocation (QStandardPaths::GenericDataLocation);
    QVERIFY (setup.store.startsWith (own + QLatin1Char ('/')));

    // Test mode: nothing of the user. The month is one that no other test writes to.
    QStringList const mine {own + QStringLiteral ("/embedded-ft2/ALL.TXT"), own + QStringLiteral ("/2099-12-ALL.TXT"), data + QStringLiteral ("/JTDX/209912_ALL.TXT")};
    for (QString const& path : mine)
      {
        QVERIFY (QDir {}.mkpath (QFileInfo {path}.path ()));
        put (path, "\n");
      }
    QString const elsewhere = log ("\n");
    qputenv ("DECODIUM_EXTERNAL_LOG_DIRS", QFile::encodeName (m_dir.path ()));
    QStringList const logs = setup.logs ();
    qunsetenv ("DECODIUM_EXTERNAL_LOG_DIRS");
    for (QString const& path : mine) QCOMPARE (logs.count (QFileInfo {path}.canonicalFilePath ()), 1);
    QCOMPARE (logs.count (QFileInfo {elsewhere}.canonicalFilePath ()), 1);
    for (QString const& path : mine) QFile::remove (path);
    QStringList const roots {QFileInfo {own}.canonicalFilePath (), QFileInfo {data}.canonicalFilePath (), QFileInfo {m_dir.path ()}.canonicalFilePath (),
                             QFileInfo {QStandardPaths::writableLocation (QStandardPaths::AppDataLocation)}.canonicalFilePath ()};
    for (QString const& path : logs)
      QVERIFY2 (std::any_of (roots.begin (), roots.end (), [&path] (QString const& root) { return !root.isEmpty () && path.startsWith (root); }), qPrintable (path));
    QVERIFY (!setup.logs ().contains (QFileInfo {elsewhere}.canonicalFilePath ()));
  }

  void tellsWhenTheStationsChange ()
  {
    QDate const now = QDateTime::currentDateTimeUtc ().date ();
    QString const path = log (wsjtx (now, "CQ K1ABC FN42") + wsjtx (now.addDays (-2), "CQ W9XYZ EN37"));
    constexpr int kEvery = 300;
    Notices notices;
    std::atomic<bool> elsewhere {false};
    QThread* const here = QThread::currentThread ();
    StationLog stations {[&] (std::vector<BookStation> const& list) {
      elsewhere = QThread::currentThread () != here;
      notices (list);
    }, {m_dir.filePath (QStringLiteral ("told.dat")), [path] { return QStringList {path}; }, 100, kEvery, 0}};
    QVERIFY (stations.stations ().empty ());
    stations.start ();
    stations.start ();
    QTRY_COMPARE (notices.count.load (), 1);
    QVERIFY (elsewhere);
    QCOMPARE (notices.stations.load (), size_t {2});
    QCOMPARE (stations.stations ().size (), size_t {2});

    // The same as before.
    put (path, wsjtx (now, "CQ K1ABC FN42"), QIODevice::Append);
    QTest::qWait (3 * kEvery);
    QCOMPARE (notices.count.load (), 1);

    put (path, wsjtx (now, "CQ G4NEW IO91"), QIODevice::Append);
    QTRY_COMPARE (notices.count.load (), 2);
    QCOMPARE (notices.stations.load (), size_t {3});
    put (path, wsjtx (now, "CQ G4NEW IO92", "235959"), QIODevice::Append);     // it has moved
    QTRY_COMPARE (notices.count.load (), 3);
    QVERIFY2 (notices.closest >= kEvery / 2, qPrintable (QString::number (notices.closest)));
    stations.stop ();
    stations.stop ();
    put (path, wsjtx (now, "CQ G4XYZ IO91"), QIODevice::Append);
    QTest::qWait (2 * kEvery);
    QCOMPARE (notices.count.load (), 3);
    stations.start ();
    QTRY_COMPARE (stations.stations ().size (), size_t {4});
  }

  void whoSentIt_data ()
  {
    QTest::addColumn<QByteArray> ("message");
    QTest::addColumn<bool> ("known");
    QTest::addColumn<bool> ("knownIfGiven");     // the decoder has put the callsign there
    auto const row = [] (char const* message, bool known, bool knownIfGiven) { QTest::newRow (message) << QByteArray {message} << known << knownIfGiven; };

    row ("CQ YB7SKM OJ63", true, true);
    row ("CQ DX YB7SKM OJ63", true, true);
    row ("K1ABC YB7SKM OJ63", true, true);
    row ("<...> YB7SKM OJ63 ?", true, true);
    row ("K1ABC YB7SKM R OJ63", true, true);
    row ("CQ YB7SKM", true, false);
    row ("K1ABC YB7SKM -12", true, false);
    row ("K1ABC YB7SKM RR73", true, false);
    row ("K1ABC YB7SKM", true, false);

    row ("CQ YB7SKM OJ64", false, false);
    row ("K1ABC YB7SKM R OJ64", false, false);
    row ("YB7SKM K1ABC -12", false, false);      // is being called
    row ("CQ YB7SKN OJ63", false, false);
    row ("CQ YB7SK OJ63", false, false);
    row ("CQ YB7SKM/P OJ63", false, false);
    row ("K1ABC <YB7SKM> OJ63", false, false);
    row ("TNX YB7SKM OJ63", false, false);
    row ("YB7SKM", false, false);
    row ("CQ", false, false);
    row ("   ", false, false);
    row ("CQ YB7SKM OJ63 A B C D E F", true, true);
  }

  void whoSentIt ()
  {
    QFETCH (QByteArray, message);
    QDate const now = QDateTime::currentDateTimeUtc ().date ();
    QByteArray text = long_log (now, 700, 700);
    for (char const* call : {"CQ YB7SKM OJ63", "CQ YB7SKL OJ64", "CQ YB7SKO OJ63", "CQ YB7SK OJ64"}) text += wsjtx (now, call);
    QString const path = log (text);
    StationLog stations {[] (std::vector<BookStation> const&) {}, {m_dir.filePath (QStringLiteral ("who.dat")), [path] { return QStringList {path}; }, 1000, 300, 0}};
    QVERIFY (!stations.sent_by_known (message.toStdString (), false));     // not read yet
    stations.start ();
    QTRY_COMPARE (stations.stations ().size (), size_t {704});
    QTEST (stations.sent_by_known (message.toStdString (), false), "known");
    QTEST (stations.sent_by_known (message.toStdString (), true), "knownIfGiven");
    for (BookStation const& station : stations.stations ()) QVERIFY (stations.sent_by_known ("CQ " + station.call + ' ' + station.grid, true));
  }

  void startsFromWhatItKept ()
  {
    QDate const now = QDateTime::currentDateTimeUtc ().date ();
    QString const path = log (long_log (now, 80000));
    QVERIFY (QFileInfo {path}.size () > 4 << 20);
    QString const store = m_dir.filePath (QStringLiteral ("kept.dat"));
    {
      StationLog first {{}, {store, [path] { return QStringList {path}; }, 1000, 60000, 0}};
      first.start ();
      QTRY_VERIFY (QFileInfo::exists (store));
      QTRY_COMPARE (first.stations ().size (), size_t {500});
    }
    // At once. Who was added to the logs meanwhile comes with the next notice, at its time.
    QString const added = log (wsjtx (now, "CQ G4NEW IO91"));
    constexpr int kEvery = 1000;
    Notices notices;
    std::atomic<size_t> first {0};
    StationLog second {[&] (std::vector<BookStation> const& list) {
      if (!first) first = list.size ();
      notices (list);
    }, {store, [added] { return QStringList {added}; }, 1000, kEvery, 0}};
    second.start ();
    QTRY_COMPARE (notices.count.load (), 2);
    QCOMPARE (first.load (), size_t {500});
    QCOMPARE (notices.stations.load (), size_t {501});
    QVERIFY2 (notices.closest >= kEvery / 2, qPrintable (QString::number (notices.closest)));
  }

  // Part of the logs would give a part of the stations, and wrong chances.
  void tellsNothingBeforeTheEndOfTheFirstReading ()
  {
    QDate const now = QDateTime::currentDateTimeUtc ().date ();
    QString const path = log (long_log (now, 40000) + wsjtx (now, "CQ W9END EN37"));
    QString const store = m_dir.filePath (QStringLiteral ("part.dat"));
    {
      StationTally part {1000};
      QVERIFY (!part.read ({path}, noon (now), [] { return false; }));
      QCOMPARE (part.stations (noon (now)).size (), size_t {500});
      QVERIFY (part.save (store));
    }
    std::atomic<size_t> first {0};
    StationLog stations {[&first] (std::vector<BookStation> const& list) { if (!first) first = list.size (); },
                         {store, [path] { return QStringList {path}; }, 1000, 60000, 100}};
    stations.start ();
    QTRY_VERIFY (first.load ());
    QCOMPARE (first.load (), size_t {501});
  }

  void stopsInTheMiddleOfTheFirstReading ()
  {
    QDate const now = QDateTime::currentDateTimeUtc ().date ();
    QString const path = log (long_log (now, 80000));       // six pieces
    std::atomic<int> notices {0};
    StationLog stations {[&notices] (std::vector<BookStation> const&) { ++notices; },
                         {m_dir.filePath (QStringLiteral ("stopped.dat")), [path] { return QStringList {path}; }, 1000, 60000, 2000}};
    stations.start ();
    QTest::qWait (100);
    QElapsedTimer timer;
    timer.start ();
    stations.stop ();
    QVERIFY2 (timer.elapsed () < 1500, qPrintable (QString::number (timer.elapsed ())));
    QCOMPARE (notices.load (), 0);
    QVERIFY (stations.stations ().empty ());
  }

  void leavesTheLogsAlone ()
  {
    QDate const now = QDateTime::currentDateTimeUtc ().date ();
    QString const path = log (wsjtx (now, "CQ K1ABC FN42"));
    std::atomic<int> asked {0};
    StationLog stations {{}, {m_dir.filePath (QStringLiteral ("off.dat")), [path, &asked] { ++asked; return QStringList {path}; }, 100, 20, 0}};
    qputenv ("DECODIUM_DISABLE_FT8_HASH_LOG_REFRESH", "1");
    stations.start ();
    QTest::qWait (100);
    qunsetenv ("DECODIUM_DISABLE_FT8_HASH_LOG_REFRESH");
    QCOMPARE (asked.load (), 0);
    QVERIFY (stations.stations ().empty ());
    stations.start ();
    QTRY_COMPARE (stations.stations ().size (), size_t {1});
  }
};

QTEST_GUILESS_MAIN (TestFtxStationLog)
#include "test_ftx_station_log.moc"
