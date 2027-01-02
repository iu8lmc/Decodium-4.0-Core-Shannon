#include "PrimeProfile.hpp"
// -*- Mode: C++ -*-
#include "Detector/FT8DecodeWorker.hpp"
#include "QtWorkerThread.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#include <QCoreApplication>
#include <QDebug>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QSet>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <QTimeZone>

#include "Logger.hpp"
#include "commons.h"
#include "Detector/DecodeMetricLogging.hpp"
#include "Detector/FtxFrequencyRecovery.hpp"
#include "Detector/FtxSlotClock.hpp"
#include "Detector/DecodeWorkerScheduling.hpp"
#include "Detector/FortranRuntimeGuard.hpp"
#ifdef _OPENMP
#include <omp.h>
#endif
#include "Detector/FtxApStorico.hpp"
#include "Detector/HashSeedOwnDirs.hpp"

extern "C"
{
  void ftx_ft8_set_ap_mycall_enabled_c (int enabled);
  int ftx_ft8_ap_mycall_enabled_c ();
  int ftx_ft8_ap_storico_tentativi_c ();
  int ftx_ft8_ap_msg_tentativi_c ();
  int ftx_ft8_ap_msg_successi_c ();
  // Governatore delle leve adattive (FtxDecodeBookkeeping.cpp): riceve il costo
  // reale di ogni slot e decide se la macchina ha margine per le leve.
  int ftx_ft8_leve_adattive_aggiorna_c (int decode_ms, int max_ms, int pressure_limited);
  int ftx_ft8_leve_adattive_attive_c ();
  void ftx_ft8_stage4_reset_c ();
  void ftx_ft8_forget_band_c ();
  void ftx_ft8_stage4_set_cancel_c (int cancel);
  int ftx_ft8_stage4_cancelled_c ();
  void ftx_ft8_stage4_set_deadline_ms_c (long long deadline_ms);
  void ftx_ft8_stage4_set_ldpc_osd_c (int maxosd, int norder);
  void ftx_ft8_stage4_set_decode_options_c (int low_thresholds, int subpass,
                                            int cycles, int rx_freq_sensitivity,
                                            int candidate_thin);
  void ftx_ft8_stage4_set_supplemental_c (int supplemental);
  void ftx_ft8_stage4_set_early_row_c (void (*callback) (void*, int, float, float, int, float, char const*), void* context);
  void ftx_ft8_stage4_set_superfox_options_c (int enabled, int ntol_hz);
  void ftx_ft8_stage4_set_force_fresh_slot_c (int force);
  void ftx_ft8_stage4_set_freqpart_c (int bins);
  void ftx_ft8_stage4_set_second_search_c (int mode);
  void ftx_ft8_stage4_set_syncmin_scale_c (float scale);
  void ftx_ft8_stage4_set_decode_syncmin_c (int gate);
  void ftx_ft8_stage4_set_ldpc_max_iter_c (int max_iter);
  void ftx_ft8_stage4_seed_known_cq_c (char const* call, char const* grid,
                                       float freq, float dt, int nutc);
  void ftx_ft8_stage4_seed_known_cq_call_c (char const* call,
                                            float freq, float dt, int nutc);
  void ftx_ft8_stage4_seed_hash_call_c (char const* call);
  void ftx_ft8_stage4_apply_hash_seed_cache_c ();
  void ftx_ft8_a7_save_c (int jseq, float dt, float freq, char const* msg37);
  int ftx_ft8_freqpart_bins_used_c ();
  void ftx_ft8_async_decode_stage4_c (short const* iwave, int* nqsoprogress, int* nfqso, int* nftx,
                                      int* nutc, int* nfa, int* nfb, int* nzhsym, int* ndepth,
                                      float* emedelay, int* ncontest, int* nagain,
                                      int* lft8apon, int* ltry_a8, int* lapcqonly, int* napwid,
                                      char const* mycall, char const* hiscall,
                                      char const* hisgrid, int* ldiskdat, float* syncs, int* snrs,
                                      float* dts, float* freqs, int* naps, float* quals,
                                      signed char* bits77, char* decodeds, int* nout);
}

#include "retry11.inc"

namespace
{
  std::atomic_bool g_hashSeedShutdownRequested {false};
  std::atomic_bool g_hashSeedWorkEnabled {true};
  std::atomic<quint64> g_hashSeedGeneration {0};
  thread_local bool g_isHashSeedWorker = false;
  thread_local quint64 g_hashSeedWorkerGeneration = 0;

  constexpr int kFt8SampleCount {180000};
  constexpr int kFt8MaxLines {200};
  constexpr int kBitsPerMessage {77};
  constexpr int kDecodedChars {37};
  constexpr int kFt8StableDspStage {4};
  constexpr qint64 kHashSeedTailBytes {16 * 1024 * 1024};
  constexpr qint64 kHashSeedRefreshTailBytes {2 * 1024 * 1024};
  constexpr int kHashSeedMaxCalls {8192};
  constexpr qint64 kHashSeedInitialSoftBudgetMs {1500};
  constexpr qint64 kHashSeedRefreshIntervalMs {10000};
  constexpr int kHashSeedRefreshMaxFiles {10};
  constexpr qint64 kHashSeedRefreshSoftBudgetMs {350};
  constexpr int kHashSeedApplyBatchCalls {64};
  constexpr qint64 kHashSeedApplyBudgetMs {25};
  constexpr int kHashSeedRefreshApplyMaxCalls {128};
  constexpr int kExternalA7SeedLimit {96};
  constexpr int kExternalA7PairSeedLimit {48};
  constexpr int kExternalA7InsertLimit {104};
  constexpr int kHashSeedPriorityMonths {6};
  constexpr int kMaxDecodeThreads {24};

  // Il numero di thread OpenMP si imposta UNA VOLTA SOLA e non si cambia piu'.
  // Con libgomp, cambiarlo distrugge e ricrea il pool: i thread che muoiono
  // portano con se' i propri oggetti thread_local, i cui distruttori girano
  // dentro LdrShutdownThread quando heap e loader sono gia' in smontaggio.
  // Da li' nascevano la corruzione dello heap (0xc0000374), il segfault sui
  // contatori di riferimento e lo stallo sul loader lock che tenevano spenta
  // la fase profonda di FT8.
  //
  // Si fissa al valore piu' alto che il chiamante possa chiedere: le passate
  // che ne vogliono meno lo ottengono con la clausola num_threads sulla
  // singola regione parallela, che NON ridimensiona il pool.
  extern "C" void ftx_ft8_set_thread_budget_c (int n);

  void apply_decode_thread_limit (int threads)
  {
#ifdef _OPENMP
    static bool const fissato = [] {
      omp_set_dynamic (0);
      omp_set_num_threads (kMaxDecodeThreads);
      return true;
    } ();
    (void) fissato;
#endif
    // Anche senza OpenMP il pool QThread dei candidati FT8 usa questo limite.
    ftx_ft8_set_thread_budget_c (std::clamp (threads, 1, kMaxDecodeThreads));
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

  void set_ft8_stage4_cancel (bool cancel)
  {
    ftx_ft8_stage4_set_cancel_c (cancel ? 1 : 0);
  }

  long long ft8_stage4_deadline_ms_from_now (int maxDecodeMs)
  {
    if (maxDecodeMs <= 0)
      {
        return 0;
      }
    using namespace std::chrono;
    auto const now = steady_clock::now ().time_since_epoch ();
    return duration_cast<milliseconds> (now).count () + maxDecodeMs;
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

    QStringList to_list () const
    {
      QSet<QString> seen;
      QStringList result;
      result.reserve (std::min (static_cast<int> (calls.size ()), kHashSeedMaxCalls));
      for (auto it = calls.rbegin (); it != calls.rend ()
           && result.size () < kHashSeedMaxCalls; ++it)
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

  // Normalizza un token del log come nominativo per i semi hash; vuoto se non
  // e' un nominativo plausibile. Applicata due volte da' lo stesso risultato.
  QString normalized_hash_seed_call (QString call)
  {
    call = call.trimmed ().toUpper ();
    if (call.startsWith (QLatin1Char ('<')) && call.endsWith (QLatin1Char ('>')))
      {
        call = call.mid (1, call.size () - 2);
      }
    if (!plausible_hash_seed_token (call))
      {
        return {};
      }
    return call;
  }

  // Aggiunge un nominativo gia' normalizzato (vedi normalized_hash_seed_call).
  void push_normalized_hash_seed_call (HashSeedCallAccumulator& accumulator,
                                       QString const& call)
  {
    accumulator.calls.push_back (call);
    while (static_cast<int> (accumulator.calls.size ()) > kHashSeedMaxCalls * 4)
      {
        accumulator.calls.pop_front ();
      }
  }

  void remember_hash_seed_call (HashSeedCallAccumulator& accumulator, QString call)
  {
    call = normalized_hash_seed_call (call);
    if (call.isEmpty ())
      {
        return;
      }
    push_normalized_hash_seed_call (accumulator, call);
  }

  QRegularExpression const& hash_seed_token_rx ()
  {
    static QRegularExpression const tokenRx {
      QStringLiteral (R"((?:<[A-Z0-9/]{3,13}>|[A-Z0-9/]{3,13}))")
    };
    return tokenRx;
  }

  bool collect_hash_seed_calls_from_tail (QString const& path,
                                          HashSeedCallAccumulator& accumulator,
                                          qint64 tailBytes = kHashSeedTailBytes)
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
        qInfo ().noquote () << "[HASHLIFE] mode=FT8 scan_begin bytes=" << data.size ();
      }
    // Deterministic shutdown exercise: available only in Qt's isolated test
    // mode and only for the explicitly requested large-file lab scenario.
    if (QStandardPaths::isTestModeEnabled () && data.size () >= 16 * 1024 * 1024
        && qEnvironmentVariableIntValue ("DECODIUM_LAB_QUIT_ON_FT8_HASH_SCAN") > 0)
      {
        if (auto* app = QCoreApplication::instance ())
          QMetaObject::invokeMethod (app, [] { QCoreApplication::quit (); }, Qt::QueuedConnection);
      }
    // In isolated lab runs, exercise a real bridge mode change while this
    // worker is scanning, then return to FT8 so restart can be verified.
    static std::atomic_bool labSwitchRequested {false};
    if (QStandardPaths::isTestModeEnabled () && data.size () >= 16 * 1024 * 1024
        && qEnvironmentVariableIntValue ("DECODIUM_LAB_SWITCH_DURING_FT8_HASH") > 0
        && !labSwitchRequested.exchange (true))
      {
        if (auto* app = QCoreApplication::instance ())
          QMetaObject::invokeMethod (app, [app] {
            QObject* bridge = app->property ("decodiumHashLabBridge").value<QObject*> ();
            if (!bridge) return;
            qInfo ().noquote () << "[HASHLIFE] lab_switch_begin FT8->FT4";
            bool const changed = bridge->setProperty ("mode", QStringLiteral ("FT4"));
            qInfo ().noquote () << "[HASHLIFE] lab_switch_end ok=" << int (changed)
                                << "mode=" << bridge->property ("mode").toString ();
            QTimer::singleShot (6000, bridge, [bridge] {
              bool const restored = bridge->setProperty ("mode", QStringLiteral ("FT8"));
              qInfo ().noquote () << "[HASHLIFE] lab_restore_end ok=" << int (restored)
                                  << "mode=" << bridge->property ("mode").toString ();
            });
          }, Qt::QueuedConnection);
      }
    auto const scanTrace = qScopeGuard ([&] {
      if (traceLifecycle)
        qInfo ().noquote () << "[HASHLIFE] mode=FT8 scan_end cancelled="
                            << int (hash_seed_shutdown_requested ())
                            << "tokens=" << scannedTokens << "elapsed_ms=" << scanTimer.elapsed ();
    });
    auto it = hash_seed_token_rx ().globalMatch (text);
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

  struct KnownCqSeed
  {
    QString call;
    QString grid;
    float freq {0.0f};
    float dt {0.0f};
    int nutc {0};
    int hits {1};
  };

  struct KnownCqCallSeed
  {
    QString call;
    float freq {0.0f};
    float dt {0.0f};
    int nutc {0};
    int hits {1};
  };

  struct A7MessageSeed
  {
    QString message;
    float freq {0.0f};
    float dt {0.0f};
    int nutc {0};
    int hits {1};
    int priority {0};
  };

  struct HashSeedSnapshot
  {
    QStringList calls;
    int filesRead {0};
    QStringList sources;
    qint64 elapsedMs {0};
  };

  struct HashContextRefresh
  {
    QStringList calls;
    QHash<QString, KnownCqSeed> cqSeeds;
    QHash<QString, KnownCqCallSeed> cqCallSeeds;
    QHash<QString, A7MessageSeed> a7Seeds;
    int currentNutc {0};
    qint64 dialHz {0};
    bool seedKnownCqReplay {false};
    bool seedExternalA7 {false};
    int filesRead {0};
    qint64 elapsedMs {0};
  };

  // Locatore di 4 caratteri. Compilata una volta: costruirla a ogni seme
  // (compilazione + JIT) costava piu' di tutto il resto del refresh.
  QRegularExpression const& four_char_grid_rx ()
  {
    static QRegularExpression const gridRx {QStringLiteral (R"(^[A-R]{2}\d{2}$)")};
    return gridRx;
  }

  void remember_known_cq_seed (QHash<QString, KnownCqSeed>& seeds, QString call,
                               QString grid, float freq, float dt, int nutc)
  {
    call = call.trimmed ().toUpper ();
    grid = grid.trimmed ().toUpper ();
    if (!plausible_hash_seed_token (call)
        || !four_char_grid_rx ().match (grid).hasMatch ()
        || freq <= 0.0f || nutc <= 0)
      {
        return;
      }
    QString const key = call + QLatin1Char ('|') + grid;
    auto it = seeds.find (key);
    if (it == seeds.end ())
      {
        seeds.insert (key, KnownCqSeed {call, grid, freq, dt, nutc, 1});
        return;
      }
    KnownCqSeed& seed = it.value ();
    seed.freq = freq;
    seed.dt = dt;
    seed.nutc = nutc;
    seed.hits = std::min (seed.hits + 1, 20);
  }

  void remember_known_cq_call_seed (QHash<QString, KnownCqCallSeed>& seeds,
                                    QString call, float freq, float dt, int nutc)
  {
    call = call.trimmed ().toUpper ();
    if (!plausible_hash_seed_token (call) || freq <= 0.0f || nutc <= 0)
      {
        return;
      }
    auto it = seeds.find (call);
    if (it == seeds.end ())
      {
        seeds.insert (call, KnownCqCallSeed {call, freq, dt, nutc, 1});
        return;
      }
    KnownCqCallSeed& seed = it.value ();
    seed.freq = freq;
    seed.dt = dt;
    seed.nutc = nutc;
    seed.hits = std::min (seed.hits + 1, 20);
  }

  int ft8_nutc_seconds (int nutc)
  {
    int const raw = std::abs (nutc);
    int const seconds = raw % 100;
    int const minutes = (raw / 100) % 100;
    int const hours = (raw / 10000) % 100;
    return hours * 3600 + minutes * 60 + seconds;
  }

  int ft8_nutc_delta_seconds (int newer, int older)
  {
    int delta = ft8_nutc_seconds (newer) - ft8_nutc_seconds (older);
    if (delta < -12 * 3600)
      {
        delta += 24 * 3600;
      }
    if (delta > 12 * 3600)
      {
        delta -= 24 * 3600;
      }
    return delta;
  }

  // ---- Righe di log riconosciute dai raccoglitori dei semi ----
  //
  // Ogni raccoglitore riconosce una riga con due espressioni (formato JTDX e
  // formato Decodium/WSJT-X) e poi la filtra con l'ora corrente. Riconoscimento
  // e filtro sono separati: l'indice in RAM dei log (SeedLogFileIndex, piu'
  // sotto) riconosce ogni riga una volta sola e a ogni refresh ripete solo il
  // filtro, con lo stesso codice della lettura diretta dal file.
  enum class SeedLineKind
  {
    KnownCqCall,
    KnownCq,
    A7
  };

  struct LoggedSeedLine
  {
    QDateTime when;
    QString nutcText;  // cattura 2: hhmmss
    QString dtText;    // cattura 3
    QString freqText;  // cattura 4
    QString text;      // cattura 5: nominativo (CQ) o messaggio (A7)
    QString grid;      // cattura 6: solo KnownCq
    qint64 dialHz {0}; // 0: la riga non la dice (JTDX)
  };

  // What was heard on another band, before a QSY or by another program next to this one, says
  // nothing of the stations that are here.
  std::atomic<qint64> g_seedDialHz {0};

  bool same_band (qint64 dialHz)
  {
    qint64 const now = g_seedDialHz.load (std::memory_order_relaxed);
    return dialHz <= 0 || now <= 0 || std::llabs (dialHz - now) <= 100000;
  }

  // Eta' massima (in secondi) che il filtro di ogni raccoglitore accetta.
  qint64 logged_seed_line_max_age_seconds (SeedLineKind kind)
  {
    return kind == SeedLineKind::KnownCq ? 3 * 3600 + 15 : 30 * 60 + 15;
  }

  QDate logged_seed_line_date (QString const& token)
  {
    if (token.size () == 8)
      {
        return QDate (token.left (4).toInt (), token.mid (4, 2).toInt (),
                      token.mid (6, 2).toInt ());
      }
    return QDate (2000 + token.left (2).toInt (), token.mid (2, 2).toInt (),
                  token.mid (4, 2).toInt ());
  }

  // `line` e' la riga come la danno readLine + trimmed + toUpper.
  bool match_logged_seed_line (SeedLineKind kind, QString const& line,
                               LoggedSeedLine& out)
  {
    static QRegularExpression const jtdxCqCallRx {
      QStringLiteral (R"(^(\d{8})_(\d{6})\s+-?\d+\s+(-?\d+(?:\.\d+)?)\s+(\d+)\s+~\s+CQ\s+([A-Z0-9/]{3,12})(?:\s+[\^*?#]+)?\s*$)"),
      QRegularExpression::CaseInsensitiveOption
    };
    static QRegularExpression const decodiumCqCallRx {
      QStringLiteral (R"(^(\d{6})_(\d{6})\s+\S+\s+Rx\s+FT8\s+-?\d+\s+(-?\d+(?:\.\d+)?)\s+(\d+)\s+CQ\s+([A-Z0-9/]{3,12})(?:\s+(?:[\^*?#]+|A[78]))*\s*$)"),
      QRegularExpression::CaseInsensitiveOption
    };
    static QRegularExpression const jtdxCqRx {
      QStringLiteral (R"(^(\d{8})_(\d{6})\s+-?\d+\s+(-?\d+(?:\.\d+)?)\s+(\d+)\s+~\s+CQ\s+([A-Z0-9/]{3,12})\s+([A-R]{2}\d{2})\b)"),
      QRegularExpression::CaseInsensitiveOption
    };
    // A9 is a station of the past that was recognised and never decoded (Detector/FtxStationBook.hpp).
    // Taken from here it would be replayed like a decoded one, and logged as such.
    static QRegularExpression const decodiumCqRx {
      QStringLiteral (R"(^(\d{6})_(\d{6})\s+\S+\s+Rx\s+FT8\s+-?\d+\s+(-?\d+(?:\.\d+)?)\s+(\d+)\s+CQ\s+([A-Z0-9/]{3,12})\s+([A-R]{2}\d{2})\b(?!.*\sA9$))"),
      QRegularExpression::CaseInsensitiveOption
    };
    static QRegularExpression const jtdxA7Rx {
      QStringLiteral (R"(^(\d{8})_(\d{6})\s+-?\d+\s+(-?\d+(?:\.\d+)?)\s+(\d+)\s+~\s+(.+?)\s*$)"),
      QRegularExpression::CaseInsensitiveOption
    };
    static QRegularExpression const decodiumA7Rx {
      QStringLiteral (R"(^(\d{6})_(\d{6})\s+\S+\s+Rx\s+FT8\s+-?\d+\s+(-?\d+(?:\.\d+)?)\s+(\d+)\s+(.+?)\s*$)"),
      QRegularExpression::CaseInsensitiveOption
    };

    QRegularExpression const* jtdx = &jtdxA7Rx;
    QRegularExpression const* decodium = &decodiumA7Rx;
    if (kind == SeedLineKind::KnownCqCall)
      {
        jtdx = &jtdxCqCallRx;
        decodium = &decodiumCqCallRx;
      }
    else if (kind == SeedLineKind::KnownCq)
      {
        jtdx = &jtdxCqRx;
        decodium = &decodiumCqRx;
      }

    out.dialHz = 0;
    QRegularExpressionMatch match = jtdx->match (line);
    if (!match.hasMatch ())
      {
        match = decodium->match (line);
        if (!match.hasMatch ())
          {
            return false;
          }
        out.dialHz = qRound64 (line.section (QLatin1Char (' '), 1, 1, QString::SectionSkipEmpty).toDouble () * 1e6);
      }

    QDate const date = logged_seed_line_date (match.captured (1));
    QTime const time = QTime::fromString (match.captured (2), QStringLiteral ("HHmmss"));
    out.when = QDateTime {date, time, QTimeZone::UTC};
    out.nutcText = match.captured (2);
    out.dtText = match.captured (3);
    out.freqText = match.captured (4);
    out.text = match.captured (5);
    out.grid = kind == SeedLineKind::KnownCq ? match.captured (6) : QString {};
    return true;
  }

  // Apre il log e si porta all'inizio della coda come facevano i raccoglitori:
  // seek a (dimensione - coda) e salto della riga a meta'.
  bool open_seed_log_tail (QFile& file, qint64 tailBytes)
  {
    if (!file.open (QIODevice::ReadOnly | QIODevice::Text))
      {
        return false;
      }
    if (tailBytes > 0 && file.size () > tailBytes)
      {
        file.seek (file.size () - tailBytes);
        file.readLine ();
      }
    return true;
  }

  void apply_known_cq_call_line (LoggedSeedLine const& line,
                                 QHash<QString, KnownCqCallSeed>& seeds,
                                 QDateTime const& nowUtc, int currentNutc)
  {
    qint64 const age = line.when.isValid () ? line.when.secsTo (nowUtc) : -1;
    if (!same_band (line.dialHz) || age < 0 || age > logged_seed_line_max_age_seconds (SeedLineKind::KnownCqCall))
      {
        return;
      }

    bool okDt = false;
    bool okFreq = false;
    bool okNutc = false;
    float const dt = line.dtText.toFloat (&okDt);
    float const freq = line.freqText.toFloat (&okFreq);
    int const nutc = line.nutcText.toInt (&okNutc);
    if (!okFreq || !okNutc)
      {
        return;
      }
    if (currentNutc > 0 && ft8_nutc_delta_seconds (currentNutc, nutc) <= 0)
      {
        return;
      }
    remember_known_cq_call_seed (seeds, line.text, freq, okDt ? dt : 0.0f, nutc);
  }

  void apply_known_cq_line (LoggedSeedLine const& line,
                            QHash<QString, KnownCqSeed>& seeds,
                            QDateTime const& nowUtc, int currentNutc)
  {
    qint64 const age = line.when.isValid () ? line.when.secsTo (nowUtc) : -1;
    if (!same_band (line.dialHz) || age < 0 || age > logged_seed_line_max_age_seconds (SeedLineKind::KnownCq))
      {
        return;
      }

    bool okDt = false;
    bool okFreq = false;
    bool okNutc = false;
    float const dt = line.dtText.toFloat (&okDt);
    float const freq = line.freqText.toFloat (&okFreq);
    int const nutc = line.nutcText.toInt (&okNutc);
    if (!okFreq || !okNutc)
      {
        return;
      }
    if (currentNutc > 0 && ft8_nutc_delta_seconds (currentNutc, nutc) <= 0)
      {
        return;
      }
    remember_known_cq_seed (seeds, line.text, line.grid, freq, okDt ? dt : 0.0f, nutc);
  }

  bool collect_known_cq_call_seeds_from_tail (QString const& path,
                                              QHash<QString, KnownCqCallSeed>& seeds,
                                              qint64 tailBytes,
                                              int currentNutc,
                                              QDateTime const& nowUtc)
  {
    QFile file {path};
    if (!open_seed_log_tail (file, tailBytes))
      {
        return false;
      }
    LoggedSeedLine parsed;
    while (!file.atEnd ())
      {
        QString const line = QString::fromLatin1 (file.readLine ()).trimmed ().toUpper ();
        if (match_logged_seed_line (SeedLineKind::KnownCqCall, line, parsed))
          {
            apply_known_cq_call_line (parsed, seeds, nowUtc, currentNutc);
          }
      }
    return true;
  }

  bool collect_known_cq_seeds_from_tail (QString const& path,
                                         QHash<QString, KnownCqSeed>& seeds,
                                         qint64 tailBytes,
                                         int currentNutc,
                                         QDateTime const& nowUtc)
  {
    QFile file {path};
    if (!open_seed_log_tail (file, tailBytes))
      {
        return false;
      }
    LoggedSeedLine parsed;
    while (!file.atEnd ())
      {
        QString const line = QString::fromLatin1 (file.readLine ()).trimmed ().toUpper ();
        if (match_logged_seed_line (SeedLineKind::KnownCq, line, parsed))
          {
            apply_known_cq_line (parsed, seeds, nowUtc, currentNutc);
          }
      }
    return true;
  }

  bool plausible_a7_message_token (QString const& token)
  {
    if (token == QStringLiteral ("CQ"))
      {
        return true;
      }
    if (token == QStringLiteral ("RRR") || token == QStringLiteral ("RR73")
        || token == QStringLiteral ("73"))
      {
        return true;
      }
    static QRegularExpression const reportRx {
      QStringLiteral (R"(^R?[+-]?\d{1,2}$)")
    };
    static QRegularExpression const gridRx {
      QStringLiteral (R"(^[A-R]{2}\d{2}$)")
    };
    if (reportRx.match (token).hasMatch () || gridRx.match (token).hasMatch ())
      {
        return true;
      }
    return plausible_hash_seed_token (token);
  }

  QString normalize_a7_logged_message (QString message)
  {
    static QRegularExpression const trailingMarksRx {QStringLiteral (R"((?:\s+(?:[\^*?#]+|A[78]))+$)")};
    message = message.trimmed ().toUpper ();
    message.remove (trailingMarksRx);
    message = message.simplified ();
    if (message.isEmpty () || message.size () > kDecodedChars
        || message.contains (QLatin1Char ('<')) || message.contains (QLatin1Char ('/')))
      {
        return {};
      }

    QStringList const words = message.split (QLatin1Char (' '), Qt::SkipEmptyParts);
    if (words.size () < 2 || words.size () > 4)
      {
        return {};
      }
    if (words.first () == QStringLiteral ("CQ"))
      {
        if (words.size () > 3 || !plausible_hash_seed_token (words.value (1)))
          {
            return {};
          }
        if (words.size () == 3
            && !four_char_grid_rx ().match (words.value (2)).hasMatch ())
          {
            return {};
          }
        return message;
      }
    if (!plausible_hash_seed_token (words.value (0))
        || !plausible_hash_seed_token (words.value (1)))
      {
        return {};
      }
    for (int index = 2; index < words.size (); ++index)
      {
        if (!plausible_a7_message_token (words.value (index)))
          {
            return {};
          }
      }
    return message;
  }

  int a7_message_seed_priority (QString const& message)
  {
    QStringList const words =
        message.split (QLatin1Char (' '), Qt::SkipEmptyParts);
    if (words.size () >= 3 && words.first () != QStringLiteral ("CQ"))
      {
        return 3;
      }
    if (words.size () >= 3 && words.first () == QStringLiteral ("CQ"))
      {
        return 2;
      }
    return 1;
  }

  void remember_a7_message_seed (QHash<QString, A7MessageSeed>& seeds,
                                 QString message, float freq, float dt, int nutc,
                                 int priority = 0)
  {
    message = normalize_a7_logged_message (message);
    if (message.isEmpty () || freq <= 0.0f || nutc <= 0)
      {
        return;
      }
    if (priority <= 0)
      {
        priority = a7_message_seed_priority (message);
      }
    auto it = seeds.find (message);
    if (it == seeds.end ())
      {
        seeds.insert (message, A7MessageSeed {message, freq, dt, nutc, 1, priority});
        return;
      }
    A7MessageSeed& seed = it.value ();
    seed.hits = std::min (seed.hits + 1, 16);
    seed.priority = std::max (seed.priority, priority);
    if (ft8_nutc_delta_seconds (nutc, seed.nutc) >= 0)
      {
        seed.freq = freq;
        seed.dt = dt;
        seed.nutc = nutc;
      }
  }

  bool a7_seed_is_directed_pair (A7MessageSeed const& seed)
  {
    QStringList const words =
        seed.message.split (QLatin1Char (' '), Qt::SkipEmptyParts);
    return seed.priority >= 4 && words.size () == 2;
  }

  void remember_a7_directed_pair_seeds (QHash<QString, A7MessageSeed>& seeds,
                                        QString const& normalizedMessage,
                                        float freq, float dt, int nutc)
  {
    QStringList const words =
        normalizedMessage.split (QLatin1Char (' '), Qt::SkipEmptyParts);
    if (words.size () < 3 || words.first () == QStringLiteral ("CQ"))
      {
        return;
      }

    QString const call1 = words.value (0);
    QString const call2 = words.value (1);
    if (call1 == call2 || call1.contains (QLatin1Char ('/'))
        || call2.contains (QLatin1Char ('/'))
        || !plausible_hash_seed_token (call1)
        || !plausible_hash_seed_token (call2))
      {
        return;
      }

    remember_a7_message_seed (seeds, call1 + QLatin1Char (' ') + call2,
                              freq, dt, nutc, 4);
    remember_a7_message_seed (seeds, call2 + QLatin1Char (' ') + call1,
                              freq, dt, nutc, 4);
  }

  void apply_a7_line (LoggedSeedLine const& line,
                      QHash<QString, A7MessageSeed>& seeds,
                      QDateTime const& nowUtc, int currentNutc)
  {
    constexpr int kMaxDecodeAgeSeconds = 75;
    qint64 const wallAge = line.when.isValid () ? line.when.secsTo (nowUtc) : -1;
    if (!same_band (line.dialHz) || wallAge < 0 || wallAge > logged_seed_line_max_age_seconds (SeedLineKind::A7))
      {
        return;
      }

    bool okDt = false;
    bool okFreq = false;
    bool okNutc = false;
    float const dt = line.dtText.toFloat (&okDt);
    float const freq = line.freqText.toFloat (&okFreq);
    int const nutc = line.nutcText.toInt (&okNutc);
    if (!okFreq || !okNutc)
      {
        return;
      }
    if (currentNutc > 0)
      {
        int const decodeAge = ft8_nutc_delta_seconds (currentNutc, nutc);
        if (decodeAge <= 0 || decodeAge > kMaxDecodeAgeSeconds)
          {
            return;
          }
      }
    QString const normalizedMessage = normalize_a7_logged_message (line.text);
    if (!normalizedMessage.startsWith (QStringLiteral ("CQ ")))
      {
        remember_a7_message_seed (seeds, normalizedMessage,
                                  freq, okDt ? dt : 0.0f, nutc);
      }
    remember_a7_directed_pair_seeds (seeds, normalizedMessage,
                                     freq, okDt ? dt : 0.0f, nutc);
  }

  bool collect_a7_message_seeds_from_tail (QString const& path,
                                           QHash<QString, A7MessageSeed>& seeds,
                                           qint64 tailBytes,
                                           int currentNutc,
                                           QDateTime const& nowUtc)
  {
    QFile file {path};
    if (!open_seed_log_tail (file, tailBytes))
      {
        return false;
      }
    LoggedSeedLine parsed;
    while (!file.atEnd ())
      {
        QString const line = QString::fromLatin1 (file.readLine ()).trimmed ().toUpper ();
        if (match_logged_seed_line (SeedLineKind::A7, line, parsed))
          {
            apply_a7_line (parsed, seeds, nowUtc, currentNutc);
          }
      }
    return true;
  }

  QStringList hash_seed_monthly_all_files ()
  {
    QStringList names;
    QDate const currentMonth = QDate::currentDate ();
    for (int i = kHashSeedPriorityMonths - 1; i >= 0; --i)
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

  QStringList hash_seed_external_path_entries ()
  {
    static QStringList const entries = [] {
      QStringList result;
      QSet<QString> seen;
      auto addEntry = [&] (QString const& path) {
        QString const trimmed = path.trimmed ();
        if (trimmed.isEmpty ())
          {
            return;
          }
        QString const absolute = QFileInfo {trimmed}.absoluteFilePath ();
        QString const clean = QDir::cleanPath (absolute);
        if (!clean.isEmpty () && !seen.contains (clean))
          {
            seen.insert (clean);
            result.append (clean);
          }
      };

      for (char const* name : {"DECODIUM_HASH_SEED_PATHS", "DECODIUM_EXTERNAL_LOG_DIRS"})
        {
          QString const value = qEnvironmentVariable (name).trimmed ();
          if (value.isEmpty ())
            {
              continue;
            }
          for (QString const& entry : value.split (QDir::listSeparator (), Qt::SkipEmptyParts))
            {
              addEntry (entry);
            }
        }
      return result;
    } ();
    return entries;
  }

  bool hash_seed_path_is_external_override (QString const& path)
  {
    QString const cleanPath = QDir::cleanPath (QFileInfo {path}.absoluteFilePath ());
    if (cleanPath.isEmpty ())
      {
        return false;
      }
    for (QString const& entry : hash_seed_external_path_entries ())
      {
        QFileInfo const info {entry};
        QString const cleanEntry = QDir::cleanPath (info.absoluteFilePath ());
        if (cleanEntry.isEmpty ())
          {
            continue;
          }
        if (info.isDir ())
          {
            if (cleanPath == cleanEntry || cleanPath.startsWith (cleanEntry + QLatin1Char ('/')))
              {
                return true;
              }
          }
        else if (cleanPath == cleanEntry)
          {
            return true;
          }
      }
    return false;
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
      if (!clean.isEmpty ())
        {
          seen.insert (clean);
          paths.append (clean);
        }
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

      auto addExternalEntry = [&] (QString const& path) {
        QFileInfo const info {path};
        if (info.isDir ())
          {
            QDir const dir {info.absoluteFilePath ()};
            addLogDir (dir.absolutePath (), true);
            addMonthlyAllTxt (dir.absolutePath (), true);
            for (QString const& child : {QStringLiteral ("WSJT-X"), QStringLiteral ("JTDX")})
              {
                QString const childPath = dir.filePath (child);
                addLogDir (childPath, true);
                addMonthlyAllTxt (childPath, true);
              }
            return;
          }
        addPath (path, true);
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
      for (QString const& path : hash_seed_external_path_entries ())
        {
          addExternalEntry (path);
        }
      return paths;
    }

  int hash_seed_path_priority (QString const& path)
  {
    QFileInfo const info {path};
    QString const cleanPath = QDir::cleanPath (path).toUpper ();
    QString const name = info.fileName ().toUpper ();
    int priority = 0;

      if (name == QStringLiteral ("CALL3.TXT"))
        {
          priority += 10;
      }
    if (name == QStringLiteral ("ALL.TXT")
        || name.endsWith (QStringLiteral ("_ALL.TXT")))
      {
        priority += 20;
      }

    if (cleanPath.contains (QStringLiteral ("/IU8LMC/DECODIUM/EMBEDDED-FT2/"))
        || decodium::hash_seed::path_in_own_data_dir (cleanPath, true))
      {
        priority += 20;
        if (name == QStringLiteral ("ALL.TXT"))
          {
            // Keep Decodium's live embedded ALL.TXT in the selected seed set.
            // It carries calls decoded during the current run, which lets later
            // type-2/hash messages resolve without waiting for another app log.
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
      if (hash_seed_path_is_external_override (path))
        {
          priority += 100;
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

  bool hash_seed_path_is_required_under_budget (QString const& path)
  {
    QFileInfo const info {path};
    QString const cleanPath = QDir::cleanPath (path).toUpper ();
    QString const name = info.fileName ().toUpper ();

    if ((cleanPath.contains (QStringLiteral ("/IU8LMC/DECODIUM/EMBEDDED-FT2/"))
         || decodium::hash_seed::path_in_own_data_dir (cleanPath, true))
        && name == QStringLiteral ("ALL.TXT"))
      {
        return true;
      }

    QString const currentMonthly =
      QDate::currentDate ().toString (QStringLiteral ("yyyyMM")).toUpper ()
      + QStringLiteral ("_ALL.TXT");
    return name == currentMonthly
           && (cleanPath.contains (QStringLiteral ("/JTDX/"))
               || cleanPath.contains (QStringLiteral ("/WSJT-X/")));
  }

  bool hash_seed_remaining_required_under_budget (QStringList const& paths,
                                                  int startIndex)
  {
    for (int i = startIndex; i < paths.size (); ++i)
      {
        if (hash_seed_path_is_required_under_budget (paths.at (i)))
          {
            return true;
          }
      }
    return false;
  }

  QStringList local_hash_seed_priority_paths (int maxFiles = 0)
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
        candidates.append ({path, hash_seed_path_priority (path), info.lastModified ()});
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

    if (maxFiles > 0 && candidates.size () > maxFiles)
      {
        candidates.erase (candidates.begin () + maxFiles, candidates.end ());
      }

    // HashSeedCallAccumulator keeps the most recently processed calls when it
    // trims. Process the selected set from lower to higher priority so current
    // monthly JTDX/WSJT-X logs win over older or generic sources.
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

  bool external_known_cq_seed_enabled ();
  bool external_known_cq_source_allowed (QString const& path);
  bool external_a7_seed_enabled ();

  HashSeedSnapshot collect_initial_hash_seed_snapshot ()
  {
    QElapsedTimer timer;
    timer.start ();
    HashSeedSnapshot snapshot;
    HashSeedCallAccumulator accumulator;
    QStringList const seedPaths =
      local_hash_seed_priority_paths (kHashSeedRefreshMaxFiles);
    for (int i = 0; i < seedPaths.size (); ++i)
      {
        QString const& path = seedPaths.at (i);
        if (hash_seed_shutdown_requested ())
          {
            break;
          }
        if (timer.elapsed () >= kHashSeedInitialSoftBudgetMs
            && !hash_seed_path_is_required_under_budget (path))
          {
            if (hash_seed_remaining_required_under_budget (seedPaths, i + 1))
              {
                continue;
              }
            break;
          }
        if (collect_hash_seed_calls_from_tail (path, accumulator))
          {
            ++snapshot.filesRead;
            snapshot.sources.append (hash_seed_source_label (path));
          }
        if (timer.elapsed () >= kHashSeedInitialSoftBudgetMs
            && !hash_seed_remaining_required_under_budget (seedPaths, i + 1))
          {
            break;
          }
      }
    snapshot.calls = accumulator.to_list ();
    snapshot.elapsedMs = timer.elapsed ();
    return snapshot;
  }

  // ---- Indice in RAM dei log dei semi ----
  //
  // Il refresh dei semi (ogni 10 s) riapriva ogni log e rianalizzava l'intera
  // coda di 2 MB quattro volte, anche quando il file non era cambiato: ~400 ms
  // per file su un Ryzen 9 5950X, mentre leggere quei 2 MB dal disco costa
  // ~1 ms. L'indice tiene in RAM le righe gia' analizzate con il loro offset,
  // legge dal disco solo i byte aggiunti e analizza solo le righe nuove.
  // L'uscita e' la stessa della lettura diretta dal file:
  //  - una riga entra se inizia dopo (dimensione - coda), come dopo seek +
  //    readLine;
  //  - i nominativi sono quelli di readAll in modo testo (ogni '\r' sparisce);
  //  - le espressioni vedono la riga come readLine + trimmed + toUpper;
  //  - l'ultima riga senza '\n' (scrittura in corso) si rianalizza ogni volta.
  // Le catture piu' vecchie dell'eta' massima del loro filtro si scartano: con
  // l'ora che avanza non lo passerebbero piu'. Un file piu' corto, o con gli
  // ultimi 64 byte gia' letti diversi, si ricostruisce da capo (Erase ALL.TXT,
  // file sostituito).
  // DECODIUM_FT8_SEED_LOG_INDEX=0 torna alla lettura diretta;
  // DECODIUM_FT8_SEED_LOG_INDEX_VERIFY=1 le esegue entrambe e confronta;
  // DECODIUM_FT8_SEED_LOG_INDEX_TRACE=1 scrive il costo di ogni refresh.
  struct SeedLogCaptures
  {
    std::unique_ptr<LoggedSeedLine> knownCqCall;
    std::unique_ptr<LoggedSeedLine> knownCq;
    std::unique_ptr<LoggedSeedLine> a7;
  };

  struct SeedLogLine
  {
    qint64 start {0};
    int tokenCount {0};
    // Allocate solo finche' la riga ha una cattura che puo' ancora passare
    // il filtro: le righe vecchie restano 24 byte piu' i loro nominativi.
    std::unique_ptr<SeedLogCaptures> captures;
  };

  // L'accumulatore dei nominativi tiene gli ultimi kHashSeedMaxCalls * 4
  // inseriti: di ogni file contano solo gli ultimi altrettanti, che bastano da
  // soli a riempirlo. Quelli prima non arriverebbero mai all'uscita.
  constexpr std::size_t kSeedLogMaxTokensPerFile =
      static_cast<std::size_t> (kHashSeedMaxCalls) * 4;

  struct SeedLogCollectTargets
  {
    HashSeedCallAccumulator* calls {nullptr};
    QHash<QString, KnownCqCallSeed>* knownCqCalls {nullptr};
    QHash<QString, KnownCqSeed>* knownCqs {nullptr};
    QHash<QString, A7MessageSeed>* a7 {nullptr};
  };

  class SeedLogFileIndex
  {
  public:
    explicit SeedLogFileIndex (qint64 window)
      : window_ {window}
    {
    }

    // Allinea l'indice al file. false se il file non si apre (indice svuotato)
    // o se e' stata chiesta la chiusura durante l'analisi.
    bool sync (QString const& path, QDateTime const& nowUtc)
    {
      lastReadBytes_ = 0;
      QFile file {path};
      if (!file.open (QIODevice::ReadOnly))
        {
          reset ();
          return false;
        }
      qint64 const size = file.size ();
      bool const appended = valid_ && size >= committed_
                            && size - committed_ <= window_
                            && fingerprint (file, committed_) == fingerprint_;
      if (!appended)
        {
          reset ();
          ++rebuilds_;
          if (size > window_)
            {
              qint64 const start = size - window_;
              if (!file.seek (start))
                {
                  reset ();
                  return false;
                }
              QByteArray const skipped = file.readLine ();
              committed_ = start + skipped.size ();
            }
          valid_ = true;
        }
      if (!file.seek (committed_))
        {
          reset ();
          return false;
        }
      QByteArray const fresh = file.read (std::max<qint64> (0, size - committed_));
      lastReadBytes_ = fresh.size ();
      size_ = committed_ + fresh.size ();
      qint64 pos = 0;
      int parsedLines = 0;
      for (;;)
        {
          qint64 const newline = fresh.indexOf ('\n', pos);
          if (newline < 0)
            {
              break;
            }
          if ((++parsedLines & 0x3ff) == 0 && hash_seed_shutdown_requested ())
            {
              reset ();
              return false;
            }
          SeedLogLine line;
          line.start = committed_ + pos;
          parse_line (fresh.mid (pos, newline - pos + 1), line, tokens_, &pool_);
          lines_.push_back (std::move (line));
          pos = newline + 1;
        }
      committed_ += pos;
      partialStart_ = committed_;
      partial_ = fresh.mid (pos);
      fingerprint_ = fingerprint (file, committed_);
      trim ();
      drop_unreachable_tokens ();
      prune_expired_captures (nowUtc);
      // Le righe piu' vecchie rimaste senza nominativi e senza catture non
      // danno piu' nulla a collect (): fuori anche loro.
      while (!lines_.empty () && lines_.front ().tokenCount == 0 && !lines_.front ().captures)
        {
          lines_.pop_front ();
        }
      compact_pool ();
      return true;
    }

    // Applica ai destinatari le righe che la lettura diretta di una coda di
    // `tailBytes` byte avrebbe visto (tailBytes <= finestra dell'indice).
    void collect (qint64 tailBytes, SeedLogCollectTargets const& targets,
                  QDateTime const& nowUtc, int currentNutc) const
    {
      bool const seeked = tailBytes > 0 && size_ > tailBytes;
      qint64 const lastExcluded = size_ - tailBytes;
      auto token = tokens_.cbegin ();
      for (SeedLogLine const& line : lines_)
        {
          if (!seeked || line.start > lastExcluded)
            {
              apply_line (line, token, targets, nowUtc, currentNutc);
            }
          token += line.tokenCount;
        }
      if (!partial_.isEmpty () && (!seeked || partialStart_ > lastExcluded))
        {
          std::deque<QString> partialTokens;
          SeedLogLine line;
          parse_line (partial_, line, partialTokens, nullptr);
          apply_line (line, partialTokens.cbegin (), targets, nowUtc, currentNutc);
        }
    }

    int rebuilds () const { return rebuilds_; }
    qint64 size () const { return size_; }
    qint64 lastReadBytes () const { return lastReadBytes_; }
    qint64 lineCount () const { return static_cast<qint64> (lines_.size ()); }

  private:
    // Con `pool` i nominativi uguali condividono la stessa stringa.
    static void parse_line (QByteArray const& raw, SeedLogLine& line,
                            std::deque<QString>& tokens, QSet<QString>* pool)
    {
      QByteArray textBytes = raw;
      textBytes.replace ("\r", "");
      textBytes = textBytes.toUpper ();
      QString const text = QString::fromLatin1 (textBytes.constData (), textBytes.size ());
      auto it = hash_seed_token_rx ().globalMatch (text);
      while (it.hasNext ())
        {
          QString const call = normalized_hash_seed_call (it.next ().captured (0));
          if (call.isEmpty ())
            {
              continue;
            }
          if (pool)
            {
              auto const known = pool->constFind (call);
              tokens.push_back (known != pool->cend () ? *known : *pool->insert (call));
            }
          else
            {
              tokens.push_back (call);
            }
          ++line.tokenCount;
        }

      QString const upperLine = QString::fromLatin1 (raw).trimmed ().toUpper ();
      LoggedSeedLine parsed;
      auto captures = std::make_unique<SeedLogCaptures> ();
      if (match_logged_seed_line (SeedLineKind::KnownCqCall, upperLine, parsed))
        {
          captures->knownCqCall = std::make_unique<LoggedSeedLine> (parsed);
        }
      if (match_logged_seed_line (SeedLineKind::KnownCq, upperLine, parsed))
        {
          captures->knownCq = std::make_unique<LoggedSeedLine> (parsed);
        }
      if (match_logged_seed_line (SeedLineKind::A7, upperLine, parsed))
        {
          captures->a7 = std::make_unique<LoggedSeedLine> (parsed);
        }
      if (captures->knownCqCall || captures->knownCq || captures->a7)
        {
          line.captures = std::move (captures);
        }
    }

    static void apply_line (SeedLogLine const& line,
                            std::deque<QString>::const_iterator token,
                            SeedLogCollectTargets const& targets,
                            QDateTime const& nowUtc, int currentNutc)
    {
      if (targets.calls)
        {
          for (int i = 0; i < line.tokenCount; ++i, ++token)
            {
              push_normalized_hash_seed_call (*targets.calls, *token);
            }
        }
      SeedLogCaptures const* captures = line.captures.get ();
      if (!captures)
        {
          return;
        }
      if (targets.knownCqCalls && captures->knownCqCall)
        {
          apply_known_cq_call_line (*captures->knownCqCall, *targets.knownCqCalls, nowUtc, currentNutc);
        }
      if (targets.knownCqs && captures->knownCq)
        {
          apply_known_cq_line (*captures->knownCq, *targets.knownCqs, nowUtc, currentNutc);
        }
      if (targets.a7 && captures->a7)
        {
          apply_a7_line (*captures->a7, *targets.a7, nowUtc, currentNutc);
        }
    }

    static bool expired (std::unique_ptr<LoggedSeedLine> const& capture, SeedLineKind kind,
                         QDateTime const& nowUtc)
    {
      // Il filtro scarta eta' < 0 o > massima; con l'ora che avanza una cattura
      // gia' oltre la massima (o senza data valida) non passera' piu'.
      return capture
             && (!capture->when.isValid ()
                 || capture->when.secsTo (nowUtc) > logged_seed_line_max_age_seconds (kind));
    }

    void prune_expired_captures (QDateTime const& nowUtc)
    {
      for (SeedLogLine& line : lines_)
        {
          SeedLogCaptures* captures = line.captures.get ();
          if (!captures)
            {
              continue;
            }
          if (expired (captures->knownCqCall, SeedLineKind::KnownCqCall, nowUtc))
            {
              captures->knownCqCall.reset ();
            }
          if (expired (captures->knownCq, SeedLineKind::KnownCq, nowUtc))
            {
              captures->knownCq.reset ();
            }
          if (expired (captures->a7, SeedLineKind::A7, nowUtc))
            {
              captures->a7.reset ();
            }
          if (!captures->knownCqCall && !captures->knownCq && !captures->a7)
            {
              line.captures.reset ();
            }
        }
    }

    // Toglie i nominativi delle righe piu' vecchie finche' ne restano almeno
    // kSeedLogMaxTokensPerFile (righe intere: mai meno di quelli che servono).
    void drop_unreachable_tokens ()
    {
      for (auto line = lines_.begin ();
           line != lines_.end () && tokens_.size () > kSeedLogMaxTokensPerFile; ++line)
        {
          std::size_t const count = static_cast<std::size_t> (line->tokenCount);
          if (count == 0)
            {
              continue;
            }
          if (tokens_.size () - count < kSeedLogMaxTokensPerFile)
            {
              break;
            }
          tokens_.erase (tokens_.begin (), tokens_.begin () + static_cast<std::ptrdiff_t> (count));
          line->tokenCount = 0;
        }
    }

    // Il pool cresce con ogni nominativo mai visto: quando ha molte piu' voci
    // di quelle ancora usate si ricostruisce dai nominativi rimasti.
    void compact_pool ()
    {
      if (static_cast<std::size_t> (pool_.size ()) <= 2 * tokens_.size () + 1024)
        {
          return;
        }
      QSet<QString> fresh;
      fresh.reserve (static_cast<qsizetype> (tokens_.size ()));
      for (QString const& token : tokens_)
        {
          fresh.insert (token);
        }
      pool_ = std::move (fresh);
    }

    void trim ()
    {
      if (size_ <= window_)
        {
          return;
        }
      qint64 const lastExcluded = size_ - window_;
      while (!lines_.empty () && lines_.front ().start <= lastExcluded)
        {
          for (int i = 0; i < lines_.front ().tokenCount; ++i)
            {
              tokens_.pop_front ();
            }
          lines_.pop_front ();
        }
    }

    static QByteArray fingerprint (QFile& file, qint64 end)
    {
      qint64 const length = std::min<qint64> (64, end);
      if (length <= 0 || !file.seek (end - length))
        {
          return {};
        }
      return file.read (length);
    }

    void reset ()
    {
      lines_.clear ();
      tokens_.clear ();
      pool_.clear ();
      partial_.clear ();
      fingerprint_.clear ();
      committed_ = 0;
      size_ = 0;
      partialStart_ = 0;
      valid_ = false;
    }

    qint64 window_;
    std::deque<SeedLogLine> lines_;
    std::deque<QString> tokens_;
    QSet<QString> pool_;
    QByteArray partial_;
    QByteArray fingerprint_;
    qint64 committed_ {0};
    qint64 size_ {0};
    qint64 partialStart_ {0};
    bool valid_ {false};
    int rebuilds_ {0};
    qint64 lastReadBytes_ {0};
  };

  struct SeedLogIndexState
  {
    std::mutex mutex;
    std::map<QString, std::unique_ptr<SeedLogFileIndex>> files;
  };

  SeedLogIndexState& seed_log_index_state ()
  {
    // Lasciato allocato fino all'uscita, come lo stato del worker dei semi.
    static SeedLogIndexState* state = new SeedLogIndexState;
    return *state;
  }

  bool seed_log_index_enabled ()
  {
    static bool const enabled = [] {
      QString const value =
          qEnvironmentVariable ("DECODIUM_FT8_SEED_LOG_INDEX").trimmed ().toLower ();
      return !(value == QStringLiteral ("0") || value == QStringLiteral ("false")
               || value == QStringLiteral ("no") || value == QStringLiteral ("off"));
    } ();
    return enabled;
  }

  // Una riga [HASHMETRIC] refresh_log_index a ogni refresh, con o senza indice.
  bool seed_log_index_trace_enabled ()
  {
    static bool const enabled =
        qEnvironmentVariableIntValue ("DECODIUM_FT8_SEED_LOG_INDEX_TRACE") > 0;
    return enabled;
  }

  bool seed_log_index_verify_enabled ()
  {
    static bool const enabled =
        qEnvironmentVariableIntValue ("DECODIUM_FT8_SEED_LOG_INDEX_VERIFY") > 0;
    return enabled;
  }

  template <typename Seed, typename Equal>
  bool same_seed_hash (QHash<QString, Seed> const& lhs, QHash<QString, Seed> const& rhs,
                       Equal equal)
  {
    if (lhs.size () != rhs.size ())
      {
        return false;
      }
    for (auto it = lhs.cbegin (); it != lhs.cend (); ++it)
      {
        auto const other = rhs.constFind (it.key ());
        if (other == rhs.cend () || !equal (it.value (), other.value ()))
          {
            return false;
          }
      }
    return true;
  }

  // Confronta, per un file, la lettura diretta con l'indice (stessa ora).
  bool verify_seed_log_index (QString const& path, SeedLogFileIndex const& index,
                              bool knownCq, bool a7, QDateTime const& nowUtc,
                              int currentNutc)
  {
    HashSeedCallAccumulator directCalls;
    HashSeedCallAccumulator indexCalls;
    QHash<QString, KnownCqCallSeed> directCqCalls, indexCqCalls;
    QHash<QString, KnownCqSeed> directCqs, indexCqs;
    QHash<QString, A7MessageSeed> directA7, indexA7;

    // La dimensione dall'handle aperto: quella della voce di directory puo'
    // restare indietro mentre un altro programma scrive il file.
    auto currentSize = [&path] {
      QFile file {path};
      return file.open (QIODevice::ReadOnly) ? file.size () : qint64 {-1};
    };
    qint64 const sizeBefore = currentSize ();

    collect_hash_seed_calls_from_tail (path, directCalls, kHashSeedRefreshTailBytes);
    if (knownCq)
      {
        collect_known_cq_call_seeds_from_tail (path, directCqCalls, kHashSeedRefreshTailBytes,
                                               currentNutc, nowUtc);
        collect_known_cq_seeds_from_tail (path, directCqs, kHashSeedRefreshTailBytes,
                                          currentNutc, nowUtc);
      }
    if (a7)
      {
        collect_a7_message_seeds_from_tail (path, directA7, kHashSeedRefreshTailBytes,
                                            currentNutc, nowUtc);
      }
    qint64 const sizeAfter = currentSize ();
    if (sizeBefore != index.size () || sizeAfter != index.size ())
      {
        // Il file e' cambiato fra l'indice e la lettura diretta: le due
        // letture hanno visto file diversi e il confronto non dice nulla.
        qInfo ().noquote () << "[SEEDINDEX] verify skipped file=" << QFileInfo {path}.fileName ()
                            << "index_size=" << index.size ()
                            << "size_before=" << sizeBefore << "size_after=" << sizeAfter;
        return true;
      }

    SeedLogCollectTargets targets;
    targets.calls = &indexCalls;
    if (knownCq)
      {
        targets.knownCqCalls = &indexCqCalls;
        targets.knownCqs = &indexCqs;
      }
    if (a7)
      {
        targets.a7 = &indexA7;
      }
    index.collect (kHashSeedRefreshTailBytes, targets, nowUtc, currentNutc);

    bool const sameCalls = directCalls.calls == indexCalls.calls;
    bool const sameCqCalls = same_seed_hash (directCqCalls, indexCqCalls,
        [] (KnownCqCallSeed const& a, KnownCqCallSeed const& b) {
          return a.call == b.call && a.freq == b.freq && a.dt == b.dt
                 && a.nutc == b.nutc && a.hits == b.hits;
        });
    bool const sameCqs = same_seed_hash (directCqs, indexCqs,
        [] (KnownCqSeed const& a, KnownCqSeed const& b) {
          return a.call == b.call && a.grid == b.grid && a.freq == b.freq
                 && a.dt == b.dt && a.nutc == b.nutc && a.hits == b.hits;
        });
    bool const sameA7 = same_seed_hash (directA7, indexA7,
        [] (A7MessageSeed const& a, A7MessageSeed const& b) {
          return a.message == b.message && a.freq == b.freq && a.dt == b.dt
                 && a.nutc == b.nutc && a.hits == b.hits && a.priority == b.priority;
        });
    bool const same = sameCalls && sameCqCalls && sameCqs && sameA7;
    qInfo ().noquote () << "[SEEDINDEX] verify"
                        << (same ? "same" : "DIFF")
                        << "file=" << QFileInfo {path}.fileName ()
                        << "calls=" << static_cast<qint64> (directCalls.calls.size ())
                        << "/" << static_cast<qint64> (indexCalls.calls.size ())
                        << "cq_calls=" << directCqCalls.size () << "/" << indexCqCalls.size ()
                        << "cq=" << directCqs.size () << "/" << indexCqs.size ()
                        << "a7=" << directA7.size () << "/" << indexA7.size ()
                        << "lines=" << index.lineCount ();
    return same;
  }

  HashContextRefresh collect_hash_context_refresh_snapshot (int currentNutc)
  {
    QElapsedTimer timer;
    timer.start ();
    HashContextRefresh refresh;
    refresh.currentNutc = currentNutc;
    refresh.dialHz = g_seedDialHz.load (std::memory_order_relaxed);
    refresh.seedKnownCqReplay = external_known_cq_seed_enabled ();
    refresh.seedExternalA7 = external_a7_seed_enabled ();

    bool const useIndex = seed_log_index_enabled ();
    SeedLogIndexState& indexState = seed_log_index_state ();
    std::unique_lock<std::mutex> indexLock {indexState.mutex, std::defer_lock};
    if (useIndex)
      {
        indexLock.lock ();
      }
    qint64 indexReadBytes = 0;
    qint64 indexLines = 0;
    int indexRebuilds = 0;
    int verifyFiles = 0;
    int verifyDiffs = 0;
    qint64 verifyMs = 0;
    // Il confronto della modalita' verifica non conta nel budget: altrimenti
    // il refresh si fermerebbe al primo file e gli altri non verrebbero
    // mai confrontati.
    auto budgetElapsed = [&timer, &verifyMs] { return timer.elapsed () - verifyMs; };

    HashSeedCallAccumulator accumulator;
    QStringList const seedPaths =
      local_hash_seed_priority_paths (kHashSeedRefreshMaxFiles);
    for (int i = 0; i < seedPaths.size (); ++i)
      {
        QString const& path = seedPaths.at (i);
        if (hash_seed_shutdown_requested ())
          {
            break;
          }
        if (budgetElapsed () >= kHashSeedRefreshSoftBudgetMs
            && !hash_seed_path_is_required_under_budget (path))
          {
            if (hash_seed_remaining_required_under_budget (seedPaths, i + 1))
              {
                continue;
              }
            break;
          }
        bool const wantKnownCq =
            refresh.seedKnownCqReplay && external_known_cq_source_allowed (path);
        QDateTime const nowUtc = QDateTime::currentDateTimeUtc ();
        if (useIndex)
          {
            std::unique_ptr<SeedLogFileIndex>& slot = indexState.files[path];
            if (!slot)
              {
                slot = std::make_unique<SeedLogFileIndex> (kHashSeedRefreshTailBytes);
              }
            int const rebuildsBefore = slot->rebuilds ();
            if (slot->sync (path, nowUtc))
              {
                SeedLogCollectTargets targets;
                targets.calls = &accumulator;
                if (wantKnownCq)
                  {
                    targets.knownCqCalls = &refresh.cqCallSeeds;
                    targets.knownCqs = &refresh.cqSeeds;
                  }
                if (refresh.seedExternalA7)
                  {
                    targets.a7 = &refresh.a7Seeds;
                  }
                slot->collect (kHashSeedRefreshTailBytes, targets, nowUtc, currentNutc);
                if (seed_log_index_verify_enabled ())
                  {
                    qint64 const verifyStart = timer.elapsed ();
                    ++verifyFiles;
                    if (!verify_seed_log_index (path, *slot, wantKnownCq,
                                                refresh.seedExternalA7, nowUtc,
                                                currentNutc))
                      {
                        ++verifyDiffs;
                      }
                    verifyMs += timer.elapsed () - verifyStart;
                  }
              }
            indexReadBytes += slot->lastReadBytes ();
            indexLines += slot->lineCount ();
            indexRebuilds += slot->rebuilds () - rebuildsBefore;
          }
        else
          {
            collect_hash_seed_calls_from_tail (path, accumulator, kHashSeedRefreshTailBytes);
            if (wantKnownCq)
              {
                collect_known_cq_call_seeds_from_tail (path, refresh.cqCallSeeds,
                                                       kHashSeedRefreshTailBytes,
                                                       currentNutc, nowUtc);
                collect_known_cq_seeds_from_tail (path, refresh.cqSeeds,
                                                  kHashSeedRefreshTailBytes,
                                                  currentNutc, nowUtc);
              }
            if (refresh.seedExternalA7)
              {
                collect_a7_message_seeds_from_tail (path, refresh.a7Seeds,
                                                    kHashSeedRefreshTailBytes,
                                                    currentNutc, nowUtc);
              }
          }
        ++refresh.filesRead;
        if (refresh.filesRead >= kHashSeedRefreshMaxFiles
            || (budgetElapsed () >= kHashSeedRefreshSoftBudgetMs
                && !hash_seed_remaining_required_under_budget (seedPaths, i + 1)))
          {
            break;
          }
      }

    if (useIndex)
      {
        // I log che non sono piu' fra i candidati (cambio di mese, file
        // spariti) lasciano la RAM.
        for (auto it = indexState.files.begin (); it != indexState.files.end ();)
          {
            if (seedPaths.contains (it->first))
              {
                ++it;
              }
            else
              {
                it = indexState.files.erase (it);
              }
          }
      }

    refresh.calls = accumulator.to_list ();
    refresh.elapsedMs = timer.elapsed ();
    if (seed_log_index_trace_enabled ()
        || (useIndex && (indexRebuilds > 0 || refresh.elapsedMs >= 100 || verifyFiles > 0)))
      {
        qInfo ().noquote () << "[HASHMETRIC] refresh_log_index"
                            << "mode=" << (useIndex ? "index" : "direct")
                            << "files=" << refresh.filesRead
                            << "candidates=" << seedPaths.size ()
                            << "read_bytes=" << indexReadBytes
                            << "rebuilds=" << indexRebuilds
                            << "lines=" << indexLines
                            << "elapsed_ms=" << refresh.elapsedMs
                            << "verify_ms=" << verifyMs
                            << "verify_files=" << verifyFiles
                            << "verify_diffs=" << verifyDiffs;
      }
    return refresh;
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
    HashSeedSnapshot initialPending;
    int initialPendingRemaining {0};
    qint64 lastRefreshStartMs {0};
    bool refreshRequested {false};
    bool refreshReady {false};
    int refreshNutc {0};
    HashContextRefresh refreshCompleted;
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
      QThread::currentThread ()->setObjectName (QStringLiteral ("FT8HashSeedWorker"));
      QThread::currentThread ()->setPriority (QThread::LowPriority);

      for (;;)
        {
          bool collectInitial = false;
          bool collectRefresh = false;
          int refreshNutc = 0;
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
                refreshNutc = state.refreshNutc;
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
              HashContextRefresh refresh =
                  collect_hash_context_refresh_snapshot (refreshNutc);
              std::lock_guard<std::mutex> lock {state.mutex};
              if (g_hashSeedWorkerGeneration == g_hashSeedGeneration.load (std::memory_order_acquire))
                {
                  state.refreshCompleted = std::move (refresh);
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
        qInfo ().noquote () << "[HASHLIFE] mode=FT8 shutdown_begin";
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
      qInfo ().noquote () << "[HASHLIFE] mode=FT8 shutdown_end elapsed_ms=" << shutdownTimer.elapsed ();
  }

  void start_ft8_pack77_hash_seed_collection_once ()
  {
    if (hash_seed_shutdown_requested () || !g_hashSeedWorkEnabled.load (std::memory_order_acquire))
      {
        return;
      }
    if (qEnvironmentVariableIntValue ("DECODIUM_DISABLE_FT8_HASH_LOG_REFRESH") > 0)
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
    state.workAvailable.notify_one ();
  }

  void apply_ready_ft8_pack77_hash_seed_collection ()
  {
    if (hash_seed_shutdown_requested ())
      {
        return;
      }
    bool haveCompletedSnapshot = false;
    int collectedCalls = 0;
    int collectedFiles = 0;
    qint64 collectionElapsedMs = 0;
    {
      HashSeedAsyncState& state = hash_seed_async_state ();
      std::lock_guard<std::mutex> lock {state.mutex};
      if (!state.initialApplied && state.initialReady)
        {
          state.initialPending = std::move (state.initialCompleted);
          state.initialReady = false;
          state.initialPendingRemaining = state.initialPending.calls.size ();
          state.initialApplied = true;
          collectedCalls = state.initialPending.calls.size ();
          collectedFiles = state.initialPending.filesRead;
          collectionElapsedMs = state.initialPending.elapsedMs;
          haveCompletedSnapshot = true;
        }
    }

    QElapsedTimer applyTimer;
    applyTimer.start ();
    int applied = 0;
    qint64 slowestCallMs = 0;
    while (applied < kHashSeedApplyBatchCalls
           && applyTimer.elapsed () < kHashSeedApplyBudgetMs)
      {
        QString call;
        {
          HashSeedAsyncState& state = hash_seed_async_state ();
          std::lock_guard<std::mutex> lock {state.mutex};
          if (!state.initialApplied || state.initialPendingRemaining <= 0)
            {
              break;
            }
          // Apply newest calls first; they are the useful ones for live traffic.
          call = state.initialPending.calls.at (--state.initialPendingRemaining);
        }
        QByteArray const field = call.toLatin1 ().leftJustified (13, ' ', true);
        qint64 const callStartMs = applyTimer.elapsed ();
        ftx_ft8_stage4_seed_hash_call_c (field.constData ());
        slowestCallMs = std::max (slowestCallMs,
                                  applyTimer.elapsed () - callStartMs);
        ++applied;
      }

    if (applied > 0)
      {
        HashSeedAsyncState& state = hash_seed_async_state ();
        std::lock_guard<std::mutex> lock {state.mutex};
        if (haveCompletedSnapshot || applyTimer.elapsed () >= 50
            || state.initialPendingRemaining == 0)
          {
            qInfo().noquote ()
                << "[HASHMETRIC] initial_seed_batch"
                << "collected=" << (haveCompletedSnapshot ? 1 : 0)
                << "collected_calls=" << collectedCalls
                << "collected_files=" << collectedFiles
                << "collection_ms=" << collectionElapsedMs
                << "applied=" << applied
                << "elapsed_ms=" << applyTimer.elapsed ()
                << "slowest_call_ms=" << slowestCallMs
                << "remaining=" << state.initialPendingRemaining;
          }
        if (state.initialPendingRemaining == 0)
          {
            state.initialPending = {};
          }
      }
  }

  bool external_known_cq_seed_enabled ()
  {
    QString const value =
        qEnvironmentVariable ("DECODIUM_FT8_SEED_KNOWN_CQ_REPLAY").trimmed ().toLower ();
    if (value.isEmpty ())
      {
        return true;
      }
    return value == QStringLiteral ("1")
           || value == QStringLiteral ("true")
           || value == QStringLiteral ("yes");
  }

  bool external_known_cq_source_allowed (QString const& path)
  {
    QFileInfo const info {path};
    QString const dir = info.absolutePath ();
    QString const name = info.fileName ();
    return dir.contains (QStringLiteral ("JTDX"), Qt::CaseInsensitive)
           || dir.contains (QStringLiteral ("WSJT-X"), Qt::CaseInsensitive)
           || dir.contains (QStringLiteral ("Decodium"), Qt::CaseInsensitive)
           || name.startsWith (QStringLiteral ("JTDX"), Qt::CaseInsensitive)
           || name == QStringLiteral ("ALL.TXT")
           || name == QStringLiteral ("all.txt")
           || name.endsWith (QStringLiteral ("_ALL.TXT"), Qt::CaseInsensitive);
  }

  bool stable_recent_known_cq_seed (KnownCqSeed const& seed, int currentNutc)
  {
    if (seed.hits < 4 || currentNutc <= 0)
      {
        return false;
      }
    int const age = ft8_nutc_delta_seconds (currentNutc, seed.nutc);
    return age > 0 && age <= 150 && std::fabs (seed.dt) <= 2.5f;
  }

  bool stable_recent_known_cq_call_seed (KnownCqCallSeed const& seed,
                                         int currentNutc)
  {
    if (seed.hits < 4 || currentNutc <= 0)
      {
        return false;
    }
    int const age = ft8_nutc_delta_seconds (currentNutc, seed.nutc);
    return age > 0 && age <= 150 && std::fabs (seed.dt) <= 2.5f;
  }

  bool external_a7_seed_enabled ()
  {
    QString const value =
        qEnvironmentVariable ("DECODIUM_FT8_SEED_A7_HINTS").trimmed ().toLower ();
    if (value.isEmpty ())
      {
        return true;
      }
    if (value == QStringLiteral ("0")
        || value == QStringLiteral ("false")
        || value == QStringLiteral ("no"))
      {
        return false;
      }
    return value == QStringLiteral ("1")
           || value == QStringLiteral ("true")
           || value == QStringLiteral ("yes");
  }

  void start_ft8_hash_context_refresh_from_recent_logs (int currentNutc)
  {
    if (hash_seed_shutdown_requested () || !g_hashSeedWorkEnabled.load (std::memory_order_acquire))
      {
        return;
      }
    if (qEnvironmentVariableIntValue ("DECODIUM_DISABLE_FT8_HASH_LOG_REFRESH") > 0)
      {
        return;
      }
    qint64 const nowMs = QDateTime::currentMSecsSinceEpoch ();
    HashSeedAsyncState& state = hash_seed_async_state ();
    std::lock_guard<std::mutex> lock {state.mutex};
    if (!g_hashSeedWorkEnabled.load (std::memory_order_acquire)) return;
    if (!state.initialApplied || state.initialPendingRemaining > 0)
      {
        return;
      }
    if (state.refreshRequested || state.refreshReady)
      {
        return;
      }
    if (state.lastRefreshStartMs > 0
        && nowMs - state.lastRefreshStartMs < kHashSeedRefreshIntervalMs)
      {
        return;
      }
    start_hash_seed_worker_locked (state);
    state.lastRefreshStartMs = nowMs;
    state.refreshNutc = currentNutc;
    state.refreshRequested = true;
    state.workAvailable.notify_one ();
  }

  void apply_ready_ft8_hash_context_refresh ()
  {
    if (hash_seed_shutdown_requested ())
      {
        return;
      }
    HashContextRefresh refresh;
    bool haveRefresh = false;
    {
      HashSeedAsyncState& state = hash_seed_async_state ();
      std::lock_guard<std::mutex> lock {state.mutex};
      if (state.refreshReady)
        {
          refresh = std::move (state.refreshCompleted);
          state.refreshReady = false;
          haveRefresh = true;
        }
    }
    if (!haveRefresh)
      {
        return;
      }

    int const refreshCallCount = static_cast<int> (refresh.calls.size ());
    int const firstRefreshCall =
        std::max (0, refreshCallCount - kHashSeedRefreshApplyMaxCalls);
    for (int i = firstRefreshCall; i < refreshCallCount; ++i)
      {
        QString const& call = refresh.calls.at (i);
        QByteArray const field = call.toLatin1 ().leftJustified (13, ' ', true);
        ftx_ft8_stage4_seed_hash_call_c (field.constData ());
      }
    if (!same_band (refresh.dialHz))
      {
        return;
      }
    if (refresh.seedKnownCqReplay)
      {
        for (KnownCqSeed const& seed : refresh.cqSeeds)
          {
            if (!stable_recent_known_cq_seed (seed, refresh.currentNutc))
              {
                continue;
              }
            QByteArray const callField =
                seed.call.toLatin1 ().leftJustified (12, ' ', true);
            QByteArray const gridField =
                seed.grid.toLatin1 ().leftJustified (4, ' ', true);
            int const repeatCount = qBound (1, seed.hits, 4);
            for (int repeat = 0; repeat < repeatCount; ++repeat)
              {
                ftx_ft8_stage4_seed_known_cq_c (callField.constData (),
                                                gridField.constData (), seed.freq,
                                                seed.dt, seed.nutc);
              }
          }
        for (KnownCqCallSeed const& seed : refresh.cqCallSeeds)
          {
            if (!stable_recent_known_cq_call_seed (seed, refresh.currentNutc))
              {
                continue;
              }
            QByteArray const callField =
                seed.call.toLatin1 ().leftJustified (12, ' ', true);
            int const repeatCount = qBound (1, seed.hits, 4);
            for (int repeat = 0; repeat < repeatCount; ++repeat)
              {
                ftx_ft8_stage4_seed_known_cq_call_c (callField.constData (),
                                                     seed.freq, seed.dt, seed.nutc);
              }
          }
      }
    if (!refresh.seedExternalA7)
      {
        return;
      }
    QList<A7MessageSeed> a7SeedList = refresh.a7Seeds.values ();
	    std::sort (a7SeedList.begin (), a7SeedList.end (),
	               [&refresh] (A7MessageSeed const& lhs, A7MessageSeed const& rhs) {
                 if (lhs.priority != rhs.priority)
                   {
                     return lhs.priority > rhs.priority;
                   }
	                 int const lhsAge = refresh.currentNutc > 0
	                     ? ft8_nutc_delta_seconds (refresh.currentNutc, lhs.nutc)
	                     : 0;
                 int const rhsAge = refresh.currentNutc > 0
                     ? ft8_nutc_delta_seconds (refresh.currentNutc, rhs.nutc)
                     : 0;
                 if (lhsAge != rhsAge)
                   {
                     return lhsAge < rhsAge;
                   }
                 return lhs.hits > rhs.hits;
               });
    int seededA7 = 0;
    int insertedA7 = 0;
    int seededA7Pairs = 0;
	    for (A7MessageSeed const& seed : a7SeedList)
	      {
        if (seededA7 >= kExternalA7SeedLimit || insertedA7 >= kExternalA7InsertLimit)
	          {
	            break;
	          }
        bool const pairSeed = a7_seed_is_directed_pair (seed);
        if (pairSeed && seededA7Pairs >= kExternalA7PairSeedLimit)
          {
            continue;
          }
        int const jseq = std::abs ((seed.nutc / 5) % 2);
        QByteArray const messageField =
            seed.message.toLatin1 ().leftJustified (kDecodedChars, ' ', true);
        int const repeatCount = seed.priority >= 3 ? qBound (1, seed.hits, 3) : 1;
        int const allowedRepeats = std::min (repeatCount,
                                             kExternalA7InsertLimit - insertedA7);
        for (int repeat = 0; repeat < allowedRepeats; ++repeat)
          {
            ftx_ft8_a7_save_c (jseq, seed.dt, seed.freq, messageField.constData ());
          }
        insertedA7 += allowedRepeats;
        ++seededA7;
        if (pairSeed)
          {
            ++seededA7Pairs;
          }
      }
  }

  QString build_row (QString const& utcPrefix, int snr, float dt, float freq,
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
    QString row = QStringLiteral ("%1%2%3 ~  %4 %5")
        .arg (snr, 4)
        .arg (dt, 5, 'f', 1)
        .arg (qRound (freq), 5)
        .arg (QString::fromLatin1 (decodedLatin.constData (), decodedLatin.size ()))
        .arg (QString::fromLatin1 (annot.constData (), 2));
    if (!utcPrefix.isEmpty ())
      {
        row.prepend (utcPrefix);
      }
    return row;
  }

  QString normalized_call_token (QByteArray const& raw)
  {
    return QString::fromLatin1 (raw).trimmed ().toUpper ().remove (QLatin1Char {'<'})
        .remove (QLatin1Char {'>'});
  }

  QString base_call_token (QString const& call)
  {
    if (!call.contains (QLatin1Char {'/'}))
      {
        return call;
      }
    QString best;
    for (QString const& part : call.split (QLatin1Char {'/'}, Qt::SkipEmptyParts))
      {
        bool hasLetter = false;
        bool hasDigit = false;
        for (QChar const ch : part)
          {
            hasLetter = hasLetter || ch.isLetter ();
            hasDigit = hasDigit || ch.isDigit ();
          }
        if (hasLetter && hasDigit && part.size () > best.size ())
          {
            best = part;
          }
      }
    return best.isEmpty () ? call : best;
  }

  bool message_has_call (QString const& message, QString const& call)
  {
    if (call.isEmpty ())
      {
        return false;
      }
    QString const base = base_call_token (call);
    QString normalized = message.toUpper ();
    normalized.replace (QLatin1Char {'<'}, QLatin1Char {' '});
    normalized.replace (QLatin1Char {'>'}, QLatin1Char {' '});
    static QRegularExpression const split {QStringLiteral (R"([^A-Z0-9/]+)")};
    for (QString const& token : normalized.split (split, Qt::SkipEmptyParts))
      {
        if (token == call || token == base || base_call_token (token) == base)
          {
            return true;
          }
      }
    return false;
  }

  bool is_qso_exchange (QString const& message)
  {
    static QRegularExpression const exchange {
      QStringLiteral (R"((?:^|\s)(?:R?[+-]\d{1,2}|RRR|RR73|73)(?:\s|$))"),
      QRegularExpression::CaseInsensitiveOption
    };
    return exchange.match (message).hasMatch ();
  }

  QVector<decodium::ft8::DecodedEntry> build_entries (
      QString const& utcPrefix, decodium::ft8::DecodeRequest const& request, int nout,
      int const* snrs, float const* dts, float const* freqs,
      int const* naps, float const* quals, char const* decodeds)
  {
    QVector<decodium::ft8::DecodedEntry> entries;
    int const count = qBound (0, nout, kFt8MaxLines);
    entries.reserve (count);
    QString const myCall = normalized_call_token (request.mycall);
    QString const hisCall = normalized_call_token (request.hiscall);
    for (int i = 0; i < count; ++i)
      {
        decodium::ft8::DecodedEntry entry;
        entry.row = build_row (utcPrefix, snrs[i], dts[i], freqs[i], naps[i], quals[i],
                               decodeds, i);
        entry.message = decode_fallback (decodeds, i).trimmed ();
        entry.decodedText0.emplace (entry.row);
        entry.decodedText.emplace (QString {entry.row}.remove ("TU; "));
        entry.snr = snrs[i];
        entry.dt = dts[i];
        entry.audioFrequency = qRound (freqs[i]);
        entry.apType = naps[i];
        entry.quality = quals[i];
        entry.addressedToMe = message_has_call (entry.message, myCall);
        entry.fromActivePartner = message_has_call (entry.message, hisCall);
        entry.qsoExchange = is_qso_exchange (entry.message);
        entries.append (std::move (entry));
      }
    return entries;
  }

  void log_ft8_dsp_rollout_once ()
  {
    static std::once_flag once;
    std::call_once (once, [] {
      LOG_INFO ("FT8 DSP rollout active: stage=" << kFt8StableDspStage
                << " downsample=cpp subtract=cpp saved_subtractions=cpp async_core=cpp"
                << " (runtime baseline)");
    });
  }
}

decodium::prime8::RetryPlan decodium::prime8::plan (const ft8::DecodeRequest& request, bool enabled)
{
  // The embedded live decoder limits its first pass to depth 3. Its only
  // depth-4 pass is the OSD follow-up, which can also use subpass search.
  // A separate harvest after an ordinary depth-4 decode must not retry twice.
  bool const collect = enabled && request.nzhsym >= 50 && request.ndepth >= 4
      && (!request.subpass || request.osdFollowup) && !request.secondSearch
      && !request.cpuPressureLimited && !request.nagain && !request.ncontest
      && !request.superFoxEnabled && !request.emedelay
      && request.hasFreshAudio && request.audio.size () >= kFt8SampleCount;
  return {collect, collect && request.maxDecodeMs > 1500 ? 530 : 0};
}

namespace decodium
{
namespace ft8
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

FT8DecodeWorker::FT8DecodeWorker (QObject * parent)
  : QObject {parent}
{
}

void FT8DecodeWorker::markLatestDecodeSerial (quint64 serial)
{
  m_latestDecodeSerial.store (serial, std::memory_order_relaxed);
}

void FT8DecodeWorker::cancelCurrentDecode ()
{
  set_ft8_stage4_cancel (true);
}

void FT8DecodeWorker::beginShutdown ()
{
  m_shuttingDown.store (true, std::memory_order_relaxed);
  set_ft8_stage4_cancel (true);
}

void FT8DecodeWorker::decode (DecodeRequest const& request)
{
  QElapsedTimer totalTimer;
  totalTimer.start ();
  quint64 latestSerial = m_latestDecodeSerial.load (std::memory_order_relaxed);
  if (m_shuttingDown.load (std::memory_order_relaxed)
      || latestSerial == ~quint64(0)) // P0 1.0.404: scarta SOLO su invalidazione esplicita (mode/band change -> sentinel UINT64_MAX, o shutdown); il normale avanzamento di serial NON scarta piu' i pass per-slot. Fix lista FT8 vuota: il gate per-serial 1.0.399 scartava il fast/final pass quando l'early predecode dello slot successivo sovrascriveva latestSerial. Backstop mode/band intatto: cancelCurrentDecode + removePostedEvents purgano le code; harvest subpass non piu' speciale (anch'esso si ferma su invalidazione).
    {
      return;
    }
  bool const pressureLimitedRequest = request.cpuPressureLimited;
  // A live deadline is not evidence of CPU pressure.  Fast hosts must retain
  // their requested parallelism and decode profile; only the bridge's measured
  // pressure signal is allowed to reduce work for slower or overloaded hosts.
  int const effectiveRequestedThreadLimit =
      pressureLimitedRequest ? std::min (request.threadCount, 2) : request.threadCount;
  bool const labLowCpuFollowup = QStandardPaths::isTestModeEnabled ()
      && qEnvironmentVariableIntValue ("DECODIUM_LAB_LOWCPU_FT8_FOLLOWUP") > 0
      && pressureLimitedRequest && request.ndepth == 3;
  int const effectiveDepth =
      pressureLimitedRequest ? std::min (request.ndepth, labLowCpuFollowup ? 3 : 2) : request.ndepth;
  bool const effectiveApEnabled =
      !pressureLimitedRequest && request.lft8apon;
  decodium::decode::applyCurrentDecodeWorkerPriority ();
  int const reservedThreadLimit = decodium::decode::threadLimitWithUiReserve (effectiveRequestedThreadLimit);
  apply_decode_thread_limit (reservedThreadLimit);
  // omp_get_max_threads() is the ceiling configured for future regions, not
  // the number needed for this request.  Warming that ceiling here creates a
  // full 24-thread team even in LOW CPU. Retain the largest team actually
  // requested by this worker so a later smaller budget doesn't repeatedly
  // shrink and recreate OpenMP workers when profiles alternate.
  int const activeThreads = std::min (reservedThreadLimit, active_decode_thread_limit ());
  static thread_local int priorityTeamSize = 1;
  priorityTeamSize = std::max (priorityTeamSize, activeThreads);
  static bool const profilePriority = qEnvironmentVariableIntValue ("DECODIUM_FT8_PRIORITY_PROFILE") > 0;
  QElapsedTimer priorityTimer;
  if (profilePriority) priorityTimer.start ();
  decodium::decode::applyOpenMpDecodeWorkerPriority (priorityTeamSize);
  if (profilePriority)
    qInfo ().noquote () << "[FT8-PRIORITY-PROFILE] requested=" << activeThreads
                       << "team=" << priorityTeamSize
                       << "elapsed_us=" << priorityTimer.nsecsElapsed () / 1000;
  set_ft8_stage4_cancel (false);
  g_seedDialHz.store (request.primeDialHz, std::memory_order_relaxed);
  start_ft8_pack77_hash_seed_collection_once ();
  if (!pressureLimitedRequest)
    {
      start_ft8_hash_context_refresh_from_recent_logs (request.nutc);
    }
  log_ft8_dsp_rollout_once ();
  QElapsedTimer waitTimer;
  waitTimer.start ();
  QMutexLocker runtime_lock {&decodium::fortran::runtime_mutex ()};
  qint64 const waitMs = waitTimer.elapsed ();

  latestSerial = m_latestDecodeSerial.load (std::memory_order_relaxed);
  if (m_shuttingDown.load (std::memory_order_relaxed)
      || latestSerial == ~quint64(0)) // P0 1.0.404: scarta SOLO su invalidazione esplicita (mode/band change -> sentinel UINT64_MAX, o shutdown); il normale avanzamento di serial NON scarta piu' i pass per-slot. Fix lista FT8 vuota: il gate per-serial 1.0.399 scartava il fast/final pass quando l'early predecode dello slot successivo sovrascriveva latestSerial. Backstop mode/band intatto: cancelCurrentDecode + removePostedEvents purgano le code; harvest subpass non piu' speciale (anch'esso si ferma su invalidazione).
    {
      return;
    }
  if (decodium::ftx::band_left (m_dialHz, request.primeDialHz)) ftx_ft8_forget_band_c ();
  // Apply the immutable request only while owning the shared DSP runtime.
  // A queued GUI request must never change the gate of an in-flight decode.
  int const previousMyCallAp = ftx_ft8_ap_mycall_enabled_c ();
  bool const myCallApEnabled = effectiveApEnabled && request.apMyCallEnabled;
  ftx_ft8_set_ap_mycall_enabled_c (myCallApEnabled ? 1 : 0);
  auto const restoreMyCallAp = qScopeGuard ([previousMyCallAp] {
    ftx_ft8_set_ap_mycall_enabled_c (previousMyCallAp);
  });
  qint64 const hashPrepStartMs = totalTimer.elapsed ();
  qint64 initialHashPrepMs = 0;
  qint64 refreshHashPrepMs = 0;
  if (!pressureLimitedRequest)
    {
      qint64 const initialHashPrepStartMs = totalTimer.elapsed ();
      apply_ready_ft8_pack77_hash_seed_collection ();
      initialHashPrepMs = totalTimer.elapsed () - initialHashPrepStartMs;
      qint64 const refreshHashPrepStartMs = totalTimer.elapsed ();
      apply_ready_ft8_hash_context_refresh ();
      refreshHashPrepMs = totalTimer.elapsed () - refreshHashPrepStartMs;
      // Every seed call is applied directly and the pack77 context deliberately
      // persists across candidates and slots. Replaying the whole cache here is
      // redundant and, on Windows, can block the shared runtime for many seconds.
    }
  qint64 const hashPrepMs = totalTimer.elapsed () - hashPrepStartMs;
  if (hashPrepMs >= 50)
    {
      qInfo().noquote ()
          << "[HASHMETRIC] decode_prep"
          << "serial=" << request.serial
          << "total_ms=" << hashPrepMs
          << "initial_ms=" << initialHashPrepMs
          << "refresh_ms=" << refreshHashPrepMs
          << "replay=disabled";
    }
  // Keep the existing 530 ms reservation. Overlap helper startup with
  // Stage4 and never extend the main decode deadline for a late reply.
  bool const primeSyncEnabled = qEnvironmentVariable ("DECODIUM_FT8_PRIMESYNC_V19") != QStringLiteral ("0");
  auto const primePlan = prime8::plan (request, primeSyncEnabled);
  if (primePlan.collect)
    {
      if (!m_primeHelper) m_primeHelper = new prime8::RetryHelper (this);
      m_primeHelper->warm ();
    }
  int const primeSyncReserveMs = primePlan.reserveMs;
  ftx_ft8_stage4_set_deadline_ms_c (
      ft8_stage4_deadline_ms_from_now (request.maxDecodeMs - primeSyncReserveMs));
  // The promoted C++ Stage4 path still avoids the full JTDX ft8b subpass
  // engine, but a second candidate cycle with RX-frequency sensitivity 2
  // recovers repeatable JTDX-only decodes while staying under the existing
  // live deadline. Keep early and supplemental passes on the cheaper profile.
  constexpr bool effectiveLowThresholds {false};
  bool const effectiveSubpass {request.subpass};  // F0: era hardcoded false; ora pilotato dal toggle ft8SubpassHarvest
  bool const pressureConstrainedProfile =
      pressureLimitedRequest || request.threadCount <= 2;
  bool const fullLiveDecode =
      effectiveDepth >= 3
      && !request.supplemental
      && !pressureConstrainedProfile
      && request.maxDecodeMs >= 7000;
  int const effectiveCycles = fullLiveDecode ? 2 : 1;
  int const effectiveRxFreqSensitivity = fullLiveDecode ? 2 : 1;
  int const effectiveCandidateThin =
      pressureLimitedRequest ? std::min (qBound (1, request.ncandthin, 100), 20)
                             : qBound (1, request.ncandthin, 100);
  ftx_ft8_stage4_set_decode_options_c (effectiveLowThresholds ? 1 : 0,
                                       effectiveSubpass ? 1 : 0,
                                       effectiveCycles,
                                       effectiveRxFreqSensitivity,
                                       effectiveCandidateThin);
  // In the full live pass, request the Stage4 focused-window rescue without
  // promoting the whole-band decode to depth 4 or enabling global OSD.
  bool const fullLiveFocusedRescue = fullLiveDecode;
  bool const supplementalRequested =
      !pressureLimitedRequest
      && (request.supplemental || effectiveDepth >= 4 || fullLiveFocusedRescue);
  bool const osdSupplementalRequested =
      !pressureLimitedRequest
      && (request.supplemental || effectiveDepth >= 4);
  ftx_ft8_stage4_set_supplemental_c (supplementalRequested ? 1 : 0);
  ftx_ft8_stage4_set_superfox_options_c (request.superFoxEnabled ? 1 : 0,
                                         qBound (1, request.superFoxTolHz, 200));
  // Harvest subpass: dig FRESH (reset slot state, a7 preserved) so the
  // parallelized subpass re-scans for weak signals, not the deep residual.
  ftx_ft8_stage4_set_force_fresh_slot_c (effectiveSubpass ? 1 : 0);
  ftx_ft8_stage4_set_freqpart_c (effectiveSubpass ? 4 : 0);
  ftx_ft8_stage4_set_second_search_c (!request.secondSearch ? 0 : effectiveSubpass ? 2 : 1);
  // Harvest: detection piu' aggressiva (sweep S4) -> +mid-weak. Deep invariato.
  ftx_ft8_stage4_set_syncmin_scale_c (effectiveSubpass ? 0.55f : 1.0f);
  ftx_ft8_stage4_set_decode_syncmin_c (effectiveSubpass ? 2 : -1);
  // Turbo Feedback: estende belief-propagation a 50 iter (default 30).
  ftx_ft8_stage4_set_ldpc_max_iter_c (request.turboFeedbackEnabled ? 50 : 30);
  bool const wantOsd = !pressureLimitedRequest
                       && (request.osdFollowup
                           || (osdSupplementalRequested && effectiveDepth >= 3)
                           || request.neuralSyncEnabled);
  if (osdSupplementalRequested && request.ndepth >= 4)
    {
      ftx_ft8_stage4_set_ldpc_osd_c (3, 4);
    }
  else if (wantOsd)
    {
      ftx_ft8_stage4_set_ldpc_osd_c (3, 3);
    }
  else
    {
      ftx_ft8_stage4_set_ldpc_osd_c (-1, 0);
    }

  short int iwave[kFt8SampleCount] {};
  int const copyCount = std::min (static_cast<int>(request.audio.size ()), static_cast<int>(kFt8SampleCount));
  if (copyCount > 0)
    {
      std::copy_n (request.audio.constBegin (), copyCount, iwave);
    }

  int snrs[kFt8MaxLines] {};
  float dts[kFt8MaxLines] {};
  float freqs[kFt8MaxLines] {};
  int naps[kFt8MaxLines] {};
  float quals[kFt8MaxLines] {};
  signed char bits77[kFt8MaxLines * kBitsPerMessage] {};
  char decodeds[kFt8MaxLines * kDecodedChars] {};

  int nqsoprogress = qBound (0, request.nqsoprogress, 6);
  int nfqso = qBound (0, request.nfqso, 5000);
  int nftx = qBound (0, request.nftx, 5000);
  int nutc = qMax (0, request.nutc);
  int nfa = qBound (0, request.nfa, 5000);
  int nfb = qMax (nfa + 50, qBound (0, request.nfb, 5000));
  int nzhsym = qBound (41, request.nzhsym, 50);
  int ndepth = qBound (1, effectiveDepth, 4);
  float emedelay = request.emedelay;
  int ncontest = qBound (0, request.ncontest, 16);
  int nagain = request.nagain ? 1 : 0;
  int lft8apon = effectiveApEnabled ? 1 : 0;
  int ltry_a8 = (nzhsym == 50 || request.lmultift8 != 0) ? 1 : 0;
  int lapcqonly = request.lapcqonly ? 1 : 0;
  int napwid = qBound (0, request.napwid, 200);
  int ldiskdat = request.ldiskdat ? 1 : 0;
  int nout = 0;
  int const requestedDepth = ndepth;

  auto mycall = to_fortran_field (request.mycall, 12);
  auto hiscall = to_fortran_field (request.hiscall, 12);
  auto hisgrid = to_fortran_field (request.hisgrid, 6);

  QElapsedTimer decodeTimer;
  decodeTimer.start ();
  const bool traceDecodeLifecycle = QStandardPaths::isTestModeEnabled ()
      && qEnvironmentVariableIntValue ("DECODIUM_HASH_LIFECYCLE_DIAGNOSTICS") > 0;
  if (traceDecodeLifecycle)
    qInfo ().noquote () << "[HASHLIFE] mode=FT8 decoder_begin serial=" << request.serial;
  static std::atomic_bool labDecodeActionRequested {false};
  const bool labSwitchDecode = QStandardPaths::isTestModeEnabled ()
      && qEnvironmentVariableIntValue ("DECODIUM_LAB_SWITCH_DURING_FT8_DECODE") > 0;
  const bool labQuitDecode = QStandardPaths::isTestModeEnabled ()
      && qEnvironmentVariableIntValue ("DECODIUM_LAB_QUIT_DURING_FT8_DECODE") > 0;
  if ((labSwitchDecode || labQuitDecode) && !labDecodeActionRequested.exchange (true))
    {
      if (auto* app = QCoreApplication::instance ())
        QMetaObject::invokeMethod (app, [app, labSwitchDecode, labQuitDecode] {
          QTimer::singleShot (5, app, [app, labSwitchDecode, labQuitDecode] {
            if (labQuitDecode) {
              qInfo ().noquote () << "[HASHLIFE] lab_decoder_quit_requested";
              QCoreApplication::quit ();
            } else if (labSwitchDecode) {
              QObject* bridge = app->property ("decodiumHashLabBridge").value<QObject*> ();
              if (!bridge) return;
              qInfo ().noquote () << "[HASHLIFE] lab_decoder_switch_begin";
              QElapsedTimer switchTimer;
              switchTimer.start ();
              bool const changed = bridge->setProperty ("mode", QStringLiteral ("FT4"));
              qInfo ().noquote () << "[HASHLIFE] lab_decoder_switch_end ok=" << int (changed)
                                  << "mode=" << bridge->property ("mode").toString ()
                                  << "elapsed_ms=" << switchTimer.elapsed ();
              QTimer::singleShot (6000, bridge, [bridge] {
                bool const restored = bridge->setProperty ("mode", QStringLiteral ("FT8"));
                qInfo ().noquote () << "[HASHLIFE] lab_restore_end ok=" << int (restored)
                                    << "mode=" << bridge->property ("mode").toString ();
              });
            }
          });
        }, Qt::QueuedConnection);
    }
  prime8::Queue retry;
  auto capture10=std::make_unique<prime8::Capture10>();
  QScopedValueRollback<prime8::Capture10*> scoped10(prime8::active10,
     primePlan.collect && !request.ldiskdat && prime_profile::flag("DECODIUM_DIVERSITY10") ? capture10.get() : nullptr);
  {
    QScopedValueRollback<prime8::Queue*> capture (prime8::collecting, primePlan.collect ? &retry : nullptr);
    // The long searches take seconds, and find most of their rows in the first one.
    struct Early { FT8DecodeWorker* worker; quint64 serial; QString utc; }
        early {this, request.serial, format_decode_utc (request.nutc)};
    auto const clearEarly = qScopeGuard ([] { ftx_ft8_stage4_set_early_row_c (nullptr, nullptr); });
    if (request.ndepth >= 4 && nzhsym >= 50 && !request.ldiskdat && !request.nagain)
      ftx_ft8_stage4_set_early_row_c ([] (void* context, int snr, float dt, float hz, int nap, float quality, char const* text) {
        auto const& to = *static_cast<Early const*> (context);
        Q_EMIT to.worker->earlyRow (to.serial, build_row (to.utc, snr, dt, hz, nap, quality, text, 0));
      }, &early);
    ftx_ft8_async_decode_stage4_c (iwave, &nqsoprogress, &nfqso, &nftx, &nutc, &nfa, &nfb,
                                   &nzhsym, &ndepth, &emedelay, &ncontest, &nagain,
                                   &lft8apon, &ltry_a8, &lapcqonly, &napwid, mycall.constData (),
                                   hiscall.constData (), hisgrid.constData (), &ldiskdat,
                                   nullptr,
                                   &snrs[0], &dts[0], &freqs[0], &naps[0], &quals[0],
                                   &bits77[0], &decodeds[0], &nout);
  }
  // Search around the selected RX frequency after the ordinary full-slot decode.
  // Each corrected candidate is decoded by the existing FT8 FEC/CRC path.
  bool nearRx = false;
  for (int i = 0; i < nout; ++i)
    nearRx = nearRx || std::abs (freqs[i] - nfqso) <= 35.0f;
  bool const frequencyRecoveryEnabled = !qEnvironmentVariableIsSet ("DECODIUM_FT_FREQUENCY_RECOVERY")
      || qEnvironmentVariableIntValue ("DECODIUM_FT_FREQUENCY_RECOVERY") > 0;
  // PrimeSync: anche il recupero in frequenza resta fuori dalla riserva.
  int const recoveryDeadlineMs = request.maxDecodeMs > 0
      ? request.maxDecodeMs - primeSyncReserveMs
      : static_cast<int> (decodeTimer.elapsed ()) + 1800;
  if (frequencyRecoveryEnabled && !nearRx && nfqso >= nfa && nfqso <= nfb
      && request.audio.size () >= 162000 && nzhsym >= 50 && !request.supplemental && !request.secondSearch
      && recoveryDeadlineMs - decodeTimer.elapsed () >= 700)
    {
      if (request.maxDecodeMs <= 0)
        ftx_ft8_stage4_set_deadline_ms_c (ft8_stage4_deadline_ms_from_now (1800));
      std::vector<double> input (iwave, iwave + kFt8SampleCount);
      auto const hypotheses = FtxFrequencyRecovery::Search (input.data (), static_cast<int> (input.size ()),
                                                  false, nfqso, 6.0, 150.0, [] { return ftx_ft8_stage4_cancelled_c () != 0; });
      if (!hypotheses.empty () && ftx_ft8_stage4_cancelled_c () == 0
          && recoveryDeadlineMs - decodeTimer.elapsed () >= 400)
        {
          std::vector<FtxFrequencyRecovery::cplx> analytic;
          FtxFrequencyRecovery::Analytic (input.data (), static_cast<int> (input.size ()), analytic);
          std::vector<double> corrected (input.size ());
          std::vector<short> audio (input.size ());
          for (auto const& hypothesis : hypotheses)
            {
              if (recoveryDeadlineMs - decodeTimer.elapsed () < 300
                  || ftx_ft8_stage4_cancelled_c () != 0
                  || m_shuttingDown.load (std::memory_order_relaxed)
                  || m_latestDecodeSerial.load (std::memory_order_relaxed) == ~quint64(0)) break;
              FtxFrequencyRecovery::CorrectPhase (analytic, static_cast<int> (audio.size ()), hypothesis, false, corrected.data ());
              double peak = 1.0;
              for (double value : corrected) peak = std::max (peak, std::abs (value));
              double const scale = std::min (1.0, 32760.0 / peak);
              for (size_t i = 0; i < audio.size (); ++i)
                audio[i] = static_cast<short> (std::lround (corrected[i] * scale));
              int rs[kFt8MaxLines] {}, ra[kFt8MaxLines] {}, rn = 0;
              float rt[kFt8MaxLines] {}, rf[kFt8MaxLines] {}, rq[kFt8MaxLines] {};
              signed char rb[kFt8MaxLines * kBitsPerMessage] {};
              char rm[kFt8MaxLines * kDecodedChars] {};
              int lo = std::max (nfa, static_cast<int> (hypothesis.frequency - 35));
              int hi = std::min (nfb, static_cast<int> (hypothesis.frequency + 35));
              if (hi <= lo) continue;
              int rx = nfqso, tx = nftx, utc = nutc, half = nzhsym, depth = ndepth;
              int qso = nqsoprogress, contest = ncontest, again = nagain, ap = lft8apon;
              int a8 = ltry_a8, cq = lapcqonly, width = napwid, disk = ldiskdat;
              float delay = emedelay;
              ftx_ft8_async_decode_stage4_c (audio.data (), &qso, &rx, &tx, &utc, &lo, &hi,
                  &half, &depth, &delay, &contest, &again, &ap, &a8, &cq, &width,
                  mycall.constData (), hiscall.constData (), hisgrid.constData (), &disk, nullptr,
                  rs, rt, rf, ra, rq, rb, rm, &rn);
              for (int j = 0; j < rn && nout < kFt8MaxLines; ++j)
                {
                  bool duplicate = false;
                  for (int i = 0; i < nout; ++i)
                    if (std::abs (freqs[i] - rf[j]) <= 8.0f
                        && std::memcmp (decodeds + i * kDecodedChars, rm + j * kDecodedChars, kDecodedChars) == 0)
                      { duplicate = true; break; }
                  if (duplicate) continue;
                  snrs[nout] = rs[j]; dts[nout] = rt[j]; freqs[nout] = rf[j]; naps[nout] = ra[j]; quals[nout] = rq[j];
                  std::copy_n (rb + j * kBitsPerMessage, kBitsPerMessage, bits77 + nout * kBitsPerMessage);
                  std::copy_n (rm + j * kDecodedChars, kDecodedChars, decodeds + nout * kDecodedChars);
                  ++nout;
                }
            }
        }
    }
  if (primePlan.collect && !m_shuttingDown.load (std::memory_order_relaxed))
    {
      ftx_ft8_stage4_set_deadline_ms_c (0);
      int const remaining = request.maxDecodeMs > 0
          ? request.maxDecodeMs - int (decodeTimer.elapsed ()) - 30 : 1000;
      // The soft limit only determines whether we can merge into this batch.
      // In live operation, continue in the helper even with no spare time.
      prime8::recover (*m_primeHelper, *this, format_decode_utc (request.nutc).rightJustified (6, QLatin1Char ('0')),
                       request, retry, iwave, nfa, nfb, qBound (0, remaining, 1000),
                       nout, snrs, dts, freqs, naps, quals, bits77, decodeds, kFt8MaxLines);
    }
  qint64 const decodeMs = decodeTimer.elapsed ();
  if (traceDecodeLifecycle)
    qInfo ().noquote () << "[HASHLIFE] mode=FT8 decoder_end serial=" << request.serial
                        << "elapsed_ms=" << decodeMs << "invalidated="
                        << int (m_latestDecodeSerial.load (std::memory_order_relaxed) == ~quint64(0));

  // Chiude l'anello del governatore: quanto e' costato questo slot rispetto al
  // budget decide se le leve di sensibilita' restano concesse. Si registra solo
  // il cambio di stato, non ogni slot, altrimenti il log diventa illeggibile.
  // The harvest and the second search always take all the time they are given.
  if (!effectiveSubpass && !request.secondSearch
      && ftx_ft8_leve_adattive_aggiorna_c (static_cast<int> (decodeMs),
                                        request.maxDecodeMs,
                                        pressureLimitedRequest ? 1 : 0) != 0)
    {
      qInfo ().noquote ()
          << QStringLiteral ("[LEVE] sensibilita' %1: decode_ms=%2 budget=%3 pressione=%4")
                 .arg (ftx_ft8_leve_adattive_attive_c () ? QStringLiteral ("ACCESE")
                                                         : QStringLiteral ("spente"))
                 .arg (decodeMs)
                 .arg (request.maxDecodeMs)
                 .arg (pressureLimitedRequest ? 1 : 0);
    }

  ftx_ft8_stage4_set_deadline_ms_c (0);
  ftx_ft8_stage4_set_ldpc_osd_c (-1, 0);
  ftx_ft8_stage4_set_decode_options_c (0, 0, 1, 1, 100);
  ftx_ft8_stage4_set_supplemental_c (0);
  ftx_ft8_stage4_set_superfox_options_c (0, 0);
  ftx_ft8_stage4_set_ldpc_max_iter_c (30);

  latestSerial = m_latestDecodeSerial.load (std::memory_order_relaxed);
  if (m_shuttingDown.load (std::memory_order_relaxed)
      || latestSerial == ~quint64(0)) // P0 1.0.404: scarta SOLO su invalidazione esplicita (mode/band change -> sentinel UINT64_MAX, o shutdown); il normale avanzamento di serial NON scarta piu' i pass per-slot. Fix lista FT8 vuota: il gate per-serial 1.0.399 scartava il fast/final pass quando l'early predecode dello slot successivo sovrascriveva latestSerial. Backstop mode/band intatto: cancelCurrentDecode + removePostedEvents purgano le code; harvest subpass non piu' speciale (anch'esso si ferma su invalidazione).
    {
      return;
    }
  QString const utcPrefix = format_decode_utc (request.nutc);
  auto entries = build_entries (utcPrefix, request, nout, snrs, dts, freqs, naps, quals,
                                decodeds);
  QStringList rows;
  rows.reserve (entries.size ());
  for (auto const& entry : entries)
    {
      rows.append (entry.row);
    }
  if (request.neuralSyncEnabled)
    {
      // Stage4 OSD non espone counter; proxy: rapporto decodi vs cap di 5.
      double const score = wantOsd && !rows.isEmpty ()
          ? std::min (1.0, rows.size () / 5.0)
          : 0.0;
      Q_EMIT neuralSyncHit (score);
    }
  if (request.turboFeedbackEnabled)
    {
      // Counter LDPC iter non esposto via callback; proxy: 50 (cap turbo) se decodi presenti, 0 altrimenti.
      // Triggera LED Turbo Feedback (soglia >8 in DecodiumBridge::notifyTurboIterations).
      Q_EMIT turboIterations (rows.isEmpty () ? 0 : 50);
    }
  qint64 const totalMs = totalTimer.elapsed ();
  static std::atomic<qint64> lastMetricLogMs {0};
  if (decodium::logging::should_log_decode_metric (waitMs, decodeMs, totalMs, lastMetricLogMs))
    {
      qInfo().noquote()
          << QStringLiteral ("[DECODEMETRIC] mode=FT8 serial=%1 wait_ms=%2 decode_ms=%3 total_ms=%4 threads_req=%5 threads_active=%6 audio=%7 nout=%8 depth=%9 nfa=%10 nfb=%11 ap=%12 low=%13 subpass=%14 cycles=%15 requested_low=%16 requested_subpass=%17 requested_cycles=%18 requested_depth=%19 supplemental=%20 max_ms=%21 constrained=%22 hashprep_ms=%23 hashreplay=%24 candthin=%25 thread=0x%26 freqpart=%27 pressure_limited=%28 ap_storico=%29 ap_voci=%30 ap_msg=%31 ap_msgmem=%32 ap_msgok=%33 ap_mycall=%34")
                 .arg (request.serial)
                 .arg (waitMs)
                 .arg (decodeMs)
                 .arg (totalMs)
                 .arg (effectiveRequestedThreadLimit)
                 .arg (activeThreads)
                 .arg (request.audio.size ())
                 .arg (nout)
                 .arg (ndepth)
                 .arg (nfa)
                 .arg (nfb)
                 .arg (lft8apon)
                 .arg (effectiveLowThresholds ? 1 : 0)
                 .arg (effectiveSubpass ? 1 : 0)
                 .arg (effectiveCycles)
                 .arg (request.lowThresholds ? 1 : 0)
                 .arg (request.subpass ? 1 : 0)
                 .arg (request.nft8Cycles)
                 .arg (requestedDepth)
                 .arg (supplementalRequested ? 1 : 0)
                 .arg (request.maxDecodeMs)
                 .arg (pressureConstrainedProfile ? 1 : 0)
                 .arg (hashPrepMs)
                 .arg (0)
                 .arg (effectiveCandidateThin)
                 .arg (current_thread_id_hex ())
                 .arg (ftx_ft8_freqpart_bins_used_c ())
                 .arg (pressureLimitedRequest ? 1 : 0)
                 .arg (ftx_ft8_ap_storico_tentativi_c ())
                 .arg (decodium::apstorico::quante ())
                 .arg (ftx_ft8_ap_msg_tentativi_c ())
                 .arg (decodium::apstorico::quanti_messaggi ())
                 .arg (ftx_ft8_ap_msg_successi_c ())
                 .arg (myCallApEnabled ? 1 : 0);
    }
  Q_EMIT decodeReady (request.serial, rows);
  Q_EMIT decodedEntriesReady (request.serial, entries);
}

void FT8DecodeWorker::resetDecoderState ()
{
  ++primeSession;
  static bool const profileMode = qEnvironmentVariableIntValue ("DECODIUM_MODE_PROFILE") > 0;
  QElapsedTimer timer;
  if (profileMode) timer.start ();
  QMutexLocker runtime_lock {&decodium::fortran::runtime_mutex ()};
  qint64 const waitMs = profileMode ? timer.elapsed () : 0;
  ftx_ft8_stage4_reset_c ();
  if (profileMode)
    qInfo ().noquote () << "[FT8-RESET-PROFILE] wait_ms=" << waitMs
                        << "total_ms=" << timer.elapsed ();
}

}
}
