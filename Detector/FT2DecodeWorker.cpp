// -*- Mode: C++ -*-
#include "Detector/FT2DecodeWorker.hpp"
#include "PrimeShortSync.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <mutex>
#include <vector>

#include <QDateTime>
#include <QDebug>
#include <QElapsedTimer>
#include <QMutexLocker>
#include <QThread>

#include "Logger.hpp"
#include "commons.h"
#include "Detector/DecodeMetricLogging.hpp"
#include "Detector/FortranRuntimeGuard.hpp"
#include "Detector/FtxApStorico.hpp"
#include "Detector/FtxSlotClock.hpp"
#include "Detector/FtxResidualSearch.hpp"
#include "Detector/FtxStationBook.hpp"
#ifdef _OPENMP
#include <omp.h>
#endif
extern "C"
{
  int ftx_ft2_cpp_dsp_rollout_stage_c ();
  void ftx_ft2_async_decode_stage7_c (short const* iwave, int* nqsoprogress, int* nfqso,
                                      int* nfa, int* nfb, int* ndepth, int* ncontest,
                                      char const* mycall, char const* hiscall,
                                      int* snrs, float* dts, float* freqs, int* naps,
                                      float* quals, signed char* bits77, char* decodeds,
                                      int* nout);
  void ftx_ft2_stage7_set_cancel_c (int cancel);
  void ftx_ft2_set_second_search_c (int on);
  void ftx_ft2_set_time_c (long long ms);
  void ftx_ft2_set_window_end_c (long long sample);
  int ftx_ft2_message77_to_itone_c (signed char const* message77, int* itone);
  void ftx_subtract_ft2_c (float* dd, int const* itone, float f0, float dt);
  void ftx_ft2_set_ap_hash_cache_c (quint32 const* hashes, int count);  // 1.0.294 AP cache Fase 1
  void ftx_ft2_set_async_ib_range_c (int lo, int hi);                   // F3 finestra incrementale
  void ftx_ft2_set_async_expected_c (float f, int lo, int hi);          // F5 risposta attesa nel tempo
  int ftx_ft2_async_expected_esito_c (int* forzate, char* msg_out, int msg_cap);
  int ftx_ft2_ap_msg_tentativi_c ();   // tipo 8: messaggio intero atteso
  int ftx_ft2_ap_msg_successi_c ();
  int ftx_ft2_ap_msg_memoria_c ();
  int ftx_ft2_ap_msg_candidati_c ();
  int ftx_ft2_ap_soft_tentativi_c ();
  int ftx_ft2_ap_soft_successi_c ();
  unsigned long long ftx_ft2_drift_rescue_poll_c (unsigned long long last_seq,
                                                   char* msg_out, int msg_cap,
                                                   float* rate_out);
}

namespace
{
  constexpr int kFt2AsyncSampleCount {45000};
  constexpr int kFt2MaxLines {100};
  constexpr int kBitsPerMessage {77};
  constexpr int kDecodedChars {37};
  constexpr int kFt2SampleRate {12000};
  constexpr int kFt2Tones {103};
  constexpr int kFt2SignalSamples {kFt2Tones * 288};
  constexpr int kFt2StableDspStage {7};
  char constexpr kFt2DspStageEnv[] {"DECODIUM_FT2_CPP_DSP_STAGE"};
  [[maybe_unused]] constexpr int kMaxDecodeThreads {24};

  // 6 settembre 2026 -- log "in aria" del rescue del tasso di deriva FT2
  // (DECODIUM_FT2_DRIFT_SEARCH): niente a che fare col debug verboso
  // esistente (DECODIUM_FT2_STAGE7_DEBUG), sempre visibile nel diagnostic
  // log quando la funzione recupera davvero una decodifica.
  void log_ft2_drift_rescue_if_new ()
  {
    static std::atomic<unsigned long long> lastSeq {0};
    char msg[64] {};
    float rate = 0.0f;
    unsigned long long const seenSeq = lastSeq.load (std::memory_order_relaxed);
    unsigned long long const seq = ftx_ft2_drift_rescue_poll_c (seenSeq, msg, sizeof (msg), &rate);
    if (seq == seenSeq)
      {
        return;
      }
    lastSeq.store (seq, std::memory_order_relaxed);
    qInfo ().noquote ()
        << QStringLiteral ("[FT2-DRIFT-RESCUE] rate=%1Hz/s msg=\"%2\"")
               .arg (static_cast<double> (rate), 0, 'f', 2)
               .arg (QString::fromLatin1 (msg));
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

  QStringList build_rows (QString const& utcPrefix, char marker, int nout,
                          int const* snrs, float const* dts, float const* freqs,
                          int const* naps, float const* quals, char const* decodeds)
  {
    QStringList rows;
    rows.reserve (qBound (0, nout, kFt2MaxLines));
    for (int i = 0; i < qBound (0, nout, kFt2MaxLines); ++i)
      {
        rows << build_row (utcPrefix, marker, snrs[i], dts[i], freqs[i], naps[i], quals[i],
                           decodeds, i);
      }
    return rows;
  }

  int ft2_dsp_rollout_stage ()
  {
    QByteArray const raw = qgetenv (kFt2DspStageEnv);
    if (raw.isEmpty ())
      {
        return kFt2StableDspStage;
      }

    bool ok = false;
    int const parsed = raw.toInt (&ok);
    if (!ok)
      {
        return kFt2StableDspStage;
      }
    return std::max (0, std::min (7, parsed));
  }

  void set_ft2_stage7_cancel (bool cancel)
  {
    ftx_ft2_stage7_set_cancel_c (cancel ? 1 : 0);
  }

  void log_ft2_dsp_rollout_once ()
  {
    static std::once_flag once;
    std::call_once (once, [] {
      QByteArray const raw = qgetenv (kFt2DspStageEnv);
      int const stage = ft2_dsp_rollout_stage ();
      LOG_INFO ("FT2 DSP rollout active: stage=" << stage
                << " getcandidates=" << (stage >= 1 ? "cpp" : "fortran")
                << " sync2d=" << (stage >= 2 ? "cpp" : "fortran")
                << " bitmetrics=" << (stage >= 3 ? "cpp" : "fortran")
                << " downsample=" << (stage >= 4 ? "cpp" : "fortran")
                << " subtract=" << (stage >= 5 ? "cpp" : "fortran")
                << " ldpc=" << (stage >= 6 ? "cpp" : "fortran")
                << " orchestration=" << (stage >= 7 ? "cpp" : "fortran")
                << (raw.isEmpty ()
                    ? " (default)"
                    : std::string {" via "} + kFt2DspStageEnv + "=" + raw.constData ()));
    });
  }
}

namespace decodium
{
namespace ft2
{

// What the last windows gave: each signal with its place in the whole audio, so
// that a window can be freed also of those it holds only in part.
struct FT2DecodeWorker::Heard
{
  // The stations of the book call at the beginning of a slot: what they are looked for in is a
  // slot, from a little before it begins.
  static constexpr qint64 kSlotMs = 3750, kEarlyMs = 400;

  struct Decoded
  {
    qint64 start;
    QString text;
    ftx::SlotResidual::Signal signal;
  };
  std::vector<Decoded> decoded;
  qint64 end {-1};
  qint64 searched {-1};   // end of the last window searched again
  qint64 epoch {0};       // the time of the first sample of the audio, in ms; 0: not known
  qint64 booked {0};      // the last slot where the stations of the book were looked for

  // A window is asked for some time after its last sample came in, now more and now less. The
  // shortest delay is the good one; the clock of the sound card may drift. Much more than a delay
  // means that the clock has been set.
  void tell_time (qint64 now, qint64 audioEnd)
  {
    if (now <= 0) return;
    qint64 const seen = now - audioEnd * 1000 / kFt2SampleRate;
    epoch = epoch > 0 && seen - epoch < 300 ? std::min (epoch + 1, seen) : seen;
  }

  qint64 time_of (qint64 sample) const { return epoch + sample * 1000 / kFt2SampleRate; }
  static qint64 slot_before (qint64 time) { return (time + kEarlyMs) / kSlotMs * kSlotMs - kEarlyMs; }

  bool known (qint64 start, float hz, QString const& text) const
  {
    return std::any_of (decoded.begin (), decoded.end (), [&] (Decoded const& other) {
      return other.text == text && std::fabs (other.signal.hz - hz) <= 10.f
          && std::llabs (other.start - start) <= kFt2SampleRate * 6 / 10; });
  }

  void add (qint64 windowStart, int snr, float dt, float hz, signed char const* bits77, QString const& text)
  {
    std::vector<int> tones (kFt2Tones);
    if (!ftx_ft2_message77_to_itone_c (bits77, tones.data ())) return;
    Decoded const row {windowStart + std::llround ((dt + 0.5) * kFt2SampleRate), text, {std::move (tones), hz, 0.f, snr}};
    auto const same = std::find_if (decoded.begin (), decoded.end (), [&] (Decoded const& other) {
      return other.text == text && std::fabs (other.signal.hz - hz) <= 5.f && std::llabs (other.start - row.start) <= 600; });
    if (same != decoded.end ())
      {
        *same = row;
        return;
      }
    decoded.push_back (row);
    if (epoch <= 0) return;
    qint64 const time = time_of (row.start), slot = slot_before (time);
    std::string const message = text.toStdString ();
    ftx::ft2_book ().decoded (message, ftx::sender_of (message, bits77), hz, static_cast<float> (time - slot) / 1000.f, slot);
  }
};

FT2DecodeWorker::FT2DecodeWorker (QObject * parent)
  : QObject {parent}
  , m_heard {std::make_unique<Heard> ()}
{
}

FT2DecodeWorker::~FT2DecodeWorker () = default;

void FT2DecodeWorker::markLatestDecodeSerial (quint64 serial)
{
  m_latestDecodeSerial.store (serial, std::memory_order_relaxed);
}

void FT2DecodeWorker::setDecodeEnabled (bool enabled)
{
  m_decodeEnabled.store (enabled, std::memory_order_relaxed);
  if (!enabled)
    {
      m_latestDecodeSerial.store (~quint64(0), std::memory_order_relaxed);
      set_ft2_stage7_cancel (true);
    }
  else if (m_latestDecodeSerial.load (std::memory_order_relaxed) == ~quint64(0))
    {
      m_latestDecodeSerial.store (0, std::memory_order_relaxed);
      set_ft2_stage7_cancel (false);
    }
}

void FT2DecodeWorker::cancelCurrentDecode ()
{
  set_ft2_stage7_cancel (true);
}

void FT2DecodeWorker::beginShutdown ()
{
  m_shuttingDown.store (true, std::memory_order_relaxed);
  set_ft2_stage7_cancel (true);
}

// After a change of band the stations heard so far are not here any more.
void FT2DecodeWorker::leaveBand (qint64 dialHz)
{
  if (!decodium::ftx::band_left (m_dialHz, dialHz)) return;
  decodium::apstorico::azzera ();
  decodium::ftx::ft2_book ().forget ();
  if (m_sottrazione) m_sottrazione->reset ();
}

void FT2DecodeWorker::decodeAsync (AsyncDecodeRequest const& request)
{
  QElapsedTimer totalTimer;
  totalTimer.start ();
  if (m_shuttingDown.load (std::memory_order_relaxed)
      || !m_decodeEnabled.load (std::memory_order_relaxed))
    {
      return;
    }
  apply_decode_thread_limit (request.threadCount);
  int const activeThreads = active_decode_thread_limit ();
  set_ft2_stage7_cancel (false);
  log_ft2_dsp_rollout_once ();
  QElapsedTimer waitTimer;
  waitTimer.start ();
  QMutexLocker runtime_lock {&decodium::fortran::runtime_mutex ()};
  qint64 const waitMs = waitTimer.elapsed ();

  if (m_shuttingDown.load (std::memory_order_relaxed)
      || !m_decodeEnabled.load (std::memory_order_relaxed))
    {
      return;
    }

  leaveBand (request.dialHz);
  short int iwave[kFt2AsyncSampleCount] {};
  int const copyCount = std::min (static_cast<int>(request.audio.size ()), static_cast<int>(kFt2AsyncSampleCount));
  if (copyCount > 0)
    {
      std::copy_n (request.audio.constBegin (), copyCount, iwave);
    }

  int snrs[kFt2MaxLines] {};
  float dts[kFt2MaxLines] {};
  float freqs[kFt2MaxLines] {};
  int naps[kFt2MaxLines] {};
  float quals[kFt2MaxLines] {};
  signed char bits77[kFt2MaxLines * kBitsPerMessage] {};
  char decodeds[kFt2MaxLines * kDecodedChars] {};

  int nqsoprogress = qBound (0, request.nqsoprogress, 6);
  int nfqso = qBound (0, request.nfqso, 5000);
  int nfa = qBound (0, request.nfa, 5000);
  int nfb = qMax (nfa + 50, qBound (0, request.nfb, 5000));
  int ndepth = qMax (1, request.ndepth);
  int ncontest = qBound (0, request.ncontest, 16);
  int nout = 0;

  auto mycall = to_fortran_field (request.mycall, 12);
  auto hiscall = to_fortran_field (request.hiscall, 12);

  // 1.0.294 — AP cache Fase 1: passa lo snapshot hash28 (thread_local) prima del decode,
  // azzera subito dopo (così il decode() sincrono non eredita una cache stale).
  ftx_ft2_set_ap_hash_cache_c (request.apHashCache.constData (),
                               static_cast<int> (request.apHashCache.size ()));
  ftx_ft2_set_async_ib_range_c (request.ibLo, request.ibHi);
  ftx_ft2_set_async_expected_c (request.expectF, request.expectLo, request.expectHi);
  qint64 const now = request.utcMs > 0 ? request.utcMs : request.dispatchMs;
  ftx_ft2_set_time_c (now > 0 ? now : QDateTime::currentMSecsSinceEpoch ());
  ftx_ft2_set_window_end_c (request.audioEnd);
  QElapsedTimer decodeTimer;
  decodeTimer.start ();
  // FT2 asincrono F4 (DECODIUM_FT2_ASYNC_AVANTI=1): prima del decode si
  // tolgono dalla finestra i segnali gia' decodificati che vi entrano solo in
  // parte (Detector/Ft2AsyncSottrazione.hpp).
  static bool const f4Avanti = qEnvironmentVariableIntValue ("DECODIUM_FT2_ASYNC_AVANTI") == 1;
  if (f4Avanti && request.audioEnd >= kFt2AsyncSampleCount)
    {
      if (!m_sottrazione) m_sottrazione = std::make_unique<AsyncSottrazione> ();
      AsyncDecodeOut out;
      m_sottrazione->decodifica (iwave, request.audioEnd, out, [&] (short* iw, AsyncDecodeOut& o) {
        ftx_ft2_async_decode_stage7_c (iw, &nqsoprogress, &nfqso, &nfa, &nfb, &ndepth, &ncontest,
                                       mycall.data (), hiscall.data (), o.snrs, o.dts, o.freqs, o.naps,
                                       o.quals, o.bits77, o.decodeds, &o.nout);
      });
      nout = std::min (out.nout, kFt2MaxLines);
      std::copy_n (out.snrs, nout, snrs);
      std::copy_n (out.dts, nout, dts);
      std::copy_n (out.freqs, nout, freqs);
      std::copy_n (out.naps, nout, naps);
      std::copy_n (out.quals, nout, quals);
      std::copy_n (out.bits77, nout * kBitsPerMessage, bits77);
      std::copy_n (out.decodeds, nout * kDecodedChars, decodeds);
    }
  else
    {
      if (m_sottrazione) m_sottrazione->reset ();
      ftx_ft2_async_decode_stage7_c (iwave, &nqsoprogress, &nfqso, &nfa, &nfb,
                                     &ndepth, &ncontest, mycall.data (), hiscall.data (),
                                     &snrs[0], &dts[0], &freqs[0], &naps[0], &quals[0],
                                     &bits77[0], &decodeds[0], &nout);
    }
  qint64 const decodeMs = decodeTimer.elapsed ();
  if (request.expectHi >= request.expectLo)
    {
      // F5 in aria: la risposta e' uscita dal candidato atteso? "forzato" =
      // la ricerca normale non l'aveva proposto, quindi senza F5 mancava.
      int forzate = 0;
      char msg[64] {};
      int const righe = ftx_ft2_async_expected_esito_c (&forzate, msg, static_cast<int> (sizeof (msg)));
      if (righe > 0)
        {
          qInfo ().noquote ()
              << QStringLiteral ("[FT2-ATTESO] decodificata f=%1 forzato=%2 msg=\"%3\"")
                     .arg (static_cast<double> (request.expectF), 0, 'f', 0)
                     .arg (forzate > 0 ? 1 : 0)
                     .arg (QString::fromLatin1 (msg));
        }
    }
  ftx_ft2_set_async_ib_range_c (0, -1);
  ftx_ft2_set_async_expected_c (0.0f, 0, -1);
  ftx_ft2_set_ap_hash_cache_c (nullptr, 0);
  ftx_ft2_set_window_end_c (-1);
  log_ft2_drift_rescue_if_new ();

  if (m_shuttingDown.load (std::memory_order_relaxed)
      || !m_decodeEnabled.load (std::memory_order_relaxed))
    {
      return;
    }
  QString const utcPrefix = format_decode_utc (request.nutc);
  for (int i : prime_short::recovered)
    if (i >= 0 && i < nout)
      Q_EMIT primeRecovery (utcPrefix.isEmpty () ? QStringLiteral ("000000") : utcPrefix,
                            QStringLiteral ("[FT2] ") + decode_fallback (decodeds, i).trimmed (),
                            snrs[i], dts[i], qRound (freqs[i]), quals[i], false);
  qint64 const totalMs = totalTimer.elapsed ();
  static std::atomic<qint64> lastMetricLogMs {0};
  if (decodium::logging::should_log_decode_metric (waitMs, decodeMs, totalMs, lastMetricLogMs))
    {
      qInfo().noquote()
          << QStringLiteral ("[DECODEMETRIC] mode=FT2-async wait_ms=%1 decode_ms=%2 total_ms=%3 threads_req=%4 threads_active=%5 audio=%6 nout=%7 depth=%8 nfa=%9 nfb=%10 ap_cache=%11 thread=0x%12 ap_msg=%13 ap_msgok=%14 ap_msgmem=%15 ap_msgcand=%16 ap_soft=%17 ap_softok=%18")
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
                 .arg (request.apHashCache.size ())
                 .arg (current_thread_id_hex ())
                 .arg (ftx_ft2_ap_msg_tentativi_c ())
                 .arg (ftx_ft2_ap_msg_successi_c ())
                 .arg (ftx_ft2_ap_msg_memoria_c ())
                 .arg (ftx_ft2_ap_msg_candidati_c ())
                 .arg (ftx_ft2_ap_soft_tentativi_c ())
                 .arg (ftx_ft2_ap_soft_successi_c ());
    }
  Q_EMIT asyncDecodeReady (build_rows (utcPrefix, '~', nout, snrs, dts, freqs, naps, quals,
                                       decodeds));

  if (request.audioEnd < kFt2AsyncSampleCount) return;
  runtime_lock.unlock ();
  qint64 const windowStart = request.audioEnd - kFt2AsyncSampleCount;
  Heard& heard = *m_heard;
  if (request.audioEnd < heard.end)   // the audio has started again
    {
      heard.decoded.clear ();
      heard.searched = -1;
      heard.epoch = 0;
    }
  heard.end = request.audioEnd;
  heard.tell_time (now, request.audioEnd);
  heard.decoded.erase (std::remove_if (heard.decoded.begin (), heard.decoded.end (), [&] (Heard::Decoded const& row) {
    return row.start + kFt2SignalSamples <= windowStart; }), heard.decoded.end ());
  for (int i = 0; i < std::min (nout, kFt2MaxLines); ++i)
    {
      QString const text = decode_fallback (decodeds, i).simplified ();
      ftx::heard_calls ().add_message (text.toStdString (), bits77 + i * kBitsPerMessage);
      heard.add (windowStart, snrs[i], dts[i], freqs[i], bits77 + i * kBitsPerMessage, text);
    }
  if (request.secondSearch) searchAgain (request, static_cast<int> (decodeMs));
}

// Searches the window just decoded again with all its signals taken out and the
// noise weighted: see Detector/FtxResidualSearch.hpp. A transmission stays whole
// in the windows for 1.3 s, so there is no need to do it every time.
void FT2DecodeWorker::searchAgain (AsyncDecodeRequest const& request, int decodeMs)
{
  static constexpr ftx::NoiseWeight kSearches[] {{20, 800}, {5, 0}, {80, 200}};
  static constexpr int kEverySamples = kFt2SampleRate * 6 / 10;
  static constexpr int kLongestMs = 300;
  Heard& heard = *m_heard;
  if (heard.searched >= 0 && request.audioEnd - heard.searched < kEverySamples) return;
  // The next window waits for this one: a slow computer searches fewer times, or
  // none at all. A search costs a little less than the ordinary decode.
  int const searches = std::min (static_cast<int> (std::size (kSearches)), kLongestMs / std::max (1, decodeMs));
  if (searches < 1) return;
  heard.searched = request.audioEnd;

  QElapsedTimer timer;
  timer.start ();
  auto const stopped = [&] {
    return m_shuttingDown.load (std::memory_order_relaxed) || !m_decodeEnabled.load (std::memory_order_relaxed); };
  qint64 const windowStart = request.audioEnd - kFt2AsyncSampleCount;
  if (request.audio.size () < kFt2AsyncSampleCount) return;
  ftx::SlotResidual residual {std::vector<float> (request.audio.constBegin (), request.audio.constBegin () + kFt2AsyncSampleCount),
                              ftx_subtract_ft2_c};
  for (Heard::Decoded const& row : heard.decoded)
    if (row.start < request.audioEnd)
      {
        auto part = row.signal;
        part.start = static_cast<float> (row.start - windowStart) / kFt2SampleRate;
        residual.add (std::move (part));
      }
  if (!residual.refit (3, stopped)) return;

  std::vector<ftx::Sighting> const stations = findStations (request, residual.audio ());

  int snrs[kFt2MaxLines] {}, naps[kFt2MaxLines] {}, votes[kFt2MaxLines] {}, nout = 0;
  float dts[kFt2MaxLines] {}, freqs[kFt2MaxLines] {}, quals[kFt2MaxLines] {};
  signed char bits77[kFt2MaxLines * kBitsPerMessage] {};
  char decodeds[kFt2MaxLines * kDecodedChars] {};
  for (int search = 0; search < searches; ++search)
    {
      if (stopped ()) return;
      std::vector<short> const audio = residual.weighted (kSearches[search]);
      int rs[kFt2MaxLines] {}, ra[kFt2MaxLines] {}, rn = 0;
      float rt[kFt2MaxLines] {}, rf[kFt2MaxLines] {}, rq[kFt2MaxLines] {};
      signed char rb[kFt2MaxLines * kBitsPerMessage] {};
      char rm[kFt2MaxLines * kDecodedChars] {};
      // No guesses on the QSO under way: these rows cannot answer it.
      int nqsoprogress = 0, nfqso = qBound (0, request.nfqso, 5000);
      auto const hiscall = to_fortran_field ({}, 12);
      int nfa = qBound (0, request.nfa, 5000), nfb = qMax (nfa + 50, qBound (0, request.nfb, 5000));
      int ndepth = qBound (1, request.ndepth & 7, 3), ncontest = qBound (0, request.ncontest, 16);
      auto const mycall = to_fortran_field (request.mycall, 12);
      {
        QMutexLocker search_lock {&decodium::fortran::runtime_mutex ()};
        ftx_ft2_set_second_search_c (1);
        ftx_ft2_set_window_end_c (request.audioEnd);
        ftx_ft2_async_decode_stage7_c (audio.data (), &nqsoprogress, &nfqso, &nfa, &nfb, &ndepth, &ncontest,
                                       mycall.constData (), hiscall.constData (), rs, rt, rf, ra, rq, rb, rm, &rn);
        ftx_ft2_set_second_search_c (0);
        ftx_ft2_set_window_end_c (-1);
      }
      for (int i = 0; i < std::min (rn, kFt2MaxLines); ++i)
        {
          if (heard.known (windowStart + std::llround ((rt[i] + 0.5) * kFt2SampleRate), rf[i],
                           decode_fallback (rm, i).simplified ())) continue;
          int k = 0;
          while (k < nout && std::memcmp (decodeds + k * kDecodedChars, rm + i * kDecodedChars, kDecodedChars) != 0) ++k;
          if (k == nout)
            {
              if (nout == kFt2MaxLines) continue;
              ++nout;
              snrs[k] = rs[i]; dts[k] = rt[i]; freqs[k] = rf[i]; naps[k] = ra[i]; quals[k] = rq[i];
              std::copy_n (rb + i * kBitsPerMessage, kBitsPerMessage, bits77 + k * kBitsPerMessage);
              std::copy_n (rm + i * kDecodedChars, kDecodedChars, decodeds + k * kDecodedChars);
            }
          ++votes[k];
        }
    }
  if (stopped ()) return;

  int kept = 0;
  std::vector<std::string> senders;   // of the rows read now
  for (int k = 0; k < nout; ++k)
    {
      QString const text = decode_fallback (decodeds, k).simplified ();
      if (!ftx::heard_calls ().believe (text.toStdString (), bits77 + k * kBitsPerMessage, votes[k], naps[k],
                                        static_cast<double> (windowStart) / kFt2SampleRate + dts[k]))
        {
          qInfo ().noquote () << "[FT2AGAIN] waiting for a second sighting:" << text
                              << "snr=" << snrs[k] << "hz=" << qRound (freqs[k]);
          continue;
        }
      heard.add (windowStart, snrs[k], dts[k], freqs[k], bits77 + k * kBitsPerMessage, text);
      if (std::string const sender = ftx::sender_of (text.toStdString (), bits77 + k * kBitsPerMessage); !sender.empty ())
        senders.push_back (sender);
      snrs[kept] = snrs[k]; dts[kept] = dts[k]; freqs[kept] = freqs[k]; naps[kept] = naps[k]; quals[kept] = quals[k];
      std::copy_n (decodeds + k * kDecodedChars, kDecodedChars, decodeds + kept * kDecodedChars);
      ++kept;
    }
  for (ftx::Sighting const& seen : stations)
    {
      if (kept == kFt2MaxLines || heard.known (windowStart + std::llround (seen.start * kFt2SampleRate), seen.hz, QString::fromStdString (seen.message))) continue;
      // A station sends one message. The book does not look for the stations decoded in the slot,
      // but it looked at this window before these rows were read.
      if (std::find (senders.begin (), senders.end (), seen.sender) != senders.end ()) continue;
      snrs[kept] = static_cast<int> (std::lround (seen.snr)); dts[kept] = seen.start - 0.5f; freqs[kept] = seen.hz;
      naps[kept] = ftx::kStationBookType; quals[kept] = 1.f;
      std::fill_n (decodeds + kept * kDecodedChars, kDecodedChars, ' ');
      std::copy_n (seen.message.data (), std::min (seen.message.size (), static_cast<size_t> (kDecodedChars)), decodeds + kept * kDecodedChars);
      ++kept;
    }
  if (!kept) return;
  qInfo ().noquote () << QStringLiteral ("[FT2AGAIN] utc=%1 searches=%2 rows=%3 stations=%4 ms=%5")
      .arg (request.nutc).arg (searches).arg (kept).arg (stations.size ()).arg (timer.elapsed ());
  Q_EMIT asyncSecondSearchReady (build_rows (format_decode_utc (request.nutc), '~', kept, snrs, dts, freqs, naps, quals, decodeds),
                                 request.dispatchMs, request.session);
}

// The stations heard in the past that call in the slot of this window, if it holds a whole one
// that was not looked at yet. Seconds from the beginning of the window.
std::vector<ftx::Sighting> FT2DecodeWorker::findStations (AsyncDecodeRequest const& request, std::vector<float> const& window)
{
  static bool const enabled = qEnvironmentVariable ("DECODIUM_FT2_STATION_BOOK") != QStringLiteral ("0");
  static constexpr int kLongestMs = 250;
  Heard& heard = *m_heard;
  if (!enabled || heard.epoch <= 0) return {};
  qint64 const begin = heard.time_of (request.audioEnd - kFt2AsyncSampleCount);
  qint64 const slot = Heard::slot_before (begin + Heard::kEarlyMs), late = begin - slot;
  if (late > Heard::kEarlyMs || slot == heard.booked) return {};
  heard.booked = slot;

  QElapsedTimer timer;
  timer.start ();
  qint64 const shift = late * kFt2SampleRate / 1000, size = static_cast<qint64> (window.size ());
  std::vector<float> audio (window.size (), 0.f);
  std::copy (window.begin () + std::max<qint64> (0, -shift), window.end () - std::max<qint64> (0, shift),
             audio.begin () + std::max<qint64> (0, shift));
  ftx::BookSearch search {};
  search.low = static_cast<float> (qBound (0, request.nfa, 5000));
  search.high = static_cast<float> (qMax (request.nfa + 50, qBound (0, request.nfb, 5000)));
  search.last_start = static_cast<float> (size - kFt2SignalSamples) / kFt2SampleRate;
  search.places = 500;
  search.threads = std::max (1, active_decode_thread_limit ());
  search.now = slot;
  search.mine = request.mycall.trimmed ().toStdString ();
  search.stop = [&] {
    return m_shuttingDown.load (std::memory_order_relaxed) || !m_decodeEnabled.load (std::memory_order_relaxed)
        || timer.elapsed () > kLongestMs; };
  // Where the decoded signals are, by their samples. The clock is set again at every window: what
  // decoded () was told with the clock of another window may be tens of ms from here, and nobody is
  // looked for only within a quarter of a symbol of a decoded signal.
  qint64 const windowStart = request.audioEnd - kFt2AsyncSampleCount;
  for (Heard::Decoded const& row : heard.decoded)
    search.taken.push_back ({row.signal.hz, static_cast<float> (row.start - windowStart + shift) / kFt2SampleRate});
  std::vector<ftx::Sighting> result = ftx::ft2_book ().find (audio.data (), static_cast<int> (size), search);
  for (ftx::Sighting& seen : result) seen.start -= static_cast<float> (late) / 1000.f;
  return result;
}

void FT2DecodeWorker::decode (DecodeRequest const& request)
{
  QElapsedTimer totalTimer;
  totalTimer.start ();
  if (m_shuttingDown.load (std::memory_order_relaxed)
      || !m_decodeEnabled.load (std::memory_order_relaxed)
      || m_latestDecodeSerial.load (std::memory_order_relaxed) == ~quint64(0)) // P0 1.0.407: come FT8 1.0.404 - scarta SOLO su invalidazione esplicita (mode/band change -> sentinel UINT64_MAX) o shutdown; il normale avanzamento serial NON scarta piu' il pass sync weak-recovery (depth-20+AP) quando il worker e' in backlog su slot 3.75s. Solo lista+AP cache: sequencer/TX FT2 sono sul path async (decodeAsync) senza gate, intatti.
    {
      return;
    }
  apply_decode_thread_limit (request.threadCount);
  int const activeThreads = active_decode_thread_limit ();
  set_ft2_stage7_cancel (false);
  log_ft2_dsp_rollout_once ();
  QElapsedTimer waitTimer;
  waitTimer.start ();
  QMutexLocker runtime_lock {&decodium::fortran::runtime_mutex ()};
  qint64 const waitMs = waitTimer.elapsed ();

  if (m_shuttingDown.load (std::memory_order_relaxed)
      || !m_decodeEnabled.load (std::memory_order_relaxed)
      || m_latestDecodeSerial.load (std::memory_order_relaxed) == ~quint64(0)) // P0 1.0.407: come FT8 1.0.404 - scarta SOLO su invalidazione esplicita (mode/band change -> sentinel UINT64_MAX) o shutdown; il normale avanzamento serial NON scarta piu' il pass sync weak-recovery (depth-20+AP) quando il worker e' in backlog su slot 3.75s. Solo lista+AP cache: sequencer/TX FT2 sono sul path async (decodeAsync) senza gate, intatti.
    {
      return;
    }

  leaveBand (request.dialHz);
  short int iwave[kFt2AsyncSampleCount] {};
  int const copyCount = std::min (static_cast<int>(request.audio.size ()), static_cast<int>(kFt2AsyncSampleCount));
  if (copyCount > 0)
    {
      std::copy_n (request.audio.constBegin (), copyCount, iwave);
    }

  int snrs[kFt2MaxLines] {};
  float dts[kFt2MaxLines] {};
  float freqs[kFt2MaxLines] {};
  int naps[kFt2MaxLines] {};
  float quals[kFt2MaxLines] {};
  signed char bits77[kFt2MaxLines * kBitsPerMessage] {};
  char decodeds[kFt2MaxLines * kDecodedChars] {};

  int nqsoprogress = qBound (0, request.nqsoprogress, 6);
  int nfqso = qBound (0, request.nfqso, 5000);
  int nfa = qBound (0, request.nfa, 5000);
  int nfb = qMax (nfa + 50, qBound (0, request.nfb, 5000));
  int ndepth = qMax (1, request.ndepth);
  int ncontest = qBound (0, request.ncontest, 16);
  int nout = 0;

  auto mycall = to_fortran_field (request.mycall, 12);
  auto hiscall = to_fortran_field (request.hiscall, 12);

  // Sprint3-A - AP cache anche sul pass SYNC di fine slot (il weak-recovery
  // depth 4|16): stesso pattern del decodeAsync, azzerata subito dopo.
  ftx_ft2_set_ap_hash_cache_c (request.apHashCache.constData (),
                               static_cast<int> (request.apHashCache.size ()));
  // The window of a whole slot ends with it.
  ftx_ft2_set_time_c (1000LL * (request.nutc / 10000 * 3600 + request.nutc / 100 % 100 * 60 + request.nutc % 100) + 3750);
  QElapsedTimer decodeTimer;
  decodeTimer.start ();
  ftx_ft2_async_decode_stage7_c (iwave, &nqsoprogress, &nfqso, &nfa, &nfb,
                                 &ndepth, &ncontest, mycall.data (), hiscall.data (),
                                 &snrs[0], &dts[0], &freqs[0], &naps[0], &quals[0],
                                 &bits77[0], &decodeds[0], &nout);
  qint64 const decodeMs = decodeTimer.elapsed ();
  ftx_ft2_set_ap_hash_cache_c (nullptr, 0);
  log_ft2_drift_rescue_if_new ();

  if (m_shuttingDown.load (std::memory_order_relaxed)
      || !m_decodeEnabled.load (std::memory_order_relaxed)
      || m_latestDecodeSerial.load (std::memory_order_relaxed) == ~quint64(0)) // P0 1.0.407: come FT8 1.0.404 - scarta SOLO su invalidazione esplicita (mode/band change -> sentinel UINT64_MAX) o shutdown; il normale avanzamento serial NON scarta piu' il pass sync weak-recovery (depth-20+AP) quando il worker e' in backlog su slot 3.75s. Solo lista+AP cache: sequencer/TX FT2 sono sul path async (decodeAsync) senza gate, intatti.
    {
      return;
    }
  LOG_DEBUG ("FT2 decode completed: stage=" << ft2_dsp_rollout_stage ()
             << " nout=" << nout);
  QString const utcPrefix = format_decode_utc (request.nutc);
  for (int i : prime_short::recovered)
    if (i >= 0 && i < nout)
      Q_EMIT primeRecovery (utcPrefix.isEmpty () ? QStringLiteral ("000000") : utcPrefix,
                            QStringLiteral ("[FT2] ") + decode_fallback (decodeds, i).trimmed (),
                            snrs[i], dts[i], qRound (freqs[i]), quals[i], false);
  qint64 const totalMs = totalTimer.elapsed ();
  static std::atomic<qint64> lastMetricLogMs {0};
  if (decodium::logging::should_log_decode_metric (waitMs, decodeMs, totalMs, lastMetricLogMs))
    {
      qInfo().noquote()
          << QStringLiteral ("[DECODEMETRIC] mode=FT2 serial=%1 wait_ms=%2 decode_ms=%3 total_ms=%4 threads_req=%5 threads_active=%6 audio=%7 nout=%8 depth=%9 nfa=%10 nfb=%11 thread=0x%12 ap_msg=%13 ap_msgok=%14 ap_msgmem=%15 ap_msgcand=%16 ap_soft=%17 ap_softok=%18")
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
                 .arg (current_thread_id_hex ())
                 .arg (ftx_ft2_ap_msg_tentativi_c ())
                 .arg (ftx_ft2_ap_msg_successi_c ())
                 .arg (ftx_ft2_ap_msg_memoria_c ())
                 .arg (ftx_ft2_ap_msg_candidati_c ())
                 .arg (ftx_ft2_ap_soft_tentativi_c ())
                 .arg (ftx_ft2_ap_soft_successi_c ());
    }
  Q_EMIT decodeReady (request.serial, build_rows (utcPrefix, '~', nout, snrs, dts, freqs, naps,
                                                  quals, decodeds));
}

}
}
