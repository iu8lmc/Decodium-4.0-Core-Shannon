// Replays consecutive 15 s recordings through the real FT8 worker, with the same
// passes and time limits the application gives to every slot: fast, deep and,
// when enabled, the list-only harvest. Unlike ft8_stage_compare it measures what
// an operator sees in a slot, with the history of the previous slots.
//
//   ft8_live_bench [--harvest 0|1] [--again 0|1] [--threads N] [--stations FILE] sHHMMSS.wav ...
//   ft8_live_bench --ft4 [--again 0|1] [--depth N] [--start ms] [--patient] [--stations FILE] date_HHMMSS.wav ...
//
// --again adds the search without the signals already decoded: before the harvest,
// or in its place with --harvest 0.
// --patient: the second search has all the time it needs, to compare two versions of the
// decoder on a computer that is doing something else.
// --slow K: a computer K times slower. The passes get their time divided by K and take K times
// as long on the clock of the slot.
// --stations: the stations heard in the past, "CALL GRID ODDS" in every line; see
// Detector/FtxStationBook.hpp.
//
// Prints one line per message: UTC, pass (F, D, H, P = PrimeSync helper), SNR,
// DT, frequency, a priori type, quality, message; then the time of every pass.
// On the standard error, the rows given before the end of a pass, with the time. The
// FT4 lines are those of ftx_residual_bench: 0 is the final decode of the slot, 1
// the second search.
#include "Detector/FT4DecodeWorker.hpp"
#include "Detector/FT8DecodeWorker.hpp"
#include "Detector/Ft8PrimeRetry.hpp"
#include "Detector/FtxStationBook.hpp"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMutex>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QThread>
#include <QtEndian>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

extern "C" void ftx_ft4_set_sync_candidates_c (int mode);

namespace
{
constexpr int kSamples = 180000;
constexpr int kFt4Samples = 72576;   // what WSJT-X saves
constexpr int kFt4Slot = 90000;

QVector<short> readWav (QString const& path, int least = kSamples, int most = kSamples)
{
  QFile file {path};
  if (!file.open (QIODevice::ReadOnly)) qFatal ("cannot open %s", qPrintable (path));
  QByteArray const bytes = file.readAll ();
  qsizetype const data = bytes.indexOf ("data");
  if (!bytes.startsWith ("RIFF") || data < 0) qFatal ("not a WAV file: %s", qPrintable (path));
  auto const* pcm = reinterpret_cast<uchar const*> (bytes.constData ()) + data + 8;
  qsizetype const available = (bytes.size () - data - 8) / 2;
  QVector<short> audio (std::clamp<qsizetype> (available, least, most), 0);
  for (qsizetype i = 0; i < std::min (available, audio.size ()); ++i)
    audio[i] = qFromLittleEndian<qint16> (pcm + 2 * i);
  return audio;
}
void readStations (QString const& path)
{
  std::vector<decodium::ftx::BookStation> stations;
  std::ifstream file {path.toStdString ()};
  for (std::string line; std::getline (file, line);)
    {
      decodium::ftx::BookStation station {{}, {}, 0.f};
      if (std::istringstream (line) >> station.call >> station.grid >> station.odds) stations.push_back (station);
    }
  decodium::ftx::replace_stations (stations);
  std::fprintf (stderr, "%zu stations\n", stations.size ());
}

// Final decode at the end of the slot, then the second search with the time that
// is left before the early decode of the next one (DecodiumBridgeFt4Early).
int runFt4 (QCoreApplication& app, QStringList const& files, int threads, int depth, bool again, int start, bool patient, double slow)
{
  ftx_ft4_set_sync_candidates_c (1);   // DecodiumBridge::applyLowCpuRuntimeProfile
  decodium::ft4::FT4DecodeWorker worker;
  QString name;
  int pass = 0, counts[2] {};
  QRegularExpression const format {QStringLiteral (R"(^(\d{6}) *(-?\d+) +(-?\d+\.\d) +(\d+) +(\S) +(.*)$)")};
  QObject::connect (&worker, &decodium::ft4::FT4DecodeWorker::decodeReady, &app, [&] (quint64, QStringList const& rows) {
    for (QString const& row : rows)
      {
        auto const m = format.match (row);
        if (!m.hasMatch ()) qFatal ("unexpected row: %s", qPrintable (row));
        QString text = m.captured (6);
        static QRegularExpression const type {QStringLiteral (R"( a(\d)$)")};
        QString const ap = type.match (text).captured (1);
        text = text.left (37).remove (QLatin1Char {'?'}).simplified ();
        ++counts[pass];
        std::printf ("%s %d %s %s %s %s 0 %s\n", qPrintable (name), pass, qPrintable (m.captured (2)), qPrintable (m.captured (3)),
                     qPrintable (m.captured (4)), ap.isEmpty () ? "0" : qPrintable (ap), qPrintable (text));
      }
  });
  quint64 serial = 0;
  double sums[2] {};
  for (QString const& path : files)
    {
      name = QFileInfo (path).completeBaseName ();
      decodium::ft4::DecodeRequest request;
      request.audio = readWav (path, kFt4Samples, kFt4Slot);
      request.nutc = name.right (6).toInt ();
      request.nfqso = 1500;
      request.nfa = 200;
      request.nfb = 4000;
      request.ndepth = depth;
      request.threadCount = threads;
      request.mycall = "IU8LMC";
      request.hiscall = "";
      auto const run = [&] (int which, int limit) {
        pass = which;
        request.serial = ++serial;
        request.secondSearchMs = int (limit / slow);
        worker.markLatestDecodeSerial (serial);
        QElapsedTimer timer;
        timer.start ();
        worker.decode (request);
        app.processEvents ();
        sums[which] += double (timer.elapsed ()) * slow;
        return int (double (timer.elapsed ()) * slow);
      };
      int const clock = start + run (0, 0) + 30;
      if (int const budget = patient ? 3600000 : std::min (5950 - clock, 3500); again && budget >= 500)
        {
          request.audio.clear ();
          request.ndepth = std::min (depth, 3);
          run (1, budget);
        }
      std::fflush (stdout);
    }
  double const n = std::max (1., double (files.size ()));
  std::printf ("# periods %d ordinary %d added %d ms %.0f + %.0f\n", int (files.size ()), counts[0], counts[1], sums[0] / n, sums[1] / n);
  decodium::ft4::shutdownHashSeedWorker ();
  return 0;
}
}

int main (int argc, char** argv)
{
  if (argc == 3 && std::strcmp (argv[1], "--ft8-prime-retry") == 0)
    return decodium::prime8::isolatedMain (argc, argv);

  QCoreApplication app (argc, argv);
  QStandardPaths::setTestModeEnabled (true);
  bool harvest = true, ft4 = false, again = true, patient = false;
  int threads = 21, depth = 3, start = 300;
  double slow = 1.;
  QStringList files;
  QStringList const args = app.arguments ();
  for (int i = 1; i < args.size (); ++i)
    {
      if (args[i] == QLatin1String ("--harvest") && i + 1 < args.size ()) harvest = args[++i].toInt () != 0;
      else if (args[i] == QLatin1String ("--threads") && i + 1 < args.size ()) threads = args[++i].toInt ();
      else if (args[i] == QLatin1String ("--ft4")) ft4 = true;
      else if (args[i] == QLatin1String ("--patient")) patient = true;
      else if (args[i] == QLatin1String ("--again") && i + 1 < args.size ()) again = args[++i].toInt () != 0;
      else if (args[i] == QLatin1String ("--depth") && i + 1 < args.size ()) depth = args[++i].toInt ();
      else if (args[i] == QLatin1String ("--start") && i + 1 < args.size ()) start = args[++i].toInt ();
      else if (args[i] == QLatin1String ("--slow") && i + 1 < args.size ()) slow = std::max (1., args[++i].toDouble ());
      else if (args[i] == QLatin1String ("--stations") && i + 1 < args.size ()) readStations (args[++i]);
      else files << args[i];
    }
  if (ft4) return runFt4 (app, files, threads, depth, again, start, patient, slow);

  decodium::ft8::FT8DecodeWorker worker;
  QString utc;
  char stage = 'F';
  auto const print = [] (QString const& when, char pass, int snr, float dt, int hz, int ap, float quality, QString const& text) {
    std::printf ("%s %c %d %.1f %d %d %.2f %s\n", qPrintable (when), pass, snr, double (dt), hz, ap, double (quality),
                 qPrintable (text.simplified ()));
  };
  QObject::connect (&worker, &decodium::ft8::FT8DecodeWorker::decodedEntriesReady, &app,
                    [&] (quint64, QVector<decodium::ft8::DecodedEntry> const& entries) {
    for (auto const& entry : entries)
      print (utc, stage, entry.snr, entry.dt, entry.audioFrequency, entry.apType, entry.quality, entry.message);
  });
  QObject::connect (&worker, &decodium::ft8::FT8DecodeWorker::primeLateRecovery, &app,
                    [&] (QString const& when, QString const& text, int snr, float dt, int hz, float quality, qint64) {
    print (when, 'P', snr, dt, hz, 0, quality, text);
  });

  QElapsedTimer passTimer;
  QMutex earlyMutex;
  QObject::connect (&worker, &decodium::ft8::FT8DecodeWorker::earlyRow, &app, [&] (quint64, QString const& row) {
    QMutexLocker const lock {&earlyMutex};
    std::fprintf (stderr, "%s %c EARLY %lld %s\n", qPrintable (utc), stage, passTimer.elapsed (), qPrintable (row));
  }, Qt::DirectConnection);

  quint64 serial = 0;
  for (QString const& path : files)
    {
      utc = QFileInfo (path).completeBaseName ().right (6);
      int const nutc = utc.toInt ();
      qint64 const slot = 20000LL * 5760 + (nutc / 10000) * 240 + (nutc / 100 % 100) * 4 + nutc % 100 / 15;
      decodium::ft8::DecodeRequest request;
      request.audio = readWav (path);
      request.nutc = nutc;
      request.nfqso = request.nftx = 1500;
      request.nfa = 200;
      request.nfb = 4000;
      request.threadCount = threads;
      request.lmultift8 = 1;
      request.napwid = 5;
      request.apMyCallEnabled = false;
      request.mycall = "IU8LMC";
      request.hisgrid = request.hiscall = "";
      request.primeDialHz = 14074000;
      request.primeSlot = slot;
      auto const run = [&] (char pass, int limit) {
        stage = pass;
        request.serial = ++serial;
        request.maxDecodeMs = int (limit / slow);
        worker.markLatestDecodeSerial (serial);
        QElapsedTimer timer;
        timer.start ();
        passTimer.start ();
        worker.decode (request);
        int const ms = int (double (timer.elapsed ()) * slow);
        app.processEvents ();
        return ms;
      };
      // The three passes of DecodiumBridgeFeedDecoder and DecodiumBridgeFt8Ready
      // with a station that is only listening. The clock starts when the slot ends.
      int clock = 300;
      request.ndepth = 2;
      int const fast = run ('F', 3500);
      clock += fast + 30;
      request.ndepth = 4;
      request.lft8apon = 1;
      request.supplemental = true;
      int const deep = run ('D', std::min (6500, 6800 - 250 - clock));
      clock += deep + 30;
      int late = 0;
      bool const subpass = harvest && 15000 - clock - 1500 >= 4000;
      int const cap = subpass ? std::min (15000 - clock - 1500, 6500) : again ? std::min (10800 - clock, 4000) : 0;
      if (cap >= 1200)
        {
          request.subpass = subpass;
          request.secondSearch = again;
          late = run ('H', cap);
          clock += late;
        }
      std::printf ("%s ms %d %d %d\n", qPrintable (utc), fast, deep, late);
      std::fflush (stdout);
    }
  for (int i = 0; i < 30; ++i)
    {
      app.processEvents ();
      QThread::msleep (100);
    }
  decodium::ft8::shutdownHashSeedWorker ();
  return 0;
}
