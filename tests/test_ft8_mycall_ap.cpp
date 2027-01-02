#include <QtTest>
#include <QScopeGuard>
#include <QScopedValueRollback>
#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <cstdio>
#include <cstring>
#include <QSharedMemory>
#include <QStandardPaths>
#include "Detector/Ft8PrimeCombine.hpp"
#include "Detector/Ft8PrimeProjection.hpp"

#include "Detector/FT8DecodeWorker.hpp"
#include "Detector/Ft8PrimeRetry.hpp"
#include "Decoder/decodedtext.h"
#include "Modulator/FtxWaveformGenerator.hpp"

extern "C" {
void ftx_ft8_a7_search_initial_c (std::complex<float> const*, int, float, float, int*, float*);
void ftx_ft8_a7_refine_search_c (std::complex<float> const*, int, float, int, int*, float*, float*);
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

  void primeProjectionMatchesScalar ()
  {
    using namespace decodium::prime8::projection;
    std::array<double, 17> slopes {};
    for (int k = 0; k < 17; ++k) slopes[k] = (k - 8) * 0.125;
    Rotations const rotations (slopes);
    std::mt19937 rng (6317);
    std::uniform_real_distribution<float> sample (-2.f, 2.f);
    for (int trial = 0; trial < 400; ++trial)
      {
        Symbols z;
        for (auto& group : z)
          for (auto& symbol : group)
            symbol = {sample (rng), sample (rng)};
        Magnitudes actual;
        calculate (z, rotations, actual);
        for (int g = 0; g < 3; ++g)
          for (int k = 0; k < 17; ++k)
            QVERIFY (actual[g][k] == scalar (z[g], rotations, k));
      }
  }

  void primeBatchMatchesSingleCandidate ()
  {
    using namespace decodium::prime8;
    auto const batch = syncBatch ();
    if (!batch.search) QSKIP ("Single-candidate build");
    QVERIFY (batch.width == 4 || batch.width == 8);
    QScopedValueRollback<bool> usePrime (adaptive, true);
    std::vector<Baseband> group (batch.width);
    std::mt19937 rng (481);
    // Include partial symbols, the last full 79-symbol window and ties.
    constexpr int positions[] = {-2304, -10, -1, 0, 10, 87, 100, 284, 285, 941};
    for (int trial = 0; trial < 32; ++trial) {
      for (int j = 0; j < batch.width; ++j) {
        auto& lane = group[j];
        lane.start = trial < 10 ? positions[(trial+j)%10] : 10 + int (rng () % 260);
        auto sample = [&] { return float (rng () >> 8) / 8388608.f - 1.f; };
        for (auto& z : lane.samples)
          z = trial ? std::complex<float> (sample (), sample ()) : std::complex<float> {};
      }
      auto reference = group;
      batch.search (group.data (), false);
      for (int j = 0; j < batch.width; ++j) {
        auto& ref = reference[j];
        ftx_ft8_a7_search_initial_c (ref.samples.data (), 2812, 200.f, ref.start/200.f-.5f,
                                     &ref.start, &ref.offset);
        QCOMPARE (group[j].start, ref.start);
        QVERIFY (group[j].offset == ref.offset);
      }
      batch.search (group.data (), true);
      for (int j = 0; j < batch.width; ++j) {
        auto& ref = reference[j];
        ftx_ft8_a7_refine_search_c (ref.samples.data (), 2812, 200.f, ref.start,
                                    &ref.start, &ref.score, nullptr);
        QCOMPARE (group[j].start, ref.start);
        QVERIFY (group[j].score == ref.score);
      }
    }
  }

  void primeBatchTail ()
  {
    using namespace decodium::prime8;
    auto const batch = syncBatch ();
    QScopedValueRollback<bool> usePrime (adaptive, true);
    std::vector<float> audio (180000);
    std::mt19937 rng (841);
    for (auto& sample : audio) sample = float (int (rng () % 401) - 200);
    for (int j = 0; j < 2; ++j) {
      std::array<int, 79> tones {};
      std::array<signed char, 174> bits {};
      std::array<char, 37> text {};
      auto const msg = QByteArray (j ? "CQ F5XYZ JN18" : "CQ K1ABC FN42").leftJustified (37, ' ');
      QVERIFY (ftx_encode_ft8_candidate_c (msg.constData (), text.data (), tones.data (), bits.data ()));
      auto const wave = decodium::txwave::generateFt8Wave (
          tones.data (), 79, 1920, 2.f, 12000.f, 1000.f + j*1000.f);
      QVERIFY (!wave.isEmpty () && wave.size () + 6000 <= int (audio.size ()));
      for (int i = 0; i < wave.size (); ++i) audio[i+6000] += 2000.f * wave[i];
    }
    // Put the second station in the remainder after a complete batch.
    auto packet = std::make_unique<Packet> ();
    packet->count = batch.width + 1;
    packet->noise.fill (1.f);
    for (int i = 0; i < packet->count; ++i)
      packet->attempts[i].values = {300.f + 45.f*i, 0.f, 3.f, 0.f};
    packet->attempts[0].values[0] = 1001.f;
    packet->attempts[batch.width].values[0] = 2000.f;
    auto reference = std::make_unique<Packet> (*packet);
    retryCandidates (*reference, audio.data (), nullptr, {1, nullptr, "scalar"});
    retryCandidates (*packet, audio.data (), nullptr, batch);
    QCOMPARE (reference->recovered, 2);
    QCOMPARE (packet->recovered, reference->recovered);
    for (int i = 0; i < packet->recovered; ++i) {
      auto const& a = reference->hits[i];
      auto const& b = packet->hits[i];
      QVERIFY (a.message == b.message && a.bits == b.bits);
      QVERIFY (a.snr == b.snr && a.dt == b.dt && a.frequency == b.frequency && a.quality == b.quality);
    }
  }

  void primeCombineWindows ()
  {
    using namespace decodium::prime8;
    Window old;
    old.slot = 5759;
    old.dialHz = 7074000;
    old.session = 4;
    Window next = old;
    next.slot += 2; // The following turn, across UTC midnight.
    QVERIFY (!next.follows (old)); // A frozen audio buffer.
    next.samples[0] = 123;
    QVERIFY (next.follows (old));
    for (int delta : {-2, 0, 1, 3, 4, 5762}) {
      next.slot = old.slot + delta;
      QVERIFY (!next.follows (old));
    }
    next.slot = old.slot + 2;
    next.dialHz = 14074000;
    QVERIFY (!next.follows (old));
    next.dialHz = old.dialHz;
    ++next.session;
    QVERIFY (!next.follows (old));
    Observation a {}, b {};
    a.hz = 1087; b.hz = 1089;
    a.sync = b.sync = 7;
    b.dt = .1f;
    QVERIFY (nearby (a, b));
    b.dt = .13f;
    QVERIFY (!nearby (a, b));
    b.dt = 0; b.hz = 1090;
    QVERIFY (!nearby (a, b));
    b.hz = a.hz; b.sync = 6;
    QVERIFY (!nearby (a, b));
  }

  void primeLateDelivery_data ()
  {
    QTest::addColumn<bool> ("combined");
    QTest::newRow ("ordinary-late") << false;
    QTest::newRow ("combined-on-time") << true;
  }

  void primeLateDelivery ()
  {
    using namespace decodium::ft8;
    QFETCH (bool, combined);
    // The ordinary search takes all the time it is given there, and leaves none.
    if (combined && qEnvironmentVariableIntValue ("DECODIUM_TEST_TIME_SCALE") > 1)
      QSKIP ("needs real-time speed");
    QByteArray const previous = qgetenv ("DECODIUM_FT8_PRIMESYNC_V19");
    QByteArray const previousCombine = qgetenv ("DECODIUM_FT8_PRIME_COMBINE");
    auto const restore = qScopeGuard ([previous, previousCombine] {
      if (previous.isNull ()) qunsetenv ("DECODIUM_FT8_PRIMESYNC_V19");
      else qputenv ("DECODIUM_FT8_PRIMESYNC_V19", previous);
      if (previousCombine.isNull ()) qunsetenv ("DECODIUM_FT8_PRIME_COMBINE");
      else qputenv ("DECODIUM_FT8_PRIME_COMBINE", previousCombine);
    });
    qputenv ("DECODIUM_FT8_PRIMESYNC_V19", "1");
    qputenv ("DECODIUM_FT8_PRIME_COMBINE", "1");
    FT8DecodeWorker worker;
    QSignalSpy pass (&worker, &FT8DecodeWorker::primePass);
    QSignalSpy monitor (&worker, &FT8DecodeWorker::primeRecovery);
    QSignalSpy late (&worker, &FT8DecodeWorker::primeLateRecovery);
    QSignalSpy ordinary (&worker, &FT8DecodeWorker::decodeReady);
    DecodeRequest req;
    req.serial = 1;
    req.nutc = 45;
    req.primeSlot = combined ? 3 : -1;
    req.primeDialHz = 7074000;
    req.audio.resize (180000);
    std::mt19937 rng (101);
    std::normal_distribution<float> noise (0.f, 240.f);
    for (auto& sample : req.audio) sample = short (noise (rng));
    req.availableSamples = req.audio.size ();
    req.ndepth = 4;
    req.nfa = 0; req.nfb = 5000;
    req.nfqso = req.nftx = 1500;
    req.maxDecodeMs = combined ? 8000 : 1800;
    req.subpass = req.supplemental = req.osdFollowup = true;
    worker.markLatestDecodeSerial (req.serial);
    worker.decode (req);
    QCOMPARE (ordinary.size (), 1);
    QCOMPARE (pass.size (), 1);
    if (!combined) {
      QCOMPARE (pass.first ().at (3).toString (), QStringLiteral ("pending"));
      QVERIFY (monitor.isEmpty () && late.isEmpty ());
      // Simulate the following slot, and overwrite all original input data.
      worker.markLatestDecodeSerial (++req.serial);
      req.primeDialHz = 14074000;
      req.nutc = 100;
      req.audio.clear ();
      QTRY_COMPARE_WITH_TIMEOUT (pass.size (), 2, 10000);
    }
    QCOMPARE (pass.last ().at (3).toString (), QStringLiteral ("completed"));
    QCOMPARE (monitor.size (), 1);
    QCOMPARE (monitor.first ().at (6).toBool (), combined);
    QVERIFY (!ordinary.first ().at (1).toStringList ().join ('\n').contains (QStringLiteral ("CQ K1ABC FN42")));
    QTRY_COMPARE (late.size (), 1);
    QCOMPARE (late.first ().at (0).toString (), QStringLiteral ("000045"));
    QCOMPARE (late.first ().at (1).toString (), QStringLiteral ("CQ K1ABC FN42"));
    QCOMPARE (late.first ().at (4).toInt (), 2107);
    QCOMPARE (late.first ().at (6).toLongLong (), 7074000);
    QCOMPARE (ordinary.size (), 1);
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

  void dualReplyReportBelongsOnlyToSecondHound ()
  {
    QString const prefix = QStringLiteral ("004230 -11  0.1  607 ~  ");
    QString const fox = QStringLiteral ("LZ2PL");
    DecodedText const dual {prefix + QStringLiteral ("DL1NB RR73; G7LFC <LZ2PL> +04")};
    QString sender, grid;
    dual.deCallAndGrid (sender, grid);
    QCOMPARE (sender, fox);

    QString report = QStringLiteral ("-11");
    for (QString const& local : {QStringLiteral ("IK7YCE"), QStringLiteral ("DL1NB")}) {
      QVERIFY (dual.report (local, fox, report));
      QCOMPARE (report, QStringLiteral ("-11"));
    }
    QVERIFY (dual.report (QStringLiteral ("G7LFC"), fox, report));
    QCOMPARE (report, QStringLiteral ("+04"));

    // Ordinary replies retain the existing fallback to the selected DX.
    DecodedText const ordinary {prefix + QStringLiteral ("G7LFC LZ2PL -08")};
    QVERIFY (ordinary.report (QStringLiteral ("IK7YCE"), fox, report));
    QCOMPARE (report, QStringLiteral ("-08"));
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

// Exercise the real IPC and worker without relying on a particular weak
// signal decoding. Only the test executable returns these artificial hits.
static int primeTestChild ()
{
  char line[64];
  if (!std::fgets (line, sizeof (line), stdin)) return 1;
  QByteArray const key = QByteArray (line).trimmed ();
  QSharedMemory memory (QString::fromLatin1 (key));
  using decodium::prime8::Packet;
  if (!memory.attach () || memory.size () < qsizetype (sizeof (Packet))) return 2;
  auto packet = std::make_unique<Packet> ();
  std::memcpy (packet.get (), memory.constData (), sizeof (Packet));
  if (packet->count < 2) return 3;
  bool const combined = packet->slot == 3;
  if (!combined) QThread::msleep (1400);
  packet->recovered = 2;
  auto& hit = packet->hits[0];
  hit.combined = combined;
  hit.frequency = 2107;
  hit.snr = -18;
  hit.quality = .4f;
  hit.message.fill (' ');
  QByteArray const message ("CQ K1ABC FN42");
  std::copy (message.cbegin (), message.cend (), hit.message.begin ());
  packet->hits[1] = hit; // Duplicate must not be delivered twice.
  std::memcpy (memory.data (), packet.get (), sizeof (Packet));
  std::printf ("PRIME %s 0 %d\n", key.constData (), combined ? 0 : 1400);
  std::fflush (stdout);
  return 0;
}

int main (int argc, char** argv)
{
  QCoreApplication app (argc, argv);
  QStandardPaths::setTestModeEnabled (true);
  if (argc == 3 && !std::strcmp (argv[1], "--ft8-prime-retry")
      && !std::strcmp (argv[2], "--serve"))
    return primeTestChild ();
  TestFt8MyCallAp test;
  return QTest::qExec (&test, argc, argv);
}
#include "test_ft8_mycall_ap.moc"
