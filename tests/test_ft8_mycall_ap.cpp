#include <QtTest>
#include <QScopeGuard>
#include <algorithm>
#include <array>
#include <cmath>
#include <random>

#include "Detector/FT8DecodeWorker.hpp"
#include "Detector/Ft8PrimeRetry.hpp"
#include "Decoder/decodedtext.h"
#include "Modulator/FtxWaveformGenerator.hpp"

extern "C" {
void ftx_ft8_set_ap_mycall_enabled_c (int enabled);
int ftx_ft8_ap_mycall_enabled_c ();
int ftx_ft8_prepare_ap_pass_c (int ipass, int progress, int cqonly, int contest,
                             int nfqso, int nftx, float frequency, int width,
                             int const* apsym, int const* aph10,
                             float const* llra, float const* llrc,
                             float* llrz, int* mask, int* type);
int ftx_encode_ft8_candidate_c (char const* message, char* sent, int* tones,
                                signed char* codeword);
}

class TestFt8MyCallAp : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  void primeSyncLivePasses ()
  {
    using decodium::prime8::plan;
    decodium::ft8::DecodeRequest request;
    request.audio.fill (0, 180000);
    request.ndepth = 4;
    request.maxDecodeMs = 4200;
    request.supplemental = true;
    auto skipped = [] (auto const& r, bool enabled = true) {
      auto const retry = plan (r, enabled);
      return !retry.collect && retry.reserveMs == 0;
    };
    QVERIFY (plan (request, true).collect);
    QCOMPARE (plan (request, true).reserveMs, 530);
    request.subpass = true;
    QVERIFY (skipped (request)); // Separate harvest after an earlier deep pass.
    request.osdFollowup = true; // Only depth-4 pass in the embedded live decoder.
    QVERIFY (plan (request, true).collect);
    QCOMPARE (plan (request, true).reserveMs, 530);
    QVERIFY (skipped (request, false));
    auto other = request;
    other.ndepth = 3;
    QVERIFY (skipped (other));
    other = request; other.nzhsym = 47;
    QVERIFY (skipped (other));
    other = request; other.cpuPressureLimited = true;
    QVERIFY (skipped (other));
    other = request; other.nagain = 1;
    QVERIFY (skipped (other));
    other = request; other.ncontest = 7;
    QVERIFY (skipped (other));
    other = request; other.superFoxEnabled = true;
    QVERIFY (skipped (other));
    other = request; other.emedelay = 2.5f;
    QVERIFY (skipped (other));
    other = request; other.hasFreshAudio = false;
    QVERIFY (skipped (other));
    other = request; other.audio.resize (120000);
    QVERIFY (skipped (other));
    request.maxDecodeMs = 1500;
    QCOMPARE (plan (request, true).reserveMs, 0);
  }

  void houndReportRequiresCompleteSecondHalf ()
  {
    QString const prefix = QStringLiteral ("004230 -11  0.1  607 ~  ");
    QString const local = QStringLiteral ("G0YCE");
    QString const fox = QStringLiteral ("DP1POL");
    QString report;
    for (QString const& message : {QStringLiteral ("IK7YCE RR73;"),
                                   QStringLiteral ("IK7YCE RR73; G0YCE"),
                                   QStringLiteral ("IK7YCE RR73; G0YCE <DP1POL>")}) {
      DecodedText const row {prefix + message};
      QVERIFY (!row.report (local, fox, report));
      QVERIFY (report.isEmpty ());
    }
    DecodedText const complete {prefix + QStringLiteral ("IK7YCE RR73; G0YCE <DP1POL> -10")};
    QVERIFY (complete.report (local, fox, report));
    QCOMPARE (report, QStringLiteral ("-10"));
  }

  void eligibility ()
  {
    using decodium::ft8::allowMyCallAp;
    constexpr qint64 now = 1000000;
    QVERIFY (!allowMyCallAp (false, false, 0, now));
    QVERIFY (allowMyCallAp (false, true, 0, now));
    QVERIFY (allowMyCallAp (true, false, 0, now));
    QVERIFY (allowMyCallAp (false, false, now, now));
    QVERIFY (allowMyCallAp (false, false, now - 179999, now));
    QVERIFY (!allowMyCallAp (false, false, now - 180000, now));
    QVERIFY (!allowMyCallAp (false, false, now + 1, now));
  }

  void mycallPassSuppressedButCqRetained ()
  {
    int const previous = ftx_ft8_ap_mycall_enabled_c ();
    auto const restore = qScopeGuard ([previous] {
      ftx_ft8_set_ap_mycall_enabled_c (previous);
    });
    std::array<int, 58> symbols;
    std::array<int, 10> fox;
    std::array<float, 174> a, c, z;
    std::array<int, 174> mask;
    symbols.fill (1); fox.fill (-1); a.fill (0.5f); c.fill (0.25f);
    int type = -1;
    auto prepare = [&] (int cqonly) {
      return ftx_ft8_prepare_ap_pass_c (6, 3, cqonly, 0, 1500, 1600, 1505.f, 100,
          symbols.data (), fox.data (), a.data (), c.data (), z.data (), mask.data (), &type);
    };
    ftx_ft8_set_ap_mycall_enabled_c (1);
    QCOMPARE (prepare (0), 1);
    QCOMPARE (type, 3);
    ftx_ft8_set_ap_mycall_enabled_c (0);
    QCOMPARE (prepare (0), 0);
    QCOMPARE (prepare (1), 1);
    QCOMPARE (type, 1);
  }

  void workerApSnapshot_data ()
  {
    QTest::addColumn<bool> ("mycall");
    QTest::addColumn<bool> ("ap");
    QTest::addColumn<bool> ("pressure");
    QTest::newRow ("idle-listening") << false << true << false;
    QTest::newRow ("recent-tx") << true << true << false;
    QTest::newRow ("ap-disabled") << true << false << false;
    QTest::newRow ("cpu-pressure") << true << true << true;
  }

  void workerApSnapshot ()
  {
    QFETCH (bool, mycall);
    QFETCH (bool, ap);
    QFETCH (bool, pressure);
    bool const expected = mycall && ap && !pressure;
    int const previous = ftx_ft8_ap_mycall_enabled_c ();
    auto const restore = qScopeGuard ([previous] {
      ftx_ft8_set_ap_mycall_enabled_c (previous);
    });
    // Deliberately disagree with the queued request: the worker must apply its
    // snapshot during decoding, then restore the enclosing runtime's state.
    ftx_ft8_set_ap_mycall_enabled_c (expected ? 0 : 1);
    decodium::ft8::FT8DecodeWorker worker;
    decodium::ft8::DecodeRequest request;
    request.audio.fill (0, 180000);
    request.availableSamples = request.audio.size ();
    request.nfa = 1300; request.nfb = 1700;
    request.nfqso = request.nftx = 1500;
    request.lft8apon = ap;
    request.apMyCallEnabled = mycall;
    request.cpuPressureLimited = pressure;
    request.maxDecodeMs = 1000;
    request.mycall = "9H1SR";
    request.hiscall = "K1ABC";
    int observed = -1;
    int deliveries = 0;
    connect (&worker, &decodium::ft8::FT8DecodeWorker::decodeReady, this,
             [&] (quint64, QStringList) {
      observed = ftx_ft8_ap_mycall_enabled_c ();
      ++deliveries;
    }, Qt::DirectConnection);
    worker.decode (request);
    QCOMPARE (deliveries, 1);
    QCOMPARE (observed, expected ? 1 : 0);
    QCOMPARE (ftx_ft8_ap_mycall_enabled_c (), expected ? 0 : 1);
  }

  void realDirectedMessageStillDecodesWhileIdle_data ()
  {
    QTest::addColumn<int> ("startMs");
    QTest::newRow ("nominal") << 500;
    QTest::newRow ("after-EA5IL-report") << 800;
    QTest::newRow ("decode-deadline") << 1200;
    QTest::newRow ("commit-deadline") << 1400;
    QTest::newRow ("audio-deadline") << 1800;
  }

  void realDirectedMessageStillDecodesWhileIdle ()
  {
    QFETCH (int, startMs);
    std::array<int, 79> tones {};
    std::array<signed char, 174> bits {};
    std::array<char, 37> sent {};
    QByteArray const message = QByteArray ("9H1SR K1ABC -11").leftJustified (37, ' ');
    QVERIFY (ftx_encode_ft8_candidate_c (message.constData (), sent.data (),
                                        tones.data (), bits.data ()) != 0);
    auto const wave = decodium::txwave::generateFt8Wave (
        tones.data (), 79, 1920, 2.f, 12000.f, 1500.f);
    QVERIFY (!wave.isEmpty ());
    decodium::ft8::DecodeRequest request;
    request.audio.fill (0, 180000);
    std::mt19937 random (618);
    std::normal_distribution<float> noise (0.f, 200.f);
    for (auto& sample : request.audio) sample = short (noise (random));
    int const startSample = startMs * 12;
    QVERIFY (wave.size () + startSample <= request.audio.size ());
    for (int i = 0; i < wave.size (); ++i)
      request.audio[i + startSample] += short (2000.f * wave[i]);
    request.availableSamples = request.audio.size ();
    request.nfa = 1300; request.nfb = 1700;
    request.nfqso = request.nftx = 1500;
    request.lft8apon = 1;
    request.apMyCallEnabled = false;
    request.mycall = "9H1SR";
    request.hiscall = "K1ABC";
    decodium::ft8::FT8DecodeWorker worker;
    QStringList decoded;
    connect (&worker, &decodium::ft8::FT8DecodeWorker::decodeReady, this,
             [&] (quint64, QStringList rows) { decoded = rows; }, Qt::DirectConnection);
    worker.decode (request);
    QVERIFY2 (decoded.join ('\n').contains (QStringLiteral ("9H1SR K1ABC -11")),
              qPrintable (decoded.join ('\n')));
  }

  void collisionDoesNotPrioritiseIdleSignoff ()
  {
    // Both recipients produce the same type-4 waveform. Reuse the worker
    // across a DX change to exercise the cached context as well.
    std::array<int, 79> tones {};
    std::array<signed char, 174> bits {};
    std::array<char, 37> sent {};
    auto const message = QByteArray ("<EC1A> TC26YOTA RR73").leftJustified (37, ' ');
    QVERIFY (ftx_encode_ft8_candidate_c (message.constData (), sent.data (),
                                        tones.data (), bits.data ()) != 0);
    auto const wave = decodium::txwave::generateFt8Wave (
        tones.data (), 79, 1920, 2.f, 12000.f, 1779.f);
    decodium::ft8::DecodeRequest request;
    request.audio.fill (0, 180000);
    int const offset = 700 * 12;
    QVERIFY (!wave.isEmpty () && wave.size () + offset <= request.audio.size ());
    for (int i = 0; i < wave.size (); ++i)
      request.audio[i + offset] = short (2000.f * wave[i]);
    request.availableSamples = request.audio.size ();
    request.nfa = 1600; request.nfb = 1950;
    request.nfqso = request.nftx = 1779;
    request.mycall = "9H1SR";
    request.lft8apon = 1;
    request.apMyCallEnabled = false;
    request.ndepth = 2;
    request.threadCount = 2;
    decodium::ft8::FT8DecodeWorker worker;
    QVector<decodium::ft8::DecodedEntry> entries;
    connect (&worker, &decodium::ft8::FT8DecodeWorker::decodedEntriesReady, this,
             [&] (quint64, QVector<decodium::ft8::DecodedEntry> rows) { entries = rows; },
             Qt::DirectConnection);
    for (int slot : {230515, 230545, 230615})
      {
        bool const selected = slot == 230545;
        request.nutc = slot;
        request.hiscall = selected ? QByteArray ("TC26YOTA") : QByteArray ();
        entries.clear ();
        worker.decode (request);
        QStringList rows;
        for (auto const& decoded : entries) rows.append (decoded.row);
        QVERIFY2 (entries.size () == 1, qPrintable (rows.join ('\n')));
        auto const& entry = entries.constFirst ();
        QVERIFY2 (entry.message.endsWith (QStringLiteral (" TC26YOTA RR73")), qPrintable (entry.row));
        QCOMPARE (entry.addressedToMe, selected);
        QCOMPARE (entry.isUiPriority (), selected);
        QCOMPARE (entry.row.contains (QStringLiteral ("9H1SR")), selected);
      }
  }

  void cleanupTestCase () { decodium::ft8::shutdownHashSeedWorker (); }
};

QTEST_GUILESS_MAIN (TestFt8MyCallAp)
#include "test_ft8_mycall_ap.moc"
