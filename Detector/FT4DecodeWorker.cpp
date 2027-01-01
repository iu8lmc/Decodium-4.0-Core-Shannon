#include "Detector/Ft4DecodeCancellation.hpp"
// -*- Mode: C++ -*-
#include "Detector/FT4DecodeWorker.hpp"
#include "QtWorkerThread.hpp"
#include "PrimeShortSync.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSet>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>

#include "Logger.hpp"
#include "Detector/HashSeedOwnDirs.hpp"
#include "Detector/HashSeedNewestFirst.hpp"
#include "commons.h"
#include "Detector/DecodeMetricLogging.hpp"
#include "Detector/FtxFrequencyRecovery.hpp"
#include "Detector/FtxSlotClock.hpp"
#include "Detector/FtxResidualSearch.hpp"
#include "Detector/FtxStationBook.hpp"
#include "Detector/FortranRuntimeGuard.hpp"
#ifdef _OPENMP
#include <omp.h>
#endif
extern "C"
{
  void ftx_ft4_forget_band_c ();
  void legacy_pack77_save_hash_call_c (char const c13[13], int* n10, int* n12, int* n22);
  void ftx_ft8_stage4_seed_hash_call_c (char const* call);
  void ftx_ft4_set_recovery_budget_c (int milliseconds);
  void ftx_ft4_set_slot_ms_c (long long milliseconds);
  void ftx_ft4_set_window_start_c (float seconds);
  int ftx_ft2_message77_to_itone_c (signed char const* message77, int* itone);  // the FT4 frame is the same
  void ftx_subtract_ft4_c (float* dd, int const* itone, float f0, float dt);
  void ftx_ft4_decode_c (short const* iwave, int* nqsoprogress, int* nfqso, int* nfa, int* nfb,
                         int* ndepth, int* lapcqonly, int* ncontest,
                         char const* mycall, char const* hiscall,
                         float syncs[], int snrs[], float dts[], float freqs[],
                         int naps[], float quals[], signed char bits77[],
                         char decodeds[], int* nout,
                         fortran_charlen_t, fortran_charlen_t,
                         fortran_charlen_t);
}

namespace
{
  std::atomic_bool g_hashSeedShutdownRequested {false};
  std::atomic_bool g_hashSeedWorkEnabled {true};
  std::atomic<quint64> g_hashSeedGeneration {0};
  thread_local bool g_isHashSeedWorker = false;
  thread_local quint64 g_hashSeedWorkerGeneration = 0;

  constexpr int kFt4SampleCount {72576};      // what the decoder reads: 6 s
  constexpr int kFt4SlotSamples {90000};
  constexpr int kFt4MaxLines {100};
  constexpr int kBitsPerMessage {77};
  constexpr int kDecodedChars {37};
  constexpr int kFt4Tones {103};
  constexpr int kFt4StableDspStage {4};
  constexpr qint64 kFt4HashSeedTailBytes {8 * 1024 * 1024};
  constexpr qint64 kFt4HashSeedRefreshTailBytes {512 * 1024};
  constexpr int kFt4HashSeedMaxCalls {4096};
  constexpr qint64 kFt4HashSeedInitialSoftBudgetMs {750};
  constexpr qint64 kFt4HashSeedRefreshSoftBudgetMs {160};
  constexpr qint64 kFt4HashSeedRefreshIntervalMs {60000};
  constexpr int kFt4HashSeedRefreshMaxFiles {6};
  constexpr int kFt4HashSeedPriorityMonths {2};
  constexpr int kFt4HashSeedCacheVersion {1};
  constexpr qint64 kFt4HashSeedCacheMaxBytes {1024 * 1024};
  constexpr int kFt4HashSeedApplyBatchCalls {64};
  constexpr qint64 kFt4HashSeedApplyBudgetMs {25};
  char constexpr kFt4DspStageEnv[] {"DECODIUM_FT4_CPP_DSP_STAGE"};
  [[maybe_unused]] constexpr int kMaxDecodeThreads {24};

  // Removes a signal from the whole slot: the 6 s that the routine works on go where the signal is.
  void subtract_from_slot (float* audio, int const* tones, float hz, float start)
  {
    int const from = std::clamp (static_cast<int> ((start - .5f) * 12000.f), 0, kFt4SlotSamples - kFt4SampleCount);
    ftx_subtract_ft4_c (audio + from, tones, hz, start - from / 12000.f);
  }

  void apply_decode_thread_limit (int threads)
  {
#ifdef _OPENMP
    omp_set_dynamic (0);
    omp_set_num_threads (std::max (1, std::min (threads, kMaxDecodeThreads)));
#else
    (void) threads;
#endif
  }

  int active_decode_thread_limit ()
  {
#ifdef _OPENMP
    return omp_get_max_threads ();
#else
    return 1;
#endif
  }

  QString current_thread_id_hex ()
  {
    return QString::number (reinterpret_cast<quintptr> (QThread::currentThreadId ()), 16);
  }

  QString format_decode_utc (int nutc)
  {
    // 0 is the slot that begins at midnight.
    if (nutc < 0)
      {
        return QString {};
      }
    return QString::number (nutc).rightJustified (6, QLatin1Char {'0'});
  }

  QByteArray to_fortran_field (QByteArray value, int width)
  {
    value = value.left (width);
    if (value.size () < width)
      {
        value.append (QByteArray (width - value.size (), ' '));
      }
    return value;
  }

  QString decode_fallback (char const* decodeds, int index)
  {
    QByteArray fallback {decodeds + index * kDecodedChars, kDecodedChars};
    int end = fallback.size ();
    while (end > 0 && (fallback.at (end - 1) == ' ' || fallback.at (end - 1) == '\0'))
      {
        --end;
      }
    QString decoded = QString::fromLatin1 (fallback.constData (), end);
    if (decoded.size () < kDecodedChars)
      {
        decoded = decoded.leftJustified (kDecodedChars, QLatin1Char {' '});
      }
    return decoded.left (kDecodedChars);
  }

  bool plausible_hash_seed_token (QString const& token)
  {
    if (token.size () < 3 || token.size () > 13)
      {
        return false;
      }
    static QSet<QString> const skipTokens {
      QStringLiteral ("CQ"), QStringLiteral ("DE"), QStringLiteral ("DX"),
      QStringLiteral ("QRZ"), QStringLiteral ("RRR"), QStringLiteral ("RR73"),
      QStringLiteral ("FT8"), QStringLiteral ("FT4"), QStringLiteral ("FT2"),
      QStringLiteral ("JT9"), QStringLiteral ("JT65"), QStringLiteral ("Q65"),
      QStringLiteral ("WSPR"), QStringLiteral ("FST4")
    };
    if (skipTokens.contains (token))
      {
        return false;
      }

    static QRegularExpression const reportRx {
      QStringLiteral (R"(^(?:R)?[+-]?\d{1,2}$)")
    };
    static QRegularExpression const modeSuffixRx {QStringLiteral (R"(^A\d+$)")};
    static QRegularExpression const gridRx {
      QStringLiteral (R"(^[A-R]{2}\d{2}(?:[A-X]{2})?$)")
    };
    if (reportRx.match (token).hasMatch ()
        || modeSuffixRx.match (token).hasMatch ()
        || gridRx.match (token).hasMatch ())
      {
        return false;
      }

    bool hasLetter = false;
    bool hasDigit = false;
    for (QChar const ch : token)
      {
        if (ch >= QLatin1Char ('A') && ch <= QLatin1Char ('Z'))
          {
            hasLetter = true;
          }
        else if (ch >= QLatin1Char ('0') && ch <= QLatin1Char ('9'))
          {
            hasDigit = true;
          }
        else if (ch != QLatin1Char ('/'))
          {
            return false;
          }
      }
    return hasLetter && hasDigit;
  }

  bool hash_seed_shutdown_requested ()
  {
    return g_hashSeedShutdownRequested.load (std::memory_order_acquire)
           || QCoreApplication::closingDown ()
           || (g_isHashSeedWorker
               && g_hashSeedWorkerGeneration != g_hashSeedGeneration.load (std::memory_order_acquire));
  }

  struct HashSeedCallAccumulator
  {
    std::deque<QString> calls;

    std::size_t size () const
    {
      return calls.size ();
    }

    QStringList to_list () const
    {
      QSet<QString> seen;
      QStringList result;
      result.reserve (std::min (static_cast<int> (calls.size ()), kFt4HashSeedMaxCalls));
      for (auto it = calls.rbegin (); it != calls.rend ()
           && result.size () < kFt4HashSeedMaxCalls; ++it)
        {
          if (!seen.contains (*it))
            {
              seen.insert (*it);
              result.append (*it);
            }
        }
      std::reverse (result.begin (), result.end ());
      return result;
    }
  };

  void remember_hash_seed_call (HashSeedCallAccumulator& accumulator, QString call)
  {
    call = call.trimmed ().toUpper ();
    if (call.startsWith (QLatin1Char ('<')) && call.endsWith (QLatin1Char ('>')))
      {
        call = call.mid (1, call.size () - 2);
      }
    if (!plausible_hash_seed_token (call))
      {
        return;
      }
    accumulator.calls.push_back (call);
    while (static_cast<int> (accumulator.calls.size ()) > kFt4HashSeedMaxCalls * 4)
      {
        accumulator.calls.pop_front ();
      }
  }

  // Per nominativi gia' passati da remember_hash_seed_call.
  void append_checked_hash_seed_calls (HashSeedCallAccumulator& accumulator,
                                       HashSeedCallAccumulator const& checked)
  {
    for (QString const& call : checked.calls)
      {
        accumulator.calls.push_back (call);
      }
    while (static_cast<int> (accumulator.calls.size ()) > kFt4HashSeedMaxCalls * 4)
      {
        accumulator.calls.pop_front ();
      }
  }

  bool collect_hash_seed_calls_from_tail (QString const& path,
                                          HashSeedCallAccumulator& accumulator,
                                          qint64 tailBytes = kFt4HashSeedTailBytes)
  {
    if (hash_seed_shutdown_requested ())
      {
        return false;
      }
    QFile file {path};
    if (!file.open (QIODevice::ReadOnly | QIODevice::Text))
      {
        return false;
      }
    if (tailBytes > 0 && file.size () > tailBytes)
      {
        file.seek (file.size () - tailBytes);
        file.readLine ();
      }
    QByteArray const data = file.readAll ().toUpper ();
    QString const text = QString::fromLatin1 (data.constData (), data.size ());
    const bool traceLifecycle = qEnvironmentVariableIntValue ("DECODIUM_HASH_LIFECYCLE_DIAGNOSTICS") > 0;
    QElapsedTimer scanTimer;
    int scannedTokens = 0;
    if (traceLifecycle)
      {
        scanTimer.start ();
        qInfo ().noquote () << "[HASHLIFE] mode=FT4 scan_begin bytes=" << data.size ();
      }
    static std::atomic_bool labSwitchRequested {false};
    if (QStandardPaths::isTestModeEnabled () && data.size () >= 8 * 1024 * 1024
        && qEnvironmentVariableIntValue ("DECODIUM_LAB_SWITCH_DURING_FT4_HASH") > 0
        && !labSwitchRequested.exchange (true))
      {
        if (auto* app = QCoreApplication::instance ())
          QMetaObject::invokeMethod (app, [app] {
            QObject* bridge = app->property ("decodiumHashLabBridge").value<QObject*> ();
            if (!bridge) return;
            qInfo ().noquote () << "[HASHLIFE] lab_switch_begin FT4->FT8";
            bool const changed = bridge->setProperty ("mode", QStringLiteral ("FT8"));
            qInfo ().noquote () << "[HASHLIFE] lab_switch_end ok=" << int (changed)
                                << "mode=" << bridge->property ("mode").toString ();
            QTimer::singleShot (6000, bridge, [bridge] {
              bool const restored = bridge->setProperty ("mode", QStringLiteral ("FT4"));
              qInfo ().noquote () << "[HASHLIFE] lab_restore_end ok=" << int (restored)
                                  << "mode=" << bridge->property ("mode").toString ();
            });
          }, Qt::QueuedConnection);
      }
    auto const scanTrace = qScopeGuard ([&] {
      if (traceLifecycle)
        qInfo ().noquote () << "[HASHLIFE] mode=FT4 scan_end cancelled="
                            << int (hash_seed_shutdown_requested ())
                            << "tokens=" << scannedTokens << "elapsed_ms=" << scanTimer.elapsed ();
    });
    static QRegularExpression const tokenRx {
      QStringLiteral (R"((?:<[A-Z0-9/]{3,13}>|[A-Z0-9/]{3,13}))")
    };
    auto it = tokenRx.globalMatch (text);
    while (it.hasNext ())
      {
        if ((++scannedTokens & 0x3ff) == 0 && hash_seed_shutdown_requested ())
          {
            return false;
          }
        remember_hash_seed_call (accumulator, it.next ().captured (0));
      }
    return true;
  }

  QStringList hash_seed_monthly_all_files ()
  {
    QStringList names;
    QDate const currentMonth = QDate::currentDate ();
    for (int i = kFt4HashSeedPriorityMonths - 1; i >= 0; --i)
      {
        QDate const month = currentMonth.addMonths (-i);
        names.append (month.toString (QStringLiteral ("yyyyMM"))
                      + QStringLiteral ("_ALL.TXT"));
      }
    return names;
  }

  QString hash_seed_source_label (QString const& path)
  {
    QFileInfo const info {path};
    QFileInfo const dirInfo {info.absolutePath ()};
    return dirInfo.fileName () + QLatin1Char ('/')
           + info.fileName () + QStringLiteral (":")
           + QString::number (info.size ());
  }

  QStringList local_hash_seed_paths ()
  {
    QStringList paths;
    QSet<QString> seen;
    auto addPath = [&paths, &seen] (QString const& path, bool priority = false) {
      QString const clean = QDir::cleanPath (path);
      if (clean.isEmpty ())
        {
          return;
        }
      if (seen.contains (clean))
        {
          if (priority)
            {
              paths.removeAll (clean);
              paths.append (clean);
            }
          return;
        }
      seen.insert (clean);
      paths.append (clean);
    };

    auto addLogDir = [&addPath] (QString const& path, bool priority = false) {
      QDir const dir {path};
      if (!dir.exists ())
        {
          return;
        }
      static QStringList const filters {
        QStringLiteral ("CALL3.TXT"),
        QStringLiteral ("ALL.TXT"),
        QStringLiteral ("all.txt"),
        QStringLiteral ("*_ALL.TXT")
      };
      for (QString const& name : dir.entryList (filters, QDir::Files, QDir::Name))
        {
          addPath (dir.filePath (name), priority);
        }
    };

    auto addMonthlyAllTxt = [&addPath] (QString const& path, bool priority) {
      QDir const dir {path};
      if (!dir.exists ())
        {
          return;
        }
      for (QString const& name : hash_seed_monthly_all_files ())
        {
          addPath (dir.filePath (name), priority);
        }
    };

    addLogDir (QStandardPaths::writableLocation (QStandardPaths::AppDataLocation));
    // Cartelle dati di questa istanza: su Windows il log vivo del backend
    // embedded sta qui e non sotto IU8LMC/Decodium (vedi HashSeedOwnDirs.hpp).
    for (QString const& ownDir : decodium::hash_seed::own_data_dirs ())
      {
        addLogDir (ownDir);
        addLogDir (QDir {ownDir}.filePath (QStringLiteral ("embedded-ft2")), true);
      }

    QStringList dataRoots;
    auto addDataRoot = [&dataRoots] (QString const& root) {
      QString const clean = QDir::cleanPath (root);
      if (!clean.isEmpty () && !dataRoots.contains (clean))
        {
          dataRoots.append (clean);
        }
    };
    addDataRoot (QStandardPaths::writableLocation (QStandardPaths::GenericDataLocation));
    addDataRoot (QDir {QDir::homePath ()}.filePath (QStringLiteral ("Library/Application Support")));

    for (QString const& root : dataRoots)
      {
        QDir const dir {root};
        addLogDir (dir.filePath (QStringLiteral ("IU8LMC/Decodium")));
        addLogDir (dir.filePath (QStringLiteral ("IU8LMC/Decodium/embedded-ft2")));
        addLogDir (dir.filePath (QStringLiteral ("WSJT-X")));
        addLogDir (dir.filePath (QStringLiteral ("JTDX")));
        addLogDir (dir.filePath (QStringLiteral ("IU8LMC/Decodium/embedded-ft2")), true);
        addMonthlyAllTxt (dir.filePath (QStringLiteral ("WSJT-X")), true);
        addMonthlyAllTxt (dir.filePath (QStringLiteral ("JTDX")), true);
      }
    return paths;
  }

  struct HashSeedCacheData
  {
    QStringList calls;
    QStringList sourcePaths;
    int staleSources {0};
    bool valid {false};
  };

  std::mutex& hash_seed_cache_file_mutex ()
  {
    static std::mutex mutex;
    return mutex;
  }

  QString hash_seed_cache_path ()
  {
    QString root = QStandardPaths::writableLocation (QStandardPaths::CacheLocation);
    if (root.isEmpty ())
      {
        root = QStandardPaths::writableLocation (QStandardPaths::TempLocation);
      }
    QDir dir {root};
    if (!dir.exists () && !dir.mkpath (QStringLiteral (".")))
      {
        return QString {};
      }
    return dir.filePath (QStringLiteral ("ft4_hash_seed_cache_v1.json"));
  }

  HashSeedCacheData load_hash_seed_cache_unlocked ()
  {
    HashSeedCacheData cache;
    QString const path = hash_seed_cache_path ();
    QFile file {path};
    if (path.isEmpty () || !file.open (QIODevice::ReadOnly)
        || file.size () <= 0 || file.size () > kFt4HashSeedCacheMaxBytes)
      {
        return cache;
      }

    QJsonParseError parseError;
    QJsonDocument const document = QJsonDocument::fromJson (file.readAll (), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject ())
      {
        return cache;
      }
    QJsonObject const root = document.object ();
    if (root.value (QStringLiteral ("version")).toInt () != kFt4HashSeedCacheVersion)
      {
        return cache;
      }

    QSet<QString> seenCalls;
    for (QJsonValue const& value : root.value (QStringLiteral ("calls")).toArray ())
      {
        QString const call = value.toString ().trimmed ().toUpper ();
        if (!plausible_hash_seed_token (call) || seenCalls.contains (call))
          {
            continue;
          }
        seenCalls.insert (call);
        cache.calls.append (call);
        if (cache.calls.size () >= kFt4HashSeedMaxCalls)
          {
            break;
          }
      }
    if (cache.calls.isEmpty ())
      {
        return cache;
      }

    QSet<QString> seenSources;
    for (QJsonValue const& value : root.value (QStringLiteral ("sources")).toArray ())
      {
        QJsonObject const source = value.toObject ();
        QString const sourcePath = QDir::cleanPath (
            source.value (QStringLiteral ("path")).toString ());
        if (sourcePath.isEmpty () || seenSources.contains (sourcePath))
          {
            continue;
          }
        seenSources.insert (sourcePath);
        cache.sourcePaths.append (sourcePath);

        bool sizeOk = false;
        bool mtimeOk = false;
        qint64 const cachedSize = source.value (QStringLiteral ("size")).toString ()
                                      .toLongLong (&sizeOk);
        qint64 const cachedMtime = source.value (QStringLiteral ("mtimeMs")).toString ()
                                       .toLongLong (&mtimeOk);
        QFileInfo const info {sourcePath};
        if (!info.exists () || !info.isFile () || !sizeOk || !mtimeOk
            || info.size () != cachedSize
            || info.lastModified ().toMSecsSinceEpoch () != cachedMtime)
          {
            ++cache.staleSources;
          }
      }
    cache.valid = true;
    return cache;
  }

  HashSeedCacheData load_hash_seed_cache ()
  {
    std::lock_guard<std::mutex> lock {hash_seed_cache_file_mutex ()};
    return load_hash_seed_cache_unlocked ();
  }

  bool write_hash_seed_cache_unlocked (QStringList const& calls,
                                       QStringList const& sourcePaths)
  {
    QString const path = hash_seed_cache_path ();
    if (path.isEmpty () || calls.isEmpty ())
      {
        return false;
      }

    QJsonArray callArray;
    for (QString const& call : calls)
      {
        callArray.append (call);
      }

    QJsonArray sourceArray;
    QSet<QString> seenSources;
    for (QString const& sourcePath : sourcePaths)
      {
        QString const clean = QDir::cleanPath (sourcePath);
        if (clean.isEmpty () || seenSources.contains (clean))
          {
            continue;
          }
        seenSources.insert (clean);
        QFileInfo const info {clean};
        QJsonObject source;
        source.insert (QStringLiteral ("path"), clean);
        source.insert (QStringLiteral ("size"), QString::number (info.exists () ? info.size () : -1));
        source.insert (QStringLiteral ("mtimeMs"),
                       QString::number (info.exists ()
                                          ? info.lastModified ().toMSecsSinceEpoch ()
                                          : -1));
        sourceArray.append (source);
      }

    QJsonObject root;
    root.insert (QStringLiteral ("version"), kFt4HashSeedCacheVersion);
    root.insert (QStringLiteral ("generatedMs"),
                 QString::number (QDateTime::currentMSecsSinceEpoch ()));
    root.insert (QStringLiteral ("calls"), callArray);
    root.insert (QStringLiteral ("sources"), sourceArray);

    QSaveFile file {path};
    if (!file.open (QIODevice::WriteOnly))
      {
        return false;
      }
    QByteArray const bytes = QJsonDocument {root}.toJson (QJsonDocument::Compact);
    return file.write (bytes) == bytes.size () && file.commit ();
  }

  void merge_into_hash_seed_cache (QStringList const& calls,
                                   QStringList const& sourcePaths)
  {
    if (calls.isEmpty ())
      {
        return;
      }
    std::lock_guard<std::mutex> lock {hash_seed_cache_file_mutex ()};
    HashSeedCacheData const existing = load_hash_seed_cache_unlocked ();
    HashSeedCallAccumulator accumulator;
    for (QString const& call : existing.calls)
      {
        remember_hash_seed_call (accumulator, call);
      }
    for (QString const& call : calls)
      {
        remember_hash_seed_call (accumulator, call);
      }
    QStringList mergedSources = existing.sourcePaths;
    bool newSource = false;
    for (QString const& sourcePath : sourcePaths)
      {
        if (!mergedSources.contains (sourcePath))
          {
            mergedSources.append (sourcePath);
            newSource = true;
          }
      }
    QStringList const mergedCalls = accumulator.to_list ();
    if (existing.valid && !newSource && mergedCalls == existing.calls)
      {
        // Niente di nuovo: riscrivere aggiornerebbe solo dimensione e data dei
        // log, che servono soltanto a contare quelli cambiati all'avvio.
        return;
      }
    write_hash_seed_cache_unlocked (mergedCalls, mergedSources);
  }

  int hash_seed_refresh_priority (QString const& path)
  {
    QFileInfo const info {path};
    QString const cleanPath = QDir::cleanPath (path).toUpper ();
    QString const name = info.fileName ().toUpper ();
    int priority = 0;

    if (name == QStringLiteral ("CALL3.TXT"))
      {
        priority += 10;
      }
    if (name == QStringLiteral ("ALL.TXT") || name.endsWith (QStringLiteral ("_ALL.TXT")))
      {
        priority += 20;
      }

    if (cleanPath.contains (QStringLiteral ("/IU8LMC/DECODIUM/EMBEDDED-FT2/"))
        || decodium::hash_seed::path_in_own_data_dir (cleanPath, true))
      {
        priority += 20;
        if (name == QStringLiteral ("ALL.TXT"))
          {
            // Come in FT8: il log vivo di Decodium porta i nominativi sentiti in
            // questa sessione. Senza questi punti, con i log mensili di JTDX o
            // WSJT-X nella cartella, non entrava mai fra i file del refresh.
            priority += 80;
          }
      }
    else if (cleanPath.contains (QStringLiteral ("/IU8LMC/DECODIUM/"))
             || decodium::hash_seed::path_in_own_data_dir (cleanPath, false))
      {
        priority += 10;
        if (name == QStringLiteral ("ALL.TXT"))
          {
            priority += 70;
          }
      }
    if (cleanPath.contains (QStringLiteral ("/WSJT-X/")))
      {
        priority += 30;
      }
    if (cleanPath.contains (QStringLiteral ("/JTDX/")))
      {
        priority += 40;
      }

    QStringList const monthly = hash_seed_monthly_all_files ();
    if (!monthly.isEmpty () && name == monthly.constLast ().toUpper ())
      {
        priority += 50;
      }
    else
      {
        for (QString const& monthlyName : monthly)
          {
            if (name == monthlyName.toUpper ())
              {
                priority += 30;
                break;
              }
          }
      }

    return priority;
  }

  QStringList local_hash_seed_refresh_paths ()
  {
    struct Candidate
    {
      QString path;
      int priority {};
      QDateTime modified;
    };

    QList<Candidate> candidates;
    for (QString const& path : local_hash_seed_paths ())
      {
        QFileInfo const info {path};
        if (!info.exists () || !info.isFile ())
          {
            continue;
          }
        candidates.append ({path, hash_seed_refresh_priority (path), info.lastModified ()});
      }

    std::sort (candidates.begin (), candidates.end (), [] (Candidate const& lhs,
                                                            Candidate const& rhs) {
      if (lhs.priority != rhs.priority)
        {
          return lhs.priority > rhs.priority;
        }
      if (lhs.modified != rhs.modified)
        {
          return lhs.modified > rhs.modified;
        }
      return lhs.path < rhs.path;
    });

    if (candidates.size () > kFt4HashSeedRefreshMaxFiles)
      {
        candidates.erase (candidates.begin () + kFt4HashSeedRefreshMaxFiles, candidates.end ());
      }

    std::sort (candidates.begin (), candidates.end (), [] (Candidate const& lhs,
                                                            Candidate const& rhs) {
      if (lhs.priority != rhs.priority)
        {
          return lhs.priority < rhs.priority;
        }
      if (lhs.modified != rhs.modified)
        {
          return lhs.modified < rhs.modified;
        }
      return lhs.path < rhs.path;
    });

    QStringList paths;
    paths.reserve (candidates.size ());
    for (Candidate const& candidate : candidates)
      {
        paths.append (candidate.path);
      }
    return paths;
  }

  struct HashSeedSnapshot
  {
    QStringList calls;
    QStringList sources;
    QStringList sourcePaths;
    int filesRead {0};
    int staleSources {0};
    qint64 elapsedMs {0};
    bool cacheHit {false};
  };

  HashSeedSnapshot collect_initial_hash_seed_snapshot ()
  {
    QElapsedTimer timer;
    timer.start ();
    HashSeedSnapshot snapshot;
    HashSeedCacheData const cache = load_hash_seed_cache ();
    if (cache.valid)
      {
        snapshot.calls = cache.calls;
        snapshot.sourcePaths = cache.sourcePaths;
        snapshot.staleSources = cache.staleSources;
        snapshot.cacheHit = true;
        snapshot.sources.append (QStringLiteral ("cache/")
                                 + QFileInfo {hash_seed_cache_path ()}.fileName ());
        snapshot.elapsedMs = timer.elapsed ();
        return snapshot;
      }

    HashSeedCallAccumulator accumulator;
    for (QString const& path : local_hash_seed_paths ())
      {
        if (hash_seed_shutdown_requested ())
          {
            break;
          }
        if (collect_hash_seed_calls_from_tail (path, accumulator))
          {
            ++snapshot.filesRead;
            snapshot.sources.append (hash_seed_source_label (path));
            snapshot.sourcePaths.append (path);
          }
        if (timer.elapsed () >= kFt4HashSeedInitialSoftBudgetMs)
          {
            break;
          }
      }
    snapshot.calls = accumulator.to_list ();
    if (!hash_seed_shutdown_requested ())
      merge_into_hash_seed_cache (snapshot.calls, snapshot.sourcePaths);
    snapshot.elapsedMs = timer.elapsed ();
    return snapshot;
  }

  HashSeedSnapshot collect_hash_seed_refresh_snapshot ()
  {
    QElapsedTimer timer;
    timer.start ();
    HashSeedSnapshot snapshot;
    // I file arrivano dal meno al piu' importante e la fila tiene solo gli
    // ultimi nominativi: si legge dal piu' importante e ci si ferma quando la
    // fila e' piena (vedi HashSeedNewestFirst.hpp).
    QStringList const paths = local_hash_seed_refresh_paths ();
    std::vector<HashSeedCallAccumulator> perFile;
    std::vector<int> const readIndices = decodium::hash_seed::read_newest_first (
        static_cast<int> (paths.size ()),
        static_cast<std::size_t> (kFt4HashSeedMaxCalls) * 4, perFile,
        [&paths] (int index, HashSeedCallAccumulator& tokens) {
          return collect_hash_seed_calls_from_tail (paths.at (index), tokens,
                                                    kFt4HashSeedRefreshTailBytes);
        },
        [&timer] (int filesRead) {
          return hash_seed_shutdown_requested ()
                 || filesRead >= kFt4HashSeedRefreshMaxFiles
                 || timer.elapsed () >= kFt4HashSeedRefreshSoftBudgetMs;
        });
    HashSeedCallAccumulator accumulator;
    for (int const index : readIndices)
      {
        QString const& path = paths.at (index);
        ++snapshot.filesRead;
        snapshot.sources.append (hash_seed_source_label (path));
        snapshot.sourcePaths.append (path);
        append_checked_hash_seed_calls (accumulator, perFile[static_cast<std::size_t> (index)]);
      }
    snapshot.calls = accumulator.to_list ();
    if (!hash_seed_shutdown_requested ())
      merge_into_hash_seed_cache (snapshot.calls, snapshot.sourcePaths);
    snapshot.elapsedMs = timer.elapsed ();
    return snapshot;
  }

  struct HashSeedAsyncState
  {
    std::mutex mutex;
    std::condition_variable workAvailable;
    bool workerStarted {false};
    bool shutdownRequested {false};
    decodium::QtWorkerThread worker;
    bool initialStarted {false};
    bool initialRequested {false};
    bool initialReady {false};
    bool initialApplied {false};
    HashSeedSnapshot initialCompleted;
    qint64 lastRefreshStartMs {0};
    bool refreshRequested {false};
    bool refreshReady {false};
    HashSeedSnapshot refreshCompleted;
    std::deque<QString> pendingCalls;
  };

  HashSeedAsyncState& hash_seed_async_state ()
  {
    // Keep the state allocated until process exit, but explicitly join the
    // worker before Qt teardown. The state itself is intentionally leaked so
    // its condition variable and mutex remain valid during the final join.
    static HashSeedAsyncState* state = new HashSeedAsyncState;
    return *state;
  }

  void start_hash_seed_worker_locked (HashSeedAsyncState& state)
  {
    if (state.workerStarted || state.shutdownRequested)
      {
        return;
      }
    state.workerStarted = true;
    state.worker = decodium::QtWorkerThread ([&state] {
      g_isHashSeedWorker = true;
      QThread::currentThread ()->setObjectName (QStringLiteral ("FT4HashSeedWorker"));
      QThread::currentThread ()->setPriority (QThread::LowPriority);

      for (;;)
        {
          bool collectInitial = false;
          bool collectRefresh = false;
          {
            std::unique_lock<std::mutex> lock {state.mutex};
            state.workAvailable.wait (lock, [&state] {
              return state.shutdownRequested
                     || state.initialRequested || state.refreshRequested;
            });
            if (state.shutdownRequested)
              {
                break;
              }
            g_hashSeedWorkerGeneration = g_hashSeedGeneration.load (std::memory_order_acquire);
            if (state.initialRequested)
              {
                state.initialRequested = false;
                collectInitial = true;
              }
            else if (state.refreshRequested)
              {
                state.refreshRequested = false;
                collectRefresh = true;
              }
          }

          if (collectInitial)
            {
              HashSeedSnapshot snapshot = collect_initial_hash_seed_snapshot ();
              std::lock_guard<std::mutex> lock {state.mutex};
              if (g_hashSeedWorkerGeneration == g_hashSeedGeneration.load (std::memory_order_acquire))
                {
                  state.initialCompleted = std::move (snapshot);
                  state.initialReady = true;
                }
            }
          else if (collectRefresh)
            {
              HashSeedSnapshot snapshot = collect_hash_seed_refresh_snapshot ();
              std::lock_guard<std::mutex> lock {state.mutex};
              if (g_hashSeedWorkerGeneration == g_hashSeedGeneration.load (std::memory_order_acquire))
                {
                  state.refreshCompleted = std::move (snapshot);
                  state.refreshReady = true;
                }
            }
        }
    });
  }

  void shutdown_hash_seed_worker ()
  {
    const bool traceLifecycle = qEnvironmentVariableIntValue ("DECODIUM_HASH_LIFECYCLE_DIAGNOSTICS") > 0;
    QElapsedTimer shutdownTimer;
    if (traceLifecycle) {
        shutdownTimer.start ();
        qInfo ().noquote () << "[HASHLIFE] mode=FT4 shutdown_begin";
    }
    g_hashSeedShutdownRequested.store (true, std::memory_order_release);
    HashSeedAsyncState& state = hash_seed_async_state ();
    decodium::QtWorkerThread worker;
    {
      std::lock_guard<std::mutex> lock {state.mutex};
      state.shutdownRequested = true;
      state.initialRequested = false;
      state.refreshRequested = false;
      state.workAvailable.notify_all ();
      worker = std::move (state.worker);
    }
    if (worker.joinable ())
      {
        worker.join ();
      }
    if (traceLifecycle)
      qInfo ().noquote () << "[HASHLIFE] mode=FT4 shutdown_end elapsed_ms=" << shutdownTimer.elapsed ();
  }

  void seed_hash_calls (QStringList const& calls)
  {
    for (QString const& call : calls)
      {
        QByteArray const field = call.toLatin1 ().leftJustified (13, ' ', true);
        legacy_pack77_save_hash_call_c (field.constData (), nullptr, nullptr, nullptr);
        ftx_ft8_stage4_seed_hash_call_c (field.constData ());
      }
  }

  void start_ft4_pack77_hash_seed_collection_once ()
  {
    if (hash_seed_shutdown_requested () || !g_hashSeedWorkEnabled.load (std::memory_order_acquire))
      {
        return;
      }
    HashSeedAsyncState& state = hash_seed_async_state ();
    std::lock_guard<std::mutex> lock {state.mutex};
    if (!g_hashSeedWorkEnabled.load (std::memory_order_acquire)) return;
    if (state.initialStarted)
      {
        return;
      }
    start_hash_seed_worker_locked (state);
    state.initialStarted = true;
    state.initialRequested = true;
    state.lastRefreshStartMs = QDateTime::currentMSecsSinceEpoch ();
    state.workAvailable.notify_one ();
  }

  void apply_ready_ft4_pack77_hash_seed_collection ()
  {
    if (hash_seed_shutdown_requested ())
      {
        return;
      }
    HashSeedSnapshot snapshot;
    bool haveSnapshot = false;
    {
      HashSeedAsyncState& state = hash_seed_async_state ();
      std::lock_guard<std::mutex> lock {state.mutex};
      if (!state.initialApplied && state.initialReady)
        {
          snapshot = std::move (state.initialCompleted);
          state.initialReady = false;
          state.initialApplied = true;
          for (QString const& call : snapshot.calls)
            {
              state.pendingCalls.push_back (call);
            }
          haveSnapshot = true;
        }
    }
    if (!haveSnapshot)
      {
        return;
      }

    if (!snapshot.calls.isEmpty ())
      {
        LOG_INFO ("FT4 pack77 hash seed initialized: calls=" << snapshot.calls.size ()
                  << " files=" << snapshot.filesRead
                  << " elapsed_ms=" << snapshot.elapsedMs
                  << " cache=" << (snapshot.cacheHit ? "hit" : "miss")
                  << " stale_sources=" << snapshot.staleSources
                  << " sources="
                  << snapshot.sources.join (QStringLiteral (",")).toStdString ());
      }
  }

  void start_ft4_hash_context_refresh_from_recent_logs ()
  {
    if (hash_seed_shutdown_requested () || !g_hashSeedWorkEnabled.load (std::memory_order_acquire))
      {
        return;
      }
    qint64 const nowMs = QDateTime::currentMSecsSinceEpoch ();
    HashSeedAsyncState& state = hash_seed_async_state ();
    std::lock_guard<std::mutex> lock {state.mutex};
    if (!g_hashSeedWorkEnabled.load (std::memory_order_acquire)) return;
    if (!state.initialApplied || !state.pendingCalls.empty ()
        || state.refreshRequested || state.refreshReady)
      {
        return;
      }
    if (state.lastRefreshStartMs > 0
        && nowMs - state.lastRefreshStartMs < kFt4HashSeedRefreshIntervalMs)
      {
        return;
      }
    start_hash_seed_worker_locked (state);
    state.lastRefreshStartMs = nowMs;
    state.refreshRequested = true;
    state.workAvailable.notify_one ();
  }

  void apply_ready_ft4_hash_context_refresh ()
  {
    if (hash_seed_shutdown_requested ())
      {
        return;
      }
    HashSeedSnapshot snapshot;
    bool haveSnapshot = false;
    {
      HashSeedAsyncState& state = hash_seed_async_state ();
      std::lock_guard<std::mutex> lock {state.mutex};
      if (state.refreshReady)
        {
          snapshot = std::move (state.refreshCompleted);
          state.refreshReady = false;
          for (QString const& call : snapshot.calls)
            {
              state.pendingCalls.push_back (call);
            }
          haveSnapshot = true;
        }
    }
    if (!haveSnapshot)
      {
        return;
      }

  }

  // Start of the slot in ms from midnight, -1 when unknown. HHMMSS drops the half
  // second of every other FT4 slot.
  long long slot_ms (int nutc)
  {
    if (nutc < 0) return -1;
    long long const seconds = nutc / 10000 * 3600LL + nutc / 100 % 100 * 60 + nutc % 100;
    return (seconds * 1000 + 3750) / 7500 * 7500;
  }

  void apply_pending_ft4_hash_seed_calls ()
  {
    QElapsedTimer timer;
    timer.start ();
    int applied = 0;
    while (applied < kFt4HashSeedApplyBatchCalls
           && timer.elapsed () < kFt4HashSeedApplyBudgetMs)
      {
        QString call;
        {
          HashSeedAsyncState& state = hash_seed_async_state ();
          std::lock_guard<std::mutex> lock {state.mutex};
          if (state.pendingCalls.empty ())
            {
              break;
            }
          // Seed the newest calls first; they are the useful ones for live traffic.
          call = std::move (state.pendingCalls.back ());
          state.pendingCalls.pop_back ();
        }
        QByteArray const field = call.toLatin1 ().leftJustified (13, ' ', true);
        legacy_pack77_save_hash_call_c (field.constData (), nullptr, nullptr, nullptr);
        ftx_ft8_stage4_seed_hash_call_c (field.constData ());
        ++applied;
      }

    if (timer.elapsed () >= 50)
      {
        HashSeedAsyncState& state = hash_seed_async_state ();
        std::lock_guard<std::mutex> lock {state.mutex};
        qInfo().noquote ()
            << "[HASHMETRIC] ft4_seed_batch"
            << "applied=" << applied
            << "elapsed_ms=" << timer.elapsed ()
            << "remaining=" << state.pendingCalls.size ();
      }
  }

  void seed_ft4_pack77_hashes_from_rows (QStringList const& rows)
  {
    HashSeedCallAccumulator accumulator;
    static QRegularExpression const tokenRx {
      QStringLiteral (R"((?:<[A-Z0-9/]{3,13}>|[A-Z0-9/]{3,13}))")
    };
    for (QString const& row : rows)
      {
        auto it = tokenRx.globalMatch (row.toUpper ());
        while (it.hasNext ())
          {
            remember_hash_seed_call (accumulator, it.next ().captured (0));
          }
      }
    seed_hash_calls (accumulator.to_list ());
  }

  QString build_row (QString const& utcPrefix, char marker, int snr, float dt, float freq,
                     int nap, float qual, char const* decodeds, int index)
  {
    QString decoded = decode_fallback (decodeds, index);
    if (decoded.size () < kDecodedChars)
      {
        decoded = decoded.leftJustified (kDecodedChars, QLatin1Char {' '});
      }
    decoded = decoded.left (kDecodedChars);
    if (nap != 0 && qual < 0.17f && decoded.size () >= kDecodedChars)
      {
        decoded[kDecodedChars - 1] = QLatin1Char {'?'};
      }
    QByteArray const decodedLatin = decoded.toLatin1 ();
    QByteArray annot = "  ";
    if (nap != 0)
      {
        annot = QStringLiteral ("a%1").arg (nap).leftJustified (2, QLatin1Char {' '}).toLatin1 ();
      }
    QString row = QStringLiteral ("%1%2%3 %4  %5 %6")
        .arg (snr, 4)
        .arg (dt, 5, 'f', 1)
        .arg (qRound (freq), 5)
        .arg (QChar::fromLatin1 (marker))
        .arg (QString::fromLatin1 (decodedLatin.constData (), decodedLatin.size ()))
        .arg (QString::fromLatin1 (annot.constData (), 2));
    if (!utcPrefix.isEmpty ())
      {
        row.prepend (utcPrefix);
      }
    return row;
  }

  QStringList build_rows (QString const& utcPrefix, int nout,
                          int const* snrs, float const* dts, float const* freqs,
                          int const* naps, float const* quals, char const* decodeds)
  {
    QStringList rows;
    rows.reserve (qBound (0, nout, kFt4MaxLines));
    for (int i = 0; i < qBound (0, nout, kFt4MaxLines); ++i)
      {
        rows << build_row (utcPrefix, '+', snrs[i], dts[i], freqs[i], naps[i], quals[i],
                           decodeds, i);
      }
    return rows;
  }

  int ft4_dsp_rollout_stage ()
  {
    QByteArray const raw = qgetenv (kFt4DspStageEnv);
    if (raw.isEmpty ())
      {
        return kFt4StableDspStage;
      }

    bool ok = false;
    int const parsed = raw.toInt (&ok);
    if (!ok)
      {
        return kFt4StableDspStage;
      }
    return std::max (0, std::min (4, parsed));
  }

  void log_ft4_dsp_rollout_once ()
  {
    static std::once_flag once;
    std::call_once (once, [] {
      QByteArray const raw = qgetenv (kFt4DspStageEnv);
      int const stage = ft4_dsp_rollout_stage ();
      LOG_INFO ("FT4 DSP rollout active: stage=" << stage
                << " getcandidates=" << (stage >= 1 ? "cpp" : "fortran")
                << " sync4d=" << ((stage == 2 || stage >= 4) ? "cpp" : "fortran")
                << " bitmetrics=" << (stage >= 4 ? "cpp" : "fortran")
                << (raw.isEmpty ()
                    ? " (default)"
                    : std::string {" via "} + kFt4DspStageEnv + "=" + raw.constData ()));
    });
  }
}

namespace decodium
{
namespace ft4
{

void shutdownHashSeedWorker ()
{
  shutdown_hash_seed_worker ();
}

void setHashSeedWorkEnabled (bool enabled)
{
  HashSeedAsyncState& state = hash_seed_async_state ();
  std::lock_guard<std::mutex> lock {state.mutex};
  if (g_hashSeedWorkEnabled.exchange (enabled, std::memory_order_acq_rel) == enabled)
    return;
  if (!enabled)
    {
      g_hashSeedGeneration.fetch_add (1, std::memory_order_release);
      state.initialRequested = false;
      if (!state.initialApplied)
        {
          state.initialStarted = false;
          state.initialReady = false;
          state.initialCompleted = {};
        }
      state.refreshRequested = false;
      state.refreshReady = false;
      state.lastRefreshStartMs = 0;
    }
}

// The slot decoded last, with everything the ordinary passes found in it.
struct FT4DecodeWorker::HeardSlot
{
  int nutc {-1};
  QVector<short> audio;
  int decodeMs {0};
  std::vector<ftx::SlotResidual::Signal> found;
  QSet<QString> texts;

  // The early and the final pass of a slot add up.
  void add (DecodeRequest const& request, int elapsedMs, int count, int const* snrs, float const* dts,
            float const* freqs, signed char const* bits77, char const* decodeds)
  {
    if (nutc != request.nutc)
      {
        nutc = request.nutc;
        found.clear ();
        texts.clear ();
      }
    audio = request.audio;
    decodeMs = elapsedMs;
    for (int i = 0; i < count; ++i)
      {
        QString const text = decode_fallback (decodeds, i).simplified ();
        ftx::heard_calls ().add_message (text.toStdString (), bits77 + i * kBitsPerMessage);
        if (texts.contains (text)) continue;
        texts.insert (text);
        ftx::ft4_book ().decoded (text.toStdString (), ftx::sender_of (text.toStdString (), bits77 + i * kBitsPerMessage),
                                  freqs[i], dts[i] + 0.5f, slot_ms (nutc));
        std::vector<int> tones (kFt4Tones);
        if (ftx_ft2_message77_to_itone_c (bits77 + i * kBitsPerMessage, tones.data ()))
          found.push_back ({std::move (tones), freqs[i], dts[i] + 0.5f, snrs[i]});
      }
  }
};

FT4DecodeWorker::FT4DecodeWorker (QObject * parent)
  : QObject {parent}
  , m_heard {std::make_unique<HeardSlot> ()}
{
}

FT4DecodeWorker::~FT4DecodeWorker () = default;

void FT4DecodeWorker::markLatestDecodeSerial (quint64 serial)
{
  if (serial == ~quint64(0))
    m_cancelGeneration.fetch_add (1, std::memory_order_relaxed);
  m_latestDecodeSerial.store (serial, std::memory_order_relaxed);
}

void FT4DecodeWorker::beginShutdown ()
{
  m_shuttingDown.store (true, std::memory_order_relaxed);
  markLatestDecodeSerial (~quint64(0));
}

void FT4DecodeWorker::decode (DecodeRequest const& request)
{
  if (request.secondSearchMs > 0)
    {
      searchAgain (request);
      return;
    }
  QElapsedTimer totalTimer;
  totalTimer.start ();
  auto const cancelGeneration = m_cancelGeneration.load (std::memory_order_relaxed);
  quint64 latestSerial = m_latestDecodeSerial.load (std::memory_order_relaxed);
  if (m_shuttingDown.load (std::memory_order_relaxed)
      || latestSerial == ~quint64(0)
      || m_cancelGeneration.load (std::memory_order_relaxed) != cancelGeneration)
    {
      return;
    }
  apply_decode_thread_limit (request.threadCount);
  int const activeThreads = active_decode_thread_limit ();
  start_ft4_pack77_hash_seed_collection_once ();
  start_ft4_hash_context_refresh_from_recent_logs ();
  log_ft4_dsp_rollout_once ();
  QElapsedTimer waitTimer;
  waitTimer.start ();
  QMutexLocker runtime_lock {&decodium::fortran::runtime_mutex ()};
  qint64 const waitMs = waitTimer.elapsed ();

  latestSerial = m_latestDecodeSerial.load (std::memory_order_relaxed);
  if (m_shuttingDown.load (std::memory_order_relaxed)
      || latestSerial == ~quint64(0)
      || m_cancelGeneration.load (std::memory_order_relaxed) != cancelGeneration)
    {
      return;
    }
  if (decodium::ftx::band_left (m_dialHz, request.dialHz)) ftx_ft4_forget_band_c ();
  apply_ready_ft4_pack77_hash_seed_collection ();
  apply_ready_ft4_hash_context_refresh ();
  apply_pending_ft4_hash_seed_calls ();

  short int iwave[kFt4SampleCount] {};
  int const copyCount = std::min (static_cast<int>(request.audio.size ()), static_cast<int>(kFt4SampleCount));
  if (copyCount > 0)
    {
      std::copy_n (request.audio.constBegin (), copyCount, iwave);
    }

  int snrs[kFt4MaxLines] {};
  float dts[kFt4MaxLines] {};
  float freqs[kFt4MaxLines] {};
  int naps[kFt4MaxLines] {};
  float quals[kFt4MaxLines] {};
  signed char bits77[kFt4MaxLines * kBitsPerMessage] {};
  char decodeds[kFt4MaxLines * kDecodedChars] {};
  float syncs[kFt4MaxLines] {};

  int nqsoprogress = qBound (0, request.nqsoprogress, 6);
  int nfqso = qBound (0, request.nfqso, 5000);
  int nfa = qBound (0, request.nfa, 5000);
  int nfb = qMax (nfa + 50, qBound (0, request.nfb, 5000));
  int ndepth = qBound (1, request.ndepth, 4);
  int lapcqonly = request.lapcqonly ? 1 : 0;
  int ncontest = qBound (0, request.ncontest, 16);
  int nout = 0;

  auto mycall = to_fortran_field (request.mycall, 12);
  auto hiscall = to_fortran_field (request.hiscall, 12);

  QElapsedTimer decodeTimer;
  decodeTimer.start ();
  const bool traceLifecycle = QStandardPaths::isTestModeEnabled ()
      && qEnvironmentVariableIntValue ("DECODIUM_HASH_LIFECYCLE_DIAGNOSTICS") > 0;
  if (traceLifecycle)
    qInfo ().noquote () << "[HASHLIFE] mode=FT4 decoder_begin serial=" << request.serial;
  static std::atomic_bool labDecodeRequested {false};
  if (QStandardPaths::isTestModeEnabled ()
      && qEnvironmentVariableIntValue ("DECODIUM_LAB_SWITCH_DURING_FT4_DECODE") > 0
      && request.serial >= 5
      && !labDecodeRequested.exchange (true))
    {
      if (auto* app = QCoreApplication::instance ())
        QMetaObject::invokeMethod (app, [app] {
          QObject* bridge = app->property ("decodiumHashLabBridge").value<QObject*> ();
          if (!bridge || bridge->property ("mode").toString () != QStringLiteral ("FT4")) {
            labDecodeRequested.store (false);
            return;
          }
          qInfo ().noquote () << "[HASHLIFE] lab_ft4_decoder_switch_begin";
          QElapsedTimer timer;
          timer.start ();
          bool const changed = bridge->setProperty ("mode", QStringLiteral ("FT8"));
          qInfo ().noquote () << "[HASHLIFE] lab_ft4_decoder_switch_end ok=" << int (changed)
                              << "mode=" << bridge->property ("mode").toString ()
                              << "elapsed_ms=" << timer.elapsed ();
          QTimer::singleShot (6000, bridge, [bridge] {
            bool const restored = bridge->setProperty ("mode", QStringLiteral ("FT4"));
            qInfo ().noquote () << "[HASHLIFE] lab_ft4_restore_end ok=" << int (restored)
                                << "mode=" << bridge->property ("mode").toString ();
          });
        }, Qt::QueuedConnection);
    }
  ScopedDecodeCancellation cancellation (m_cancelGeneration, cancelGeneration);
  ftx_ft4_set_slot_ms_c (slot_ms (request.nutc));
  ftx_ft4_decode_c (iwave, &nqsoprogress, &nfqso, &nfa, &nfb,
                    &ndepth, &lapcqonly, &ncontest, mycall.data (), hiscall.data (),
                    &syncs[0], &snrs[0], &dts[0], &freqs[0], &naps[0], &quals[0],
                    &bits77[0], &decodeds[0], &nout,
                    static_cast<fortran_charlen_t> (12),
                    static_cast<fortran_charlen_t> (12),
                    static_cast<fortran_charlen_t> (kFt4MaxLines * kDecodedChars));
  auto primeRows = prime_short::recovered;
  // An additional focused pass is available when the ordinary decode leaves time.
  bool nearRx = false;
  for (int i = 0; i < nout; ++i)
    nearRx = nearRx || std::abs (freqs[i] - nfqso) <= 35.0f;
  constexpr int totalBudgetMs = 1800;
  bool const frequencyRecoveryEnabled = !qEnvironmentVariableIsSet ("DECODIUM_FT_FREQUENCY_RECOVERY")
      || qEnvironmentVariableIntValue ("DECODIUM_FT_FREQUENCY_RECOVERY") > 0;
  if (frequencyRecoveryEnabled && !nearRx && nfqso >= nfa && nfqso <= nfb
      && request.audio.size () >= 72000
      && totalBudgetMs - decodeTimer.elapsed () >= 700)
    {
      std::vector<double> input (iwave, iwave + kFt4SampleCount);
      auto const hypotheses = FtxFrequencyRecovery::Search (input.data (), static_cast<int> (input.size ()),
                                                  true, nfqso, 6.0, 220.0, [&] {
                                                    return m_shuttingDown.load (std::memory_order_relaxed)
                                                        || m_cancelGeneration.load (std::memory_order_relaxed) != cancelGeneration;
                                                  });
      if (!hypotheses.empty () && totalBudgetMs - decodeTimer.elapsed () >= 400
          && m_cancelGeneration.load (std::memory_order_relaxed) == cancelGeneration)
        {
          std::vector<FtxFrequencyRecovery::cplx> analytic;
          FtxFrequencyRecovery::Analytic (input.data (), static_cast<int> (input.size ()), analytic);
          std::vector<double> corrected (input.size ());
          std::vector<short> audio (input.size ());
          for (auto const& hypothesis : hypotheses)
            {
              if (totalBudgetMs - decodeTimer.elapsed () < 300
                  || m_shuttingDown.load (std::memory_order_relaxed)
                  || m_cancelGeneration.load (std::memory_order_relaxed) != cancelGeneration) break;
              FtxFrequencyRecovery::CorrectPhase (analytic, static_cast<int> (audio.size ()), hypothesis, true, corrected.data ());
              double peak = 1.0;
              for (double value : corrected) peak = std::max (peak, std::abs (value));
              double const scale = std::min (1.0, 32760.0 / peak);
              for (size_t i = 0; i < audio.size (); ++i)
                audio[i] = static_cast<short> (std::lround (corrected[i] * scale));
              int rs[kFt4MaxLines] {}, ra[kFt4MaxLines] {}, rn = 0;
              float ry[kFt4MaxLines] {}, rt[kFt4MaxLines] {}, rf[kFt4MaxLines] {}, rq[kFt4MaxLines] {};
              signed char rb[kFt4MaxLines * kBitsPerMessage] {};
              char rm[kFt4MaxLines * kDecodedChars] {};
              int lo = std::max (nfa, static_cast<int> (hypothesis.frequency - 35));
              int hi = std::min (nfb, static_cast<int> (hypothesis.frequency + 35));
              if (hi <= lo) continue;
              int rx = nfqso, qso = nqsoprogress, depth = ndepth, cq = lapcqonly, contest = ncontest;
              ftx_ft4_set_recovery_budget_c (std::max (1, totalBudgetMs - static_cast<int> (decodeTimer.elapsed ())));
              ftx_ft4_decode_c (audio.data (), &qso, &rx, &lo, &hi, &depth, &cq, &contest,
                  mycall.data (), hiscall.data (), ry, rs, rt, rf, ra, rq, rb, rm, &rn,
                  static_cast<fortran_charlen_t> (12), static_cast<fortran_charlen_t> (12),
                  static_cast<fortran_charlen_t> (kFt4MaxLines * kDecodedChars));
              ftx_ft4_set_recovery_budget_c (0);
              for (int j = 0; j < rn && nout < kFt4MaxLines; ++j)
                {
                  // The same text in this window is the same station, even if the correction has
                  // moved it by several Hz.
                  bool duplicate = false;
                  for (int i = 0; i < nout; ++i)
                    if (std::abs (freqs[i] - rf[j]) <= 35.0f
                        && std::memcmp (decodeds + i * kDecodedChars, rm + j * kDecodedChars, kDecodedChars) == 0)
                      { duplicate = true; break; }
                  if (duplicate) continue;
                  auto const& recovered = prime_short::recovered;
                  if (std::find (recovered.begin (), recovered.end (), j) != recovered.end ())
                    primeRows.push_back (nout);
                  syncs[nout] = ry[j]; snrs[nout] = rs[j]; dts[nout] = rt[j]; freqs[nout] = rf[j]; naps[nout] = ra[j]; quals[nout] = rq[j];
                  std::copy_n (rb + j * kBitsPerMessage, kBitsPerMessage, bits77 + nout * kBitsPerMessage);
                  std::copy_n (rm + j * kDecodedChars, kDecodedChars, decodeds + nout * kDecodedChars);
                  ++nout;
                }
            }
        }
    }
  qint64 const decodeMs = decodeTimer.elapsed ();
  if (traceLifecycle)
    qInfo ().noquote () << "[HASHLIFE] mode=FT4 decoder_end serial=" << request.serial
                        << "elapsed_ms=" << decodeMs;

  latestSerial = m_latestDecodeSerial.load (std::memory_order_relaxed);
  if (m_shuttingDown.load (std::memory_order_relaxed)
      || latestSerial == ~quint64(0)
      || m_cancelGeneration.load (std::memory_order_relaxed) != cancelGeneration)
    {
      return;
    }

  LOG_DEBUG ("FT4 decode completed: stage=" << ft4_dsp_rollout_stage ()
             << " nout=" << nout);
  QString const utcPrefix = format_decode_utc (request.nutc);
  for (int i : primeRows)
    if (i >= 0 && i < nout)
      Q_EMIT primeRecovery (utcPrefix.isEmpty () ? QStringLiteral ("000000") : utcPrefix,
                            QStringLiteral ("[FT4] ") + decode_fallback (decodeds, i).trimmed (),
                            snrs[i], dts[i], qRound (freqs[i]), quals[i], false);
  qint64 const totalMs = totalTimer.elapsed ();
  static std::atomic<qint64> lastMetricLogMs {0};
  if (decodium::logging::should_log_decode_metric (waitMs, decodeMs, totalMs, lastMetricLogMs))
    {
      qInfo().noquote()
          << QStringLiteral ("[DECODEMETRIC] mode=FT4 serial=%1 wait_ms=%2 decode_ms=%3 total_ms=%4 threads_req=%5 threads_active=%6 audio=%7 nout=%8 depth=%9 nfa=%10 nfb=%11 thread=0x%12")
                 .arg (request.serial)
                 .arg (waitMs)
                 .arg (decodeMs)
                 .arg (totalMs)
                 .arg (request.threadCount)
                 .arg (activeThreads)
                 .arg (request.audio.size ())
                 .arg (nout)
                 .arg (ndepth)
                 .arg (nfa)
                 .arg (nfb)
                 .arg (current_thread_id_hex ());
    }
  QStringList rows = build_rows (utcPrefix, nout, snrs, dts, freqs, naps, quals,
                                 decodeds);
  seed_ft4_pack77_hashes_from_rows (rows);
  m_heard->add (request, static_cast<int> (decodeMs), nout, snrs, dts, freqs, bits77, decodeds);
  Q_EMIT decodeReady (request.serial, rows);
}

// Searches the slot decoded last again, a few times, with all its signals taken
// out and the noise weighted over different times and bands: static, splatter and
// fading leftovers each have their own scale, and what one weighting misses
// another finds. See Detector/FtxResidualSearch.hpp. Then looks for the stations
// of the past that are too weak to be decoded: see Detector/FtxStationBook.hpp.
//
// The decoder reads 6 s of audio, and in the ordinary decode they are the first
// ones. A station more than a second late, by its clock or by the sound card, ends
// after them. Some of the searches read the last 6 s of the slot instead.
void FT4DecodeWorker::searchAgain (DecodeRequest const& request)
{
  static bool const useBook = qEnvironmentVariable ("DECODIUM_FT4_STATION_BOOK") != QStringLiteral ("0");
  QElapsedTimer timer;
  timer.start ();
  auto const generation = m_cancelGeneration.load (std::memory_order_relaxed);
  auto const cancelled = [&] {
    return m_shuttingDown.load (std::memory_order_relaxed)
        || m_latestDecodeSerial.load (std::memory_order_relaxed) == ~quint64(0)
        || m_cancelGeneration.load (std::memory_order_relaxed) != generation;
  };
  auto const left = [&] { return request.secondSearchMs - static_cast<int> (timer.elapsed ()); };
  if (cancelled ()) return;

  int snrs[kFt4MaxLines] {}, naps[kFt4MaxLines] {}, nout = 0;
  float dts[kFt4MaxLines] {}, freqs[kFt4MaxLines] {}, quals[kFt4MaxLines] {};
  signed char bits77[kFt4MaxLines * kBitsPerMessage] {};
  char decodeds[kFt4MaxLines * kDecodedChars] {};
  int votes[kFt4MaxLines] {};
  int searches = 0, kept = 0, stations = 0;
  HeardSlot& slot = *m_heard;
  if (slot.nutc == request.nutc && slot.audio.size () >= kFt4SampleCount)
    {
      apply_decode_thread_limit (request.threadCount);
      bool const whole = slot.audio.size () >= kFt4SlotSamples;
      int const lateStart = kFt4SlotSamples - kFt4SampleCount;
      ftx::SlotResidual residual {
          std::vector<float> (slot.audio.constBegin (), slot.audio.constBegin () + (whole ? kFt4SlotSamples : kFt4SampleCount)),
          whole ? subtract_from_slot : ftx_subtract_ft4_c};
      for (auto const& signal : slot.found) residual.add (signal);
      residual.refit (3, [&] { return cancelled () || left () < 200; });

      struct Search { ftx::NoiseWeight weight; bool late; };
      static constexpr Search kSearches[] {
        {{20, 800}, false}, {{20, 800}, true}, {{80, 200}, false}, {{5, 0}, false}, {{80, 200}, true},
        {{320, 100}, false}, {{0, 0}, false}, {{40, 400}, false}};
      int const nfa = qBound (0, request.nfa, 5000), nfb = qMax (nfa + 50, qBound (0, request.nfb, 5000));
      int const forBook = useBook ? std::min (1000, request.secondSearchMs / 3) : 0;
      // A search takes about a third of the ordinary decode.
      int cost = slot.decodeMs / 2;
      for (auto const [weight, late] : kSearches)
        {
          if (late && !whole) continue;
          if (cancelled () || left () - forBook < std::max (100, cost)) break;
          int const from = late ? lateStart : 0;
          QElapsedTimer search;
          search.start ();
          std::vector<short> const audio = residual.weighted (weight);
          int rs[kFt4MaxLines] {}, ra[kFt4MaxLines] {}, rn = 0;
          float ry[kFt4MaxLines] {}, rt[kFt4MaxLines] {}, rf[kFt4MaxLines] {}, rq[kFt4MaxLines] {};
          signed char rb[kFt4MaxLines * kBitsPerMessage] {};
          char rm[kFt4MaxLines * kDecodedChars] {};
          // No guesses on the QSO under way: these rows cannot answer it.
          int nqsoprogress = 0, nfqso = qBound (0, request.nfqso, 5000);
          auto hiscall = to_fortran_field ({}, 12);
          int low = nfa, high = nfb;
          int ndepth = qBound (1, request.ndepth, 3), lapcqonly = request.lapcqonly ? 1 : 0;
          int ncontest = qBound (0, request.ncontest, 16);
          auto mycall = to_fortran_field (request.mycall, 12);
          {
            // One search at a time, so that whoever needs the decoder library waits little.
            QMutexLocker runtime_lock {&decodium::fortran::runtime_mutex ()};
            ScopedDecodeCancellation cancellation (m_cancelGeneration, generation);
            ftx_ft4_set_slot_ms_c (slot_ms (request.nutc));
            ftx_ft4_set_window_start_c (from / 12000.f);
            ftx_ft4_set_recovery_budget_c (std::max (1, left () - forBook));
            ftx_ft4_decode_c (audio.data () + from, &nqsoprogress, &nfqso, &low, &high, &ndepth, &lapcqonly, &ncontest,
                              mycall.data (), hiscall.data (), ry, rs, rt, rf, ra, rq, rb, rm, &rn,
                              static_cast<fortran_charlen_t> (12), static_cast<fortran_charlen_t> (12),
                              static_cast<fortran_charlen_t> (kFt4MaxLines * kDecodedChars));
            ftx_ft4_set_recovery_budget_c (0);
            ftx_ft4_set_window_start_c (0.f);
          }
          ++searches;
          for (int i = 0; i < rn; ++i)
            {
              if (slot.texts.contains (decode_fallback (rm, i).simplified ())) continue;
              // Recognised by memory, but that station has just said something else.
              if (ra[i] == 8 && std::any_of (slot.found.begin (), slot.found.end (), [&] (auto const& signal) {
                    return std::abs (signal.hz - rf[i]) < 6.0f; })) continue;
              int k = 0;
              while (k < nout && std::memcmp (decodeds + k * kDecodedChars, rm + i * kDecodedChars, kDecodedChars) != 0) ++k;
              if (k == nout)
                {
                  if (nout == kFt4MaxLines) continue;
                  ++nout;
                  snrs[k] = rs[i]; dts[k] = rt[i] + from / 12000.f; freqs[k] = rf[i]; naps[k] = ra[i]; quals[k] = rq[i];
                  std::copy_n (rb + i * kBitsPerMessage, kBitsPerMessage, bits77 + k * kBitsPerMessage);
                  std::copy_n (rm + i * kDecodedChars, kDecodedChars, decodeds + k * kDecodedChars);
                }
              ++votes[k];
            }
          cost = static_cast<int> (search.elapsed ()) * 5 / 4;
        }

      for (int k = 0; k < nout; ++k)
        {
          std::string const text = decode_fallback (decodeds, k).simplified ().toStdString ();
          signed char const* const bits = bits77 + k * kBitsPerMessage;
          if (!ftx::heard_calls ().believe (text, bits, votes[k], naps[k], slot_ms (request.nutc) / 1000. + dts[k]))
            {
              qInfo ().noquote () << "[FT4AGAIN] waiting for a second sighting:" << QString::fromStdString (text)
                                  << "snr=" << snrs[k] << "hz=" << qRound (freqs[k]);
              continue;
            }
          ftx::ft4_book ().decoded (text, ftx::sender_of (text, bits), freqs[k], dts[k] + 0.5f, slot_ms (request.nutc));
          std::vector<int> tones (kFt4Tones);
          if (ftx_ft2_message77_to_itone_c (bits, tones.data ())) residual.add ({std::move (tones), freqs[k], dts[k] + 0.5f, snrs[k]});
          snrs[kept] = snrs[k]; dts[kept] = dts[k]; freqs[kept] = freqs[k]; naps[kept] = naps[k]; quals[kept] = quals[k];
          std::copy_n (decodeds + k * kDecodedChars, kDecodedChars, decodeds + kept * kDecodedChars);
          ++kept;
        }

      // The station book looks at what is left without these signals too: a strong one that was
      // late for the ordinary decode would be found again by chance, tone after tone, as somebody else.
      if (useBook && !cancelled () && left () > 200 && residual.fit_new ([&] { return cancelled () || left () < 200; }))
        {
          ftx::BookSearch search {};
          search.low = static_cast<float> (nfa);
          search.high = static_cast<float> (nfb);
          search.last_start = whole ? 2.4f : 1.1f;
          search.places = 1500;
          search.threads = std::max (1, active_decode_thread_limit ());
          search.now = slot_ms (request.nutc);
          search.mine = request.mycall.trimmed ().toStdString ();
          search.stop = [&] { return cancelled () || left () < 100; };
          for (ftx::Sighting const& seen : ftx::ft4_book ().find (residual.audio ().data (), static_cast<int> (residual.audio ().size ()), search))
            {
              if (kept == kFt4MaxLines) break;
              snrs[kept] = static_cast<int> (std::lround (seen.snr)); dts[kept] = seen.start - 0.5f; freqs[kept] = seen.hz;
              naps[kept] = ftx::kStationBookType; quals[kept] = 1.f;
              std::fill_n (decodeds + kept * kDecodedChars, kDecodedChars, ' ');
              std::copy_n (seen.message.data (), std::min (seen.message.size (), static_cast<size_t> (kDecodedChars)), decodeds + kept * kDecodedChars);
              ++kept;
              ++stations;
            }
        }
    }
  if (cancelled ()) return;

  QStringList const rows = build_rows (format_decode_utc (request.nutc), kept, snrs, dts, freqs, naps, quals, decodeds);
  qInfo ().noquote () << QStringLiteral ("[FT4AGAIN] serial=%1 utc=%2 searches=%3 rows=%4 stations=%5 ms=%6 of %7")
      .arg (request.serial).arg (request.nutc).arg (searches).arg (kept).arg (stations).arg (timer.elapsed ()).arg (request.secondSearchMs);
  Q_EMIT decodeReady (request.serial, rows);
}

}
}
