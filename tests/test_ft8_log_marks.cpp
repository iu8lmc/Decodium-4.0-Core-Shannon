// The marks that the log puts after a message (NativeDecodeLogBatch::recognisedMark) and what the
// FT8 worker makes of them when it reads the log again to learn who is calling. The source of the
// worker is included to reach its internal functions.
#include "../Detector/FT8DecodeWorker.cpp"

#include <QtTest>

using namespace decodium::ft8;

class TestFt8LogMarks : public QObject
{
  Q_OBJECT

  static QString row (QString const& message)
  {
    return (QStringLiteral ("261230_101500     14.074  Rx  FT8    -12  0.2 1500  ") + message).toUpper ();
  }

private slots:
  void marks_data ()
  {
    QTest::addColumn<QString> ("mark");
    QTest::addColumn<bool> ("decoded");
    for (char const* mark : {"", " ?", " a7", " a8", " ? a7", " ^"}) QTest::newRow (mark) << QString {mark} << true;
    for (char const* mark : {" a9", " ? a9"}) QTest::newRow (mark) << QString {mark} << false;
  }

  void marks ()
  {
    QFETCH (QString, mark);
    QFETCH (bool, decoded);
    LoggedSeedLine line;
    QCOMPARE (match_logged_seed_line (SeedLineKind::KnownCq, row ("CQ K1ABC FN42" + mark), line), decoded);
    if (decoded) QCOMPARE (line.text + ' ' + line.grid, QStringLiteral ("K1ABC FN42"));
    QCOMPARE (match_logged_seed_line (SeedLineKind::KnownCqCall, row ("CQ K1ABC" + mark), line), decoded);
    if (decoded) QCOMPARE (line.text, QStringLiteral ("K1ABC"));
    for (char const* message : {"CQ K1ABC FN42", "CQ K1ABC", "W9XYZ K1ABC FN42", "W9XYZ K1ABC R-12", "W9XYZ K1ABC RR73"})
      {
        QVERIFY (match_logged_seed_line (SeedLineKind::A7, row (message + mark), line));
        QCOMPARE (normalize_a7_logged_message (line.text), decoded ? QString {message} : QString {});
      }
  }
};

QTEST_GUILESS_MAIN (TestFt8LogMarks)
#include "test_ft8_log_marks.moc"
