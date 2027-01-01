#include "ThreadObject.hpp"
#include "PrimeSic.hpp"
#include <vector>
extern "C" bool prime29_ft2 (float*, int const*, float, float);
#include "PrimeShortSync.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdlib>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include <QByteArray>
#include <QRegularExpression>
#include <QString>

#include "commons.h"
#include "Detector/FtxFourTonePower.hpp"
#include "Detector/Ft2Cochannel.hpp"
#include "helper_functions.h"
#include "Modulator/FtxMessageEncoder.hpp"
#include "Detector/CallsignHash28.h"  // 1.0.294 — hash28 condiviso per AP cache
#include "Detector/FtxApStorico.hpp"   // tipo 8: il messaggio intero sentito due slot fa
#include "Detector/FtxResidualSearch.hpp"
#include "Detector/FtxShortFading.hpp"

// I 29 bit che dicono "il mittente e' questo nominativo" (Modulator/
// FtxMessageEncoder.cpp). FT2 usa lo stesso pack77 di FT8, quindi la stessa
// funzione vale per entrambi: qui i bit vanno poi mescolati con rvec.
extern "C" int ftx_ft8_ap_bits_mittente_c (char const* nominativo, int bits[29]);

namespace
{

// 1.0.294 — AP hashed-callsign cache Fase 1: snapshot per-thread degli hash28 dei
// call visti in banda, settato dal worker (ftx_ft2_set_ap_hash_cache_c) PRIMA del
// decode. Confronto post-decode: se una call del messaggio decodificato è in cache,
// il decode borderline (nharderror 49..60) viene promosso invece di scartato.
// Su Linux lo snapshot viene rilasciato con il thread; altrove mantiene la
// durata precedente per evitare problemi di teardown del runtime.
#if defined(__linux__)
thread_local std::vector<quint32> g_ft2ApHashCache;
#else
thread_local std::vector<quint32>& g_ft2ApHashCache = *new std::vector<quint32>;
#endif

// FT2 asincrono F3 — finestra incrementale del decode asincrono. Come in
// JTTY, a ogni giro si cercano solo gli inizi di frame che sono diventati
// completi dall'ultimo giro: il worker imposta l'intervallo di ibest (campioni
// a 1333,33 Hz dall'inizio della finestra) prima del decode e lo spegne dopo.
// hi < lo = spento: la ricerca resta quella di sempre, su tre segmenti. Il
// decoder e' a thread singolo, quindi thread_local basta.
thread_local int g_ft2AsyncIbLo = 0;
thread_local int g_ft2AsyncIbHi = -1;

// FT2 asincrono F5 — risposta attesa NEL TEMPO. In ASYMX si sa quando
// il corrispondente rispondera': dopo la fine della nostra trasmissione, piu'
// la sua latenza. Il chiamante indica frequenza e intervallo di ibest in cui
// deve cominciare la risposta; li' si prova un candidato esente dai cancelli
// del sincronismo, come lo "sticky retry" di JTTY. hi < lo = spento.
thread_local float g_ft2ExpectF = 0.0f;
thread_local int g_ft2ExpectLo = 0;
thread_local int g_ft2ExpectHi = -1;
thread_local bool g_ft2SecondSearch = false;
// Where the window ends in the received audio, in samples; -1: a window on its own.
thread_local long long g_ft2WindowEnd = -1;
std::atomic<int> g_ft2_expect_candidati {0};
// Esito dell'ultima decodifica di questo thread per la prova in aria di F5:
// righe uscite dal candidato atteso, e se quel candidato la ricerca normale
// non l'aveva trovato (forzato = guadagno vero di F5).
thread_local int g_ft2_expect_righe = 0;
thread_local int g_ft2_expect_forzate = 0;
DECODIUM_THREAD_OBJECT (std::string, g_ft2_expect_ultimo, {});

// Vero se almeno una call del messaggio decodificato è nella cache band-wide.
// USA ft2MessageCallHashes (CallsignHash28.h), IDENTICA al seed del bridge → match garantito.
inline bool ft2_decode_cache_confirmed (QByteArray const& message_fixed)
{
    if (g_ft2ApHashCache.empty ()) return false;
    QVector<quint32> const msgHashes =
        decodium::ft2MessageCallHashes (QString::fromLatin1 (message_fixed));
    for (quint32 const h : msgHashes)
        for (quint32 const c : g_ft2ApHashCache)
            if (h == c) return true;
    return false;
}

using Complex = std::complex<float>;
using fortran_charlen_t = size_t;

constexpr int kFt2MaxLines = 100;
constexpr int kFt2Bits = 77;
constexpr int kFt2Codeword = 174;
constexpr int kFt2Message91 = 91;
constexpr int kFt2DecodedChars = 37;
constexpr int kFt2OutlineChars = 80;
constexpr int kFt2NMax = 45000;
constexpr int kFt2Nd = 87;
constexpr int kFt2Ns = 16;
constexpr int kFt2Nn = kFt2Ns + kFt2Nd;
constexpr int kFt2Rows = 2 * kFt2Nn;
constexpr int kFt2Nsps = 288;
constexpr int kFt2NDown = 9;
constexpr int kFt2Nss = kFt2Nsps / kFt2NDown;
constexpr int kFt2NSeg = kFt2Nn * kFt2Nss;
constexpr int kFt2NdMax = kFt2NMax / kFt2NDown;
constexpr int kFt2MaxCand = 300;
constexpr int kFt2Nh1 = 1152 / 2;
constexpr float kFt2FsDown = 12000.0f / static_cast<float> (kFt2NDown);
constexpr float kFt2SnrFloor = -26.0f;
// Legacy FT2 uses a rounded 1333.33 samples/s when converting ibest -> dt.
constexpr float kFt2FreqDtScale = 1.0f / 1333.33f;
constexpr int kFt2FoxMax = 1000;

// ---------------------------------------------------------------------------
// DUMP DEGLI LLR (solo misura, spento senza DECODIUM_LLR_DUMP=<file>)
//
// Serve a separare il demodulatore dal decodificatore: Decodium produce gli
// LLR veri, con la sua sincronizzazione e su rumore vero, e il confronto fra
// decodificatori (min-sum, AP, liste, superldpc) si fa dopo, offline, sugli
// STESSI candidati. Formato e convenzioni: doc/superldpc/llr_dump.md.
//
// Un record per candidato, little-endian, 735 byte:
//   uint32  magic 0x4C4C5231 ("LLR1")
//   uint32  versione 1
//   double  inizio del ciclo, secondi UTC
//   float   frequenza Hz
//   float   DT s
//   float   punteggio di sync
//   uint8   esito (1 = decodificato, 0 = no)
//   uint8   messaggio 77 bit impacchettati in 10 byte (primo bit = bit 7 del
//           primo byte; zeri se l'esito e' 0)
//   float   llr[174] col segno del chiamante: POSITIVO = bit 1, come vuole
//           ftx_decode174_91_c (gli script di superldpc usano il segno opposto).
constexpr std::uint32_t kLlrDumpMagic = 0x4C4C5231u;
constexpr std::uint32_t kLlrDumpVersione = 1u;
constexpr size_t kLlrDumpRecord = 4 + 4 + 8 + 4 + 4 + 4 + 1 + 10 + 4 * 174;

// Il percorso si legge una volta sola: senza la variabile il dump non costa
// nulla, nemmeno una getenv per candidato.
inline char const* llr_dump_percorso ()
{
  static char const* const v = [] {
    char const* e = std::getenv ("DECODIUM_LLR_DUMP");
    return (e && e[0] != 0) ? e : nullptr;
  }();
  return v;
}

// Il file si apre alla prima scrittura e resta aperto. I decodificatori girano
// in parallelo, quindi la scrittura del record intero e' sotto lucchetto: un
// record non puo' finire spezzato dentro un altro.
std::mutex g_llr_dump_mutex;

void llr_dump_scrivi (double inizio_ciclo_utc, float freq_hz, float dt_s, float sync,
                      bool ok, signed char const* bits77, float const* llr174)
{
  char const* const percorso = llr_dump_percorso ();
  if (!percorso || !llr174)
    {
      return;
    }

  std::array<unsigned char, kLlrDumpRecord> rec {};
  size_t p = 0;
  auto metti = [&rec, &p] (void const* src, size_t n) {
    std::memcpy (rec.data () + p, src, n);
    p += n;
  };
  metti (&kLlrDumpMagic, 4);
  metti (&kLlrDumpVersione, 4);
  metti (&inizio_ciclo_utc, 8);
  metti (&freq_hz, 4);
  metti (&dt_s, 4);
  metti (&sync, 4);
  unsigned char const esito = ok ? 1u : 0u;
  metti (&esito, 1);
  std::array<unsigned char, 10> impacchettato {};
  if (ok && bits77)
    {
      for (int i = 0; i < kFt2Bits; ++i)
        {
          if (bits77[i])
            {
              impacchettato[static_cast<size_t> (i / 8)] |=
                  static_cast<unsigned char> (0x80u >> (i % 8));
            }
        }
    }
  metti (impacchettato.data (), impacchettato.size ());
  metti (llr174, 4 * static_cast<size_t> (kFt2Codeword));

  std::lock_guard<std::mutex> guardia {g_llr_dump_mutex};
  static std::FILE* const f = std::fopen (percorso, "ab");
  if (!f)
    {
      return;                     // percorso sbagliato: si tace, non si decodifica peggio
    }
  std::fwrite (rec.data (), 1, rec.size (), f);
  std::fflush (f);                // una misura interrotta deve lasciare i record gia' scritti
}

// L'ora di inizio del ciclo, in secondi UTC. In replay non e' l'ora della
// registrazione: serve a raggruppare i record di uno stesso ciclo.
inline double llr_dump_adesso_utc ()
{
  using namespace std::chrono;
  return duration_cast<microseconds> (system_clock::now ().time_since_epoch ()).count () / 1.0e6;
}

extern "C"
{
  void ftx_getcandidates2_c (float const* dd, float fa, float fb, float syncmin, float nfqso,
                             int maxcand, float* savg, float* candidate, int* ncand,
                             float* sbase);
  int ftx_ft2_sync_candidates_c (float const* dd, int nmax, float fa, float fb, int maxn,
                                 float* freq_out, float* score_out);
  void ftx_sync2d_c (Complex const* cd0, int np, int i0, Complex const* ctwk,
                     int itwk, float* sync);
  void ftx_sync2d_scan_c (Complex const* cd0, int np, int ibmin, int ibmax, int ibstp,
                          Complex const* ctwk, int itwk, float* sync_best, int* ibest);
  void ftx_ft2_bitmetrics_c (Complex const* cd, float* bitmetrics, int* badsync);
  int ftx_ft2_costas_peak_c (Complex const*, int, int, int);
  int ftx_ft2_primesync_peak_c (Complex const*, int, int, int);
  void ftx_ft2_symbol_mags_c (Complex const* cd, float* mags);
  // Accumulo fra slot (DECODIUM_FT2_ACCUMULO): spettri di simbolo di una
  // finestra e bit-metrics dalla somma di piu' finestre (FtxBitmetrics.cpp).
  void ftx_ft2_symbol_spectra_c (Complex const* cd, Complex* cs_out, float* beta_out);
  // Metriche coerenti: fase stimata dai simboli di sincronismo, 206 righe
  // normalizzate (vedi FtxBitmetrics.cpp).
  void ftx_ft2_bitmetrics_coherent_c (Complex const* cd, float* rows_out);
  void ftx_ft2_bitmetrics_phase_iq_c (Complex const* cd, float* rows_out, float* linear_out, bool fitOffset, float* scores, float* quadrature, bool fixed);
  bool ftx_ft2_adaptive_carrier_c (float const*, float const*, float*);
  void ftx_ft2_phase_marginal_c (float const*, float const*, float, float*);
  void ftx_ft2_bicm_c (float const*, float const*, float*);
  void ftx_ft2_phase_weights_c (Complex const*, float const*, int, float*, float*, float*, float*);
  void ftx_ft2_joint_scores_c (Complex const*, float const*, int, float*, float*, float*, float*, float*, float*);
  int superldpc_extrinsic174_91_v2_c (float const*, int, int, int, float, float*);
  void ftx_ft2_drift_llr_c (float const*, float const*, float*);
  void ftx_ft2_timing_llr_c (float const*, float const*, float, float*);
  void ftx_ft2_local_noise_llr_c (float const*, float const*, float*);
  int ftx_ft2_clean_carriers_c (float*, int);
  void ftx_ft2_bitmetrics_accum_c (Complex const* cs, float const* beta, int nslot,
                                   float* bitmetrics);
  void ftx_ft2_bitmetrics_diag_c (Complex const* cd,
                                  float* bitmetrics_final,
                                  float* bitmetrics_base,
                                  float* bmet_eq_raw,
                                  float* bmet_eq,
                                  Complex* cd_eq,
                                  float* ch_snr,
                                  int* badsync,
                                  int* use_cheq,
                                  float* snr_min,
                                  float* snr_max,
                                  float* snr_mean,
                                  float* fading_depth,
                                  float* noise_var,
                                  float* noise_var_eq);
  void ftx_ft2_downsample_c (float const* dd, int* newdata, float f0, Complex* c);
  void ftx_subtract_ft2_c (float* dd, int const* itone, float f0, float dt);
  void ftx_ft2_reference_iq_c (int const*, float, float*, float*);
  void ftx_decode174_91_c (float const* llr, int Keff, int maxosd, int norder,
                           signed char const* apmask, signed char* message91, signed char* cw,
                           int* ntype, int* nharderror, float* dmin);
  // Sceglie la taratura del decoder: FT2 (0) o FT8 (1). E' thread_local e
  // resta impostata fino alla chiamata successiva, quindi va dichiarata
  // esplicitamente anche qui: un thread che avesse gia' decodificato FT8
  // lascerebbe altrimenti a FT2 le soglie larghe di FT8.
  void superldpc_set_ft8_mode_c (int on);
  // FT2 only: flipped-bit cap for the next decode calls of this thread
  // (0 = the mode default, 22). See ft2_max_hard_sync().
  void superldpc_set_ft2_max_hard_c (int n);
  int superldpc_is_available_c ();
  // 0 = decoder originale, 1 = superldpc SSE2 (CPU x86-64 senza AVX2),
  // 2 = superldpc AVX2/FMA o NEON: quello che usera' la prossima chiamata.
  int superldpc_active_tier_c ();
  // superldpc (Detector/superldpc/): stessa firma, backend AVX2/FMA su x86 o
  // NEON su ARM64. Ricade da solo su ftx_decode174_91_c se il backend SIMD
  // richiesto non e' disponibile o se Keff != 91.
  void superldpc_decode174_91_c (float const* llr, int Keff, int maxosd, int norder,
                                signed char const* apmask, signed char* message91, signed char* cw,
                                int* ntype, int* nharderror, float* dmin);
  // Versione a blocco: decodifica n candidati in una volta, cosi' il min-sum
  // riempie le corsie SIMD AVX2 o NEON invece di lasciarle inutilizzate.
  // llr e apmask sono [n][174] contigui, le uscite [n] o [n][...].

  void superldpc_decode174_91_batch_c (int n, float const* llr, signed char const* apmask,

                                      int Keff, int maxosd, int norder,

                                      signed char* message91, signed char* cw,

                                      int* ntype, int* nharderror, float* dmin);
  void ftx_twkfreq1_c (Complex const* ca, int const* npts, float const* fsample,
                       float const* a, Complex* cb);
  int ftx_ft2_message77_to_itone_c (signed char const* message77, int* itone_out);
  int ftx_encode174_91_message77_c (signed char const* message77, signed char* codeword_out);
}

template <typename T>
inline T& bm_at (T* bitmetrics, int row, int col)
{
  return bitmetrics[row + kFt2Rows * col];
}

QByteArray trim_right_spaces (QByteArray value)
{
  while (!value.isEmpty () && (value.back () == ' ' || value.back () == '\0'))
    {
      value.chop (1);
    }
  return value;
}

QByteArray fixed_latin1 (QString const& text, int width)
{
  QByteArray latin = text.left (width).toLatin1 ();
  if (latin.size () < width)
    {
      latin.append (QByteArray (width - latin.size (), ' '));
    }
  return latin;
}

QByteArray fixed_from_chars (char const* data, int width)
{
  return QByteArray (data, width);
}

QString qt_trimmed_string (char const* data, int width)
{
  return QString::fromLatin1 (trim_right_spaces (fixed_from_chars (data, width)));
}

bool is_ft2_ascii_digit (QChar const c)
{
  return c >= QLatin1Char ('0') && c <= QLatin1Char ('9');
}

bool is_ft2_ascii_letter (QChar const c)
{
  return c >= QLatin1Char ('A') && c <= QLatin1Char ('Z');
}

QString normalize_ft2_token (QString const& token)
{
  QString normalized = token.trimmed ().toUpper ();
  if (normalized.startsWith (QLatin1Char ('<')) && normalized.endsWith (QLatin1Char ('>'))
      && normalized.size () >= 3)
    {
      normalized = normalized.mid (1, normalized.size () - 2).trimmed ();
    }
  return normalized;
}

bool is_bracket_hash_token (QString const& token)
{
  QString const normalized = token.trimmed ().toUpper ();
  return normalized.startsWith (QLatin1Char ('<')) && normalized.endsWith (QLatin1Char ('>'))
      && normalized.size () >= 3;
}

bool is_plausible_ft2_call_no_slash (QString const& token)
{
  static QRegularExpression const call_re {
      QStringLiteral (
          "^(?:[A-Z]{1,4}[0-9]{1,4}[A-Z]{1,4}|[0-9]{1,2}[A-Z]{1,4}[0-9]{1,4}[A-Z]{1,4})$")
  };
  QString const normalized = normalize_ft2_token (token);
  return !normalized.isEmpty ()
      && normalized.size () >= 3
      && normalized.size () <= 11
      && call_re.match (normalized).hasMatch ();
}

bool is_short_ft2_affix (QString const& token)
{
  QString const normalized = normalize_ft2_token (token);
  if (normalized.isEmpty () || normalized.size () > 4)
    {
      return false;
    }

  bool has_letter = false;
  for (QChar const c : normalized)
    {
      if (!is_ft2_ascii_letter (c) && !is_ft2_ascii_digit (c))
        {
          return false;
        }
      has_letter = has_letter || is_ft2_ascii_letter (c);
    }
  return has_letter;
}

bool is_plausible_ft2_callsignish (QString const& token)
{
  if (is_bracket_hash_token (token))
    {
      return true;
    }

  QString const normalized = normalize_ft2_token (token);
  if (normalized.isEmpty ())
    {
      return false;
    }

  int const slash = normalized.indexOf (QLatin1Char ('/'));
  if (slash < 0)
    {
      return is_plausible_ft2_call_no_slash (normalized);
    }
  if (slash != normalized.lastIndexOf (QLatin1Char ('/')))
    {
      return false;
    }

  QString const left = normalized.left (slash);
  QString const right = normalized.mid (slash + 1);
  if (left.isEmpty () || right.isEmpty ())
    {
      return false;
    }

  bool const left_call = is_plausible_ft2_call_no_slash (left);
  bool const right_call = is_plausible_ft2_call_no_slash (right);
  if (left_call && right_call)
    {
      return true;
    }
  if (left_call && is_short_ft2_affix (right))
    {
      return true;
    }
  if (right_call && is_short_ft2_affix (left))
    {
      return true;
    }
  return false;
}

bool is_ft2_ack_token (QString const& token)
{
  return token == QStringLiteral ("RRR")
      || token == QStringLiteral ("RR73")
      || token == QStringLiteral ("73");
}

bool looks_like_ft2_free_text_callsign_ghost (QStringList const& words)
{
  static QRegularExpression const alnum_slash_re {
      QStringLiteral ("^[A-Z0-9/]+$")
  };

  int callsignish_tokens = 0;
  int implausible_callsignish_tokens = 0;
  for (QString const& raw_word : words)
    {
      QString const word = normalize_ft2_token (raw_word);
      if (word.isEmpty () || is_ft2_ack_token (word))
        {
          continue;
        }

      if (!alnum_slash_re.match (word).hasMatch ())
        {
          return false;
        }

      if (!word.contains (QRegularExpression {QStringLiteral ("[0-9/]")}))
        {
          return false;
        }

      ++callsignish_tokens;
      if (!is_plausible_ft2_callsignish (word))
        {
          ++implausible_callsignish_tokens;
        }
    }

  return callsignish_tokens >= 2 && implausible_callsignish_tokens > 0;
}

// FT2 type-4 decodes can map arbitrary base38 payloads into callsign-looking
// text. That is useful for genuine long/special calls, but it also lets random
// noise surface as bogus callsigns like "CAYOBTYZCV0". Reject only the clearly
// implausible type-4 forms so standard, contest, and hash-assisted traffic
// continue to pass untouched.
bool is_plausible_ft2_decoded_message (QByteArray const& decoded)
{
  QString const message = QString::fromLatin1 (decoded).trimmed ().toUpper ();
  if (message.isEmpty ())
    {
      return false;
    }

  decodium::txmsg::EncodedMessage const encoded =
      decodium::txmsg::encodeFt2 (message, true);
  if (!encoded.ok)
    {
      return false;
    }

  QStringList const words = message.split (QLatin1Char (' '), Qt::SkipEmptyParts);
  if (encoded.i3 == 0 && encoded.n3 == 0)
    {
      return !looks_like_ft2_free_text_callsign_ghost (words);
    }

  if (encoded.i3 != 4)
    {
      return true;
    }

  if (words.size () == 2 && words[0] == QStringLiteral ("CQ"))
    {
      return is_plausible_ft2_callsignish (words[1]);
    }

  if (words.size () == 2 || words.size () == 3)
    {
      if (!is_plausible_ft2_callsignish (words[0])
          || !is_plausible_ft2_callsignish (words[1]))
        {
          return false;
        }
      if (words.size () == 3 && !is_ft2_ack_token (words[2]))
        {
          return false;
        }
      return true;
    }

  return false;
}

extern "C" int ftx_ft2_message_is_plausible_c (char const decoded37[37])
{
  if (!decoded37)
    {
      return 0;
    }

  return is_plausible_ft2_decoded_message (QByteArray {decoded37, kFt2DecodedChars}) ? 1 : 0;
}

void fill_fixed_chars (char* dest, int width, QByteArray const& source)
{
  std::fill_n (dest, width, ' ');
  int const count = std::min (width, static_cast<int>(source.size ()));
  if (count > 0)
    {
      std::memcpy (dest, source.constData (), static_cast<size_t> (count));
    }
}

void fill_outline_row (char* dest, int snr, float dt, float freq,
                       QByteArray const& decoded_fixed, int nap)
{
  QString annot = QStringLiteral ("T ");
  if (nap != 0)
    {
      annot = QStringLiteral ("a%1").arg (nap).leftJustified (2, QLatin1Char {' '});
    }
  QByteArray const row = QStringLiteral ("%1%2%3 ~ %4 %5")
                             .arg (snr, 4)
                             .arg (dt, 5, 'f', 1)
                             .arg (static_cast<int> (std::lround (freq)), 5)
                             .arg (QString::fromLatin1 (decoded_fixed.constData (),
                                                        decoded_fixed.size ()))
                             .arg (annot)
                             .toLatin1 ();
  fill_fixed_chars (dest, kFt2OutlineChars, row);
}

std::string trim_block (char const* data, int width)
{
  int end = width;
  while (end > 0 && (data[end - 1] == ' ' || data[end - 1] == '\0'))
    {
      --end;
    }
  return std::string {data, data + end};
}

std::string format_ft2_decoded_text (std::string const& decoded, int nap, float qual,
                                     std::string* annot_out)
{
  std::string decoded_copy = decoded;
  std::string annot = "  ";
  if (nap != 0)
    {
      annot = "a" + std::to_string (nap);
      if (annot.size () < 2)
        {
          annot.push_back (' ');
        }
      else if (annot.size () > 2)
        {
          annot.resize (2);
        }
      if (qual < 0.17f && !decoded_copy.empty ())
        {
          decoded_copy.back () = '?';
        }
    }
  if (annot_out)
    {
      *annot_out = annot;
    }
  return decoded_copy;
}

std::string format_ft2_stdout_line (int nutc, int snr, float dt, float freq,
                                    std::string const& decoded, int nap, float qual)
{
  std::string annot;
  std::string const decoded_copy = format_ft2_decoded_text (decoded, nap, qual, &annot);

  std::ostringstream line;
  line << std::setfill ('0') << std::setw (6) << nutc
       << std::setfill (' ') << std::setw (4) << snr
       << std::fixed << std::setprecision (1) << std::setw (5) << dt
       << std::setw (5) << static_cast<int> (std::lround (freq))
       << " + " << ' ' << decoded_copy << ' ' << annot;
  return line.str ();
}

std::string format_ft2_decoded_file_line (int nutc, float sync, int snr, float dt, float freq,
                                          std::string const& decoded, int nap, float qual)
{
  std::string const decoded_copy = format_ft2_decoded_text (decoded, nap, qual, nullptr);

  std::ostringstream line;
  line << std::setfill ('0') << std::setw (6) << nutc
       << std::setfill (' ') << std::setw (4) << static_cast<int> (std::lround (sync))
       << std::setw (5) << snr
       << std::fixed << std::setprecision (1) << std::setw (6) << dt
       << std::fixed << std::setprecision (0) << std::setw (8) << freq
       << std::setw (4) << 0
       << "   " << decoded_copy << " FT2";
  return line.str ();
}

bool is_grid4 (std::string const& grid)
{
  if (grid.size () != 4)
    {
      return false;
    }
  return grid[0] >= 'A' && grid[0] <= 'R'
      && grid[1] >= 'A' && grid[1] <= 'R'
      && grid[2] >= '0' && grid[2] <= '9'
      && grid[3] >= '0' && grid[3] <= '9';
}

struct Ft2FoxEntry
{
  std::string callsign;
  std::string grid;
  int snr {0};
  int freq {0};
  int n30 {0};
};

struct Ft2EmitState
{
  int n30z {0};
  int nwrap {0};
  std::vector<Ft2FoxEntry> fox_entries;

  void reset ()
  {
    n30z = 0;
    nwrap = 0;
    fox_entries.clear ();
  }
};

QByteArray byte_bits_from_array (std::array<signed char, kFt2Bits> const& bits)
{
  QByteArray byte_bits (kFt2Bits, '\0');
  for (int i = 0; i < kFt2Bits; ++i)
    {
      byte_bits[i] = bits[static_cast<size_t> (i)] != 0 ? 1 : 0;
    }
  return byte_bits;
}

bool array_from_byte_bits (QByteArray const& byte_bits,
                           std::array<signed char, kFt2Bits>* bits_out)
{
  if (!bits_out || byte_bits.size () < kFt2Bits)
    {
      return false;
    }

  for (int i = 0; i < kFt2Bits; ++i)
    {
      char const value = byte_bits.at (i);
      (*bits_out)[static_cast<size_t> (i)] =
          static_cast<signed char> ((value == 1 || value == '1') ? 1 : 0);
    }
  return true;
}

decodium::txmsg::Decode77Context make_decode77_context (QString const& mycall,
                                                        QString const& hiscall)
{
  decodium::txmsg::Decode77Context context;
  context.setMyCall (mycall);
  context.setDxCall (hiscall);
  return context;
}

struct DecodePassResult
{
  bool primeLdpc {false};
  bool phaseAttempt {false};
  prime_short::Correction correction {};
  bool ok {false};
  bool stop_candidate {false};
  QByteArray message_fixed {QByteArray (kFt2DecodedChars, ' ')};
  std::array<signed char, kFt2Bits> bits {};
  int iaptype {0};
  int selected_pass {0};
  bool aligned {false};
  bool joint {false};
  int nharderror {-1};
  int maxosd {0};
  float dmin {0.0f};
};

enum Ft2SearchStatus
{
  kFt2SearchAccept = 0,
  kFt2SearchRejectSmax = 1,
  kFt2SearchRejectSegment1 = 2,
  kFt2SearchRejectFreq = 3,
  kFt2SearchRejectBadsync = 4,
  kFt2SearchRejectNsync = 5,
  kFt2SearchRejectGlance = 6
};

struct SegmentSearchTrace
{
  float smax {-99.0f};
  float smaxthresh {0.0f};
  float segment1_smax {-99.0f};
  float f1 {0.0f};
  int ibest {-1};
  int idfbest {0};
  int nsync {0};
  int badsync {0};
  int status {kFt2SearchRejectSmax};
};

struct ApSetup
{
  std::array<int, kFt2Codeword> apbits {};
  std::array<int, 28> apmy_ru {};
  std::array<int, 28> aphis_fd {};

  ApSetup ()
  {
    apbits.fill (0);
    apbits[0] = 99;
    apbits[29] = 99;
    apmy_ru.fill (0);
    aphis_fd.fill (0);
  }
};

struct Stage7State
{
  bool tweak_ready {false};
  bool symbol_ready {false};
  std::array<std::array<Complex, 2 * kFt2Nss>, 33> ctwk2 {};
  std::array<int, kFt2Bits> rvec {};
  std::array<int, 29> mcq {};
  std::array<int, 29> mcqru {};
  std::array<int, 29> mcqfd {};
  std::array<int, 29> mcqtest {};
  std::array<int, 29> mcqww {};
  std::array<int, 6> nappasses {};
  std::array<std::array<int, 5>, 6> naptypes {};
  std::array<float, kFt2Rows * 3> bm_avg {};
  int navg {0};
  float f_avg {0.0f};
  float dt_avg {0.0f};
  bool last_avg_decode_valid {false};
  int last_avg_navg {0};
  float last_avg_freq {0.0f};
  float last_avg_dt {0.0f};
  std::array<char, kFt2DecodedChars> last_avg_decoded {};

  // Accumulo fra slot (DECODIUM_FT2_ACCUMULO=1, spento di default). Una
  // tabella di stazioni, ciascuna con gli spettri di simbolo degli ultimi
  // slot in cui e' stata vista alla stessa frequenza e allo stesso dt. La
  // somma delle energie per ipotesi (ftx_ft2_bitmetrics_accum_c) vale +2,0 dB
  // a due slot e +3,9 a quattro (Monte Carlo, lab/tools/slot_accumulo.py).
  // Diverso da bm_avg qui sopra, che media le bit-metrics DOPO il max-log
  // di un solo candidato a pesi uguali.
  // 16 voci e non 4: in una chiamata la ricerca propone decine di candidati
  // di rumore con smax 1,3-1,6, e con quattro voci la stazione vera veniva
  // sfrattata nella stessa chiamata in cui era entrata (misurato sui WAV di
  // lab/ft2q). Lo sfratto va alla voce con lo smax piu' basso.
  static constexpr int kAccumuloVoci = 16;
  static constexpr int kAccumuloSlot = 8;
  struct AccumuloSlot
  {
    std::array<Complex, kFt2Nn * 4> cs {};
    float beta {0.0f};
    float smax {0.0f};
    long long call {0};
  };
  struct AccumuloVoce
  {
    bool valid {false};
    bool alignmentBlocked {false};
    bool jointBlocked {false};
    float f {0.0f};
    float dt {0.0f};
    long long last_call {0};
    long long decoded_call {0};
    long long tentato_call {-1};
    int nslot {0};
    int next {0};
    float smax_best {0.0f};
    std::array<AccumuloSlot, kAccumuloSlot> slot {};
  };
  std::array<AccumuloVoce, kAccumuloVoci> accumulo {};
  // Identita' dell'ultimo slot elaborato: l'orologio reale diviso in bucket
  // da 3,75 s (ft2_accumulo_slot_id()), non un contatore di chiamate -- vedi
  // il commento su quella funzione per il motivo.
  long long accumulo_call {0};
  unsigned accumulo_generation {0};
};

Stage7State& stage7_state ()
{
#if defined(__linux__)
  static thread_local auto state = std::make_unique<Stage7State> ();
#else
  // Perdita voluta: il distruttore girerebbe dentro LdrShutdownThread alla
  // morte del thread, quando heap e loader sono gia' in smontaggio.
  static thread_local auto* state = new Stage7State;
#endif
  return *state;
}

Ft2EmitState& ft2_emit_state ()
{
#if defined(__linux__)
  static thread_local auto state = std::make_unique<Ft2EmitState> ();
#else
  // Perdita voluta: il distruttore girerebbe dentro LdrShutdownThread alla
  // morte del thread, quando heap e loader sono gia' in smontaggio.
  static thread_local auto* state = new Ft2EmitState;
#endif
  return *state;
}

std::atomic<bool>& stage7_cancel_requested ()
{
  static std::atomic<bool> requested {false};
  return requested;
}

// Only the non-SIMD FT2 path gets a real-time budget. Scope it to one decode
// on this thread so it cannot leak into FT8/FT4 or a later FT2 invocation.
thread_local std::chrono::steady_clock::time_point compatibility_deadline {};

struct CompatibilityBudget
{
  std::chrono::steady_clock::time_point previous {compatibility_deadline};
  CompatibilityBudget ()
  {
    compatibility_deadline = superldpc_is_available_c ()
        ? std::chrono::steady_clock::time_point {}
        : std::chrono::steady_clock::now () + std::chrono::milliseconds (2000);
  }
  ~CompatibilityBudget () { compatibility_deadline = previous; }
};

bool compatibility_budget_expired ()
{
  return compatibility_deadline != std::chrono::steady_clock::time_point {}
      && std::chrono::steady_clock::now () >= compatibility_deadline;
}

bool stage7_should_cancel ()
{
  return stage7_cancel_requested ().load (std::memory_order_relaxed)
      || compatibility_budget_expired ();
}

int idf_index (int idf)
{
  return idf + 16;
}

bool stage7_debug_enabled ()
{
  static int cached = -1;
  if (cached < 0)
    {
      char const* value = std::getenv ("DECODIUM_FT2_STAGE7_DEBUG");
      cached = (value && value[0] != '\0' && value[0] != '0') ? 1 : 0;
    }
  return cached != 0;
}

int stage7_local_rescue_budget ()
{
  static bool loaded = false;
  static int cached = 0;
  if (!loaded)
    {
      loaded = true;
      char const* value = std::getenv ("DECODIUM_FT2_STAGE7_LOCAL_RESCUE_BUDGET");
      if (value && value[0] != '\0')
        {
          cached = std::atoi (value);
          if (cached < 0)
            {
              cached = 0;
            }
        }
    }
  return cached;
}

int stage7_trace_target_pass ()
{
  static bool loaded = false;
  static int cached = 0;
  if (!loaded)
    {
      loaded = true;
      char const* value = std::getenv ("DECODIUM_FT2_TRACE_PASS");
      if (value && value[0] != '\0')
        {
          cached = std::atoi (value);
          if (cached < 0) cached = 0;
        }
    }
  return cached;
}

float stage7_trace_target_freq ()
{
  static bool loaded = false;
  static float cached = -1.0f;
  if (!loaded)
    {
      loaded = true;
      char const* value = std::getenv ("DECODIUM_FT2_TRACE_FREQ");
      if (value && value[0] != '\0')
        {
          cached = std::strtof (value, nullptr);
        }
    }
  return cached;
}

float stage7_trace_window ()
{
  static bool loaded = false;
  static float cached = 25.0f;
  if (!loaded)
    {
      loaded = true;
      char const* value = std::getenv ("DECODIUM_FT2_TRACE_WINDOW");
      if (value && value[0] != '\0')
        {
          cached = std::strtof (value, nullptr);
          if (!(cached > 0.0f))
            {
              cached = 25.0f;
            }
        }
    }
  return cached;
}

bool stage7_trace_active ()
{
  return stage7_trace_target_pass () > 0 || stage7_trace_target_freq () >= 0.0f;
}

bool stage7_trace_pass_only (int pass_index)
{
  if (!stage7_debug_enabled ())
    {
      return false;
    }
  int const target_pass = stage7_trace_target_pass ();
  if (target_pass > 0 && pass_index != target_pass)
    {
      return false;
    }
  return true;
}

bool stage7_trace_match (int pass_index, float freq)
{
  if (!stage7_debug_enabled ())
    {
      return false;
    }
  int const target_pass = stage7_trace_target_pass ();
  if (target_pass > 0 && pass_index != target_pass)
    {
      return false;
    }
  float const target_freq = stage7_trace_target_freq ();
  if (target_freq >= 0.0f && std::fabs (freq - target_freq) > stage7_trace_window ())
    {
      return false;
    }
  return true;
}

template <typename... Args>
void stage7_debug_logf (char const* format, Args... args)
{
  if (!stage7_debug_enabled ())
    {
      return;
    }
  std::fprintf (stderr, "[ft2-stage7] ");
  std::fprintf (stderr, format, args...);
  std::fprintf (stderr, "\n");
}

void stage7_debug_log_dd_state (char const* tag, float const* dd, int count)
{
  if (!stage7_debug_enabled () || !dd || count <= 0)
    {
      return;
    }

  double sum = 0.0;
  double energy = 0.0;
  double weighted = 0.0;
  for (int i = 0; i < count; ++i)
    {
      double const v = static_cast<double> (dd[i]);
      sum += v;
      energy += v * v;
      weighted += v * static_cast<double> ((i % 257) + 1);
    }

  stage7_debug_logf ("%s dd_sum=%.6f dd_energy=%.6f dd_weighted=%.6f",
                    tag, sum, energy, weighted);
}

template <typename T, size_t N>
float max_abs_diff (std::array<T, N> const& lhs,
                    std::array<T, N> const& rhs,
                    int* index_out,
                    T* lhs_value_out = nullptr,
                    T* rhs_value_out = nullptr)
{
  float max_diff = 0.0f;
  int max_index = -1;
  T lhs_value {};
  T rhs_value {};
  for (size_t i = 0; i < N; ++i)
    {
      float const diff = std::fabs (static_cast<float> (lhs[i] - rhs[i]));
      if (diff > max_diff)
        {
          max_diff = diff;
          max_index = static_cast<int> (i);
          lhs_value = lhs[i];
          rhs_value = rhs[i];
        }
    }
  if (index_out) *index_out = max_index;
  if (lhs_value_out) *lhs_value_out = lhs_value;
  if (rhs_value_out) *rhs_value_out = rhs_value;
  return max_diff;
}

void stage7_debug_log_llr_state (int ipass, int iaptype, float f_for_ap,
                                 std::array<float, kFt2Codeword> const& llr,
                                 std::array<signed char, kFt2Codeword> const& apmask)
{
  if (!stage7_debug_enabled ())
    {
      return;
    }

  double llr_sum = 0.0;
  double llr_abs = 0.0;
  int mask_sum = 0;
  for (size_t i = 0; i < llr.size (); ++i)
    {
      llr_sum += static_cast<double> (llr[i]);
      llr_abs += std::fabs (static_cast<double> (llr[i]));
      mask_sum += static_cast<int> (apmask[i]);
    }

  stage7_debug_logf ("pass=%d iaptype=%d f=%.3f llr_sum=%.6f llr_abs=%.6f mask_sum=%d",
                    ipass, iaptype, f_for_ap, llr_sum, llr_abs, mask_sum);
}

void ensure_tweaks (Stage7State& state)
{
  if (state.tweak_ready)
    {
      return;
    }

  std::array<Complex, 2 * kFt2Nss> ones {};
  std::fill (ones.begin (), ones.end (), Complex {1.0f, 0.0f});
  int const npts = static_cast<int> (ones.size ());
  float const fsample = kFt2FsDown / 2.0f;

  for (int idf = -16; idf <= 16; ++idf)
    {
      std::array<float, 5> a {};
      a[0] = static_cast<float> (idf);
      ftx_twkfreq1_c (ones.data (), &npts, &fsample, a.data (),
                      state.ctwk2[static_cast<size_t> (idf_index (idf))].data ());
    }

  state.tweak_ready = true;
}

void fill_scrambled_symbol (std::array<int, 29>& dest,
                            int const* raw,
                            std::array<int, kFt2Bits> const& rvec,
                            int rvec_offset)
{
  for (int i = 0; i < 29; ++i)
    {
      dest[static_cast<size_t> (i)] = 2 * ((raw[i] + rvec[static_cast<size_t> (rvec_offset + i)]) & 1) - 1;
    }
}

// ---------------------------------------------------------------------------
// MEMORIA DEI MITTENTI IN FT2. Accesa di serie dal 30/12/2026: su 960 slot a
// sequenze alterne porta le decodifiche da 277 a 336 senza righe non previste.
// Si spegne con DECODIUM_FT2_STORICO=0. Vedi il
// commento esteso accanto a ft2_storico_registra, piu' in basso.
inline bool ft2_storico_attivo ()
{
  static bool const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_STORICO");
    return !(e && e[0] == '0');
  }();
  return v;
}

std::atomic<bool> g_ft2_ora_detta {false};
std::atomic<int> g_ft2_storico_voci {0};
std::atomic<int> g_ft2_storico_candidati {0};
std::atomic<int> g_ft2_storico_tentativi {0};

// Due ipotesi per candidato: sul traffico FT2 vero la media e' 1,7.
constexpr int kFt2StoricoMaxIpotesi = 2;

// L'a priori a 29 bit sul mittente (tipo 7) e' separato dalla forzatura del
// candidato, perche' i due valgono in modo molto diverso. Banco a sequenze del
// 17/9, 240 slot: la sola forzatura porta le decodifiche da 164 a 183 (+11,6%),
// il tipo 7 aggiunge altre 2 righe e costa DUE passate del decodificatore per
// candidato. Acceso a parte con DECODIUM_FT2_STORICO_AP=1.
inline bool ft2_storico_ap_attivo ()
{
  static bool const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_STORICO_AP");
    return e && e[0] != 0 && e[0] != '0';
  }();
  return v;
}

// +-5 Hz: lo stesso valore tarato su FT8 e confermato sul traffico FT2 (86,2%
// di copertura, 1,7 ipotesi per candidato).
// DECODIUM_FT2_STORICO_HZ li allarga, per misurare se in FT2 le stazioni si
// spostano piu' che in FT8.
inline float ft2_storico_hz ()
{
  static float const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_STORICO_HZ");
    float const f = e ? static_cast<float> (std::atof (e)) : 5.0f;
    return std::max (1.0f, std::min (f, 100.0f));
  }();
  return v;
}

void ensure_symbol_tables (Stage7State& state)
{
  if (state.symbol_ready)
    {
      return;
    }

  int const raw_rvec[kFt2Bits] = {
    0,1,0,0,1,0,1,0,0,1,0,1,1,1,1,0,1,0,0,0,1,0,0,1,1,0,1,1,0,
    1,0,0,1,0,1,1,0,0,0,0,1,0,0,0,1,0,1,0,0,1,1,1,1,0,0,1,0,1,
    0,1,0,1,0,1,1,0,1,1,1,1,1,0,0,0,1,0,1
  };
  int const raw_mcq[29] = {
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,0,0
  };
  int const raw_mcqru[29] = {
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,0,1,1,1,1,0,0,1,1,0,0
  };
  int const raw_mcqfd[29] = {
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,0,0,1,0,0,1,0,0,0,1,0
  };
  int const raw_mcqtest[29] = {
    0,0,0,0,0,0,0,0,0,1,1,0,0,0,0,1,0,1,0,1,1,1,1,1,1,0,0,1,0
  };
  int const raw_mcqww[29] = {
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,1,0,0,1,1,0,1,1,1,1,0
  };

  for (int i = 0; i < kFt2Bits; ++i)
    {
      state.rvec[static_cast<size_t> (i)] = raw_rvec[i];
    }

  fill_scrambled_symbol (state.mcq, raw_mcq, state.rvec, 0);
  fill_scrambled_symbol (state.mcqru, raw_mcqru, state.rvec, 0);
  fill_scrambled_symbol (state.mcqfd, raw_mcqfd, state.rvec, 0);
  fill_scrambled_symbol (state.mcqtest, raw_mcqtest, state.rvec, 0);
  fill_scrambled_symbol (state.mcqww, raw_mcqww, state.rvec, 0);

  // L'a priori di tipo 1 e' l'ipotesi "questo e' un CQ": 29 bit del messaggio
  // dati per noti. Nella tabella originale compare solo ai livelli 0 e 5,
  // cioe' quando NON si e' in QSO -- e misurato su verita' di riferimento
  // (lab/tools/ap_veri.sh) toglierlo costa ~0,4 dB sulle CQ delle altre
  // stazioni proprio mentre si e' impegnati in un collegamento:
  //
  //     snr    fuori QSO   in QSO
  //     -15        30/30    26/30
  //   -15,5        28/30    24/30
  //     -16        25/30    20/30
  //   -16,5        17/30    10/30
  //
  // Verificato che la causa sia il tipo 1 e non altro: con un messaggio NON-CQ
  // la differenza sparisce del tutto (11/20 in entrambi i casi).
  //
  // Ai livelli 1 e 2 il terzo slot valeva 0 ed e' quindi gratis. Ai livelli 3
  // e 4 le quattro passate erano tutte occupate e ne serve una quinta: costa
  // una chiamata al decoder per candidato, e il rischio e' misurato -- a 29
  // bit noti un'ipotesi SBAGLIATA viene accettata 0-1 volte su 20000, contro
  // le 8-13 dei tipi 4-6 che ne impongono 77 (lab/cpp/apriori.cpp).
  //
  // DECODIUM_FT2_AP_CQ=0 torna alla tabella originale.
  bool const ap_cq = [] {
    char const* e = std::getenv ("DECODIUM_FT2_AP_CQ");
    return !e || (e[0] != '0');
  }();
  state.nappasses = ap_cq ? std::array<int, 6> {{3, 3, 3, 5, 5, 4}}
                          : std::array<int, 6> {{3, 3, 3, 4, 4, 4}};
  state.naptypes[0] = {{1, 2, 0, 0, 0}};
  state.naptypes[1] = ap_cq ? std::array<int, 5> {{2, 3, 1, 0, 0}}
                            : std::array<int, 5> {{2, 3, 0, 0, 0}};
  state.naptypes[2] = state.naptypes[1];
  state.naptypes[3] = ap_cq ? std::array<int, 5> {{3, 4, 5, 6, 1}}
                            : std::array<int, 5> {{3, 4, 5, 6, 0}};
  state.naptypes[4] = state.naptypes[3];
  state.naptypes[5] = {{3, 1, 2, 0, 0}};

  // TIPO 7 IN FT2: il mittente e' una stazione sentita di recente qui.
  // Riempie gli slot liberi della riga, cosi' le passate in piu' sono due e
  // non tre come in FT8: sul traffico FT2 vero le ipotesi per candidato sono
  // 1,7 in media, la terza servirebbe di rado. Ai livelli 3 e 4 (QSO mio in
  // corso) la riga e' gia' piena e il tipo 7 non entra.
  if (ft2_storico_attivo () && ft2_storico_ap_attivo ())
    {
      for (size_t riga = 0; riga < state.naptypes.size (); ++riga)
        {
          int aggiunti = 0;
          for (size_t k = 0; k < state.naptypes[riga].size (); ++k)
            {
              if (state.naptypes[riga][k] == 0 && aggiunti < kFt2StoricoMaxIpotesi)
                {
                  state.naptypes[riga][k] = 7;
                  ++aggiunti;
                  state.nappasses[riga] = static_cast<int> (k) + 1;
                }
            }
        }
    }
  state.symbol_ready = true;
}

void reset_average_state (Stage7State& state)
{
  state.navg = 0;
  state.f_avg = 0.0f;
  state.dt_avg = 0.0f;
  state.bm_avg.fill (0.0f);
}

void clear_last_average_emit_state (Stage7State& state)
{
  state.last_avg_decode_valid = false;
  state.last_avg_navg = 0;
  state.last_avg_freq = 0.0f;
  state.last_avg_dt = 0.0f;
  state.last_avg_decoded.fill (' ');
}

int update_ft2_n30_state (Ft2EmitState& state, int nutc)
{
  int n30 = (3600 * (nutc / 10000) + 60 * ((nutc / 100) % 100) + (nutc % 100)) / 30;
  if (n30 < state.n30z)
    {
      state.nwrap += 2880;
    }
  state.n30z = n30;
  return n30 + state.nwrap;
}

int grid_distance_km (std::string const& mygrid, std::string const& hisgrid4)
{
  if (mygrid.empty () || hisgrid4.size () != 4)
    {
      return 9999;
    }

  QString const my_grid = QString::fromStdString (mygrid);
  QString const his_grid = QString::fromStdString (hisgrid4);
  return geo_distance (my_grid, his_grid, 0.0).km;
}

bool should_collect_ft2_fox_entry (std::string const& decoded,
                                   std::string const& mycall,
                                   int freq,
                                   Ft2FoxEntry& entry)
{
  std::istringstream stream {decoded};
  std::string c1;
  std::string c2;
  std::string g2;
  if (!(stream >> c1 >> c2))
    {
      return false;
    }
  stream >> g2;

  bool b0 = c1 == mycall;
  if (c1.rfind ("DE ", 0) == 0 && c2.find ('/') != std::string::npos)
    {
      b0 = true;
    }
  if (c1.size () != mycall.size ())
    {
      if (c1.find (mycall) != std::string::npos || mycall.find (c1) != std::string::npos)
        {
          b0 = true;
        }
    }

  bool const b1 = is_grid4 (g2);
  bool const b2 = g2.empty ();
  if (!b0 || (!(b1 || b2)) || freq < 1000)
    {
      return false;
    }

  entry.callsign = c2;
  entry.grid = g2;
  entry.freq = freq;
  return true;
}

void write_ft2_houndcallers_file (std::string const& path, Ft2EmitState& state,
                                  std::string const& mygrid, int current_n30)
{
  std::ofstream file {path, std::ios::out | std::ios::trunc};
  if (!file.is_open ())
    {
      return;
    }

  std::vector<Ft2FoxEntry> retained;
  retained.reserve (state.fox_entries.size ());
  for (Ft2FoxEntry const& entry : state.fox_entries)
    {
      int const age = std::min (99, (current_n30 - entry.n30 + 288000) % 2880);
      if (age > 4)
        {
          continue;
        }

      retained.push_back (entry);
      int const dkm = grid_distance_km (mygrid, entry.grid);
      file << std::left << std::setw (12) << entry.callsign
           << ' '
           << std::setw (4) << entry.grid
           << std::right << std::setw (5) << entry.snr
           << std::setw (6) << entry.freq
           << std::setw (7) << dkm
           << std::setw (3) << age
           << '\n';
    }
  file.flush ();
  state.fox_entries = std::move (retained);
}

bool pack_message77_with_context (QString const& message,
                                  decodium::txmsg::Decode77Context* context,
                                  int received,
                                  std::array<signed char, kFt2Bits>* bits_out,
                                  QByteArray* canonical_out,
                                  int* i3_out, int* n3_out)
{
  decodium::txmsg::EncodedMessage const encoded = decodium::txmsg::encodeFt2 (message);
  if (!encoded.ok || encoded.msgbits.size () < kFt2Bits)
    {
      return false;
    }

  if (bits_out)
    {
      if (!array_from_byte_bits (encoded.msgbits, bits_out))
        {
          return false;
        }
    }

  QByteArray canonical = encoded.msgsent;
  if (context)
    {
      decodium::txmsg::DecodedMessage const decoded =
          decodium::txmsg::decode77 (encoded.msgbits, encoded.i3, encoded.n3,
                                     context, received != 0);
      if (decoded.ok)
        {
          canonical = decoded.msgsent;
        }
    }

  if (canonical_out)
    {
      *canonical_out = canonical;
    }
  if (i3_out)
    {
      *i3_out = encoded.i3;
    }
  if (n3_out)
    {
      *n3_out = encoded.n3;
    }
  return true;
}

bool unpack_message77_with_context (std::array<signed char, kFt2Bits> const& bits,
                                    decodium::txmsg::Decode77Context* context,
                                    QByteArray* message_out)
{
  decodium::txmsg::DecodedMessage const decoded =
      decodium::txmsg::decode77 (byte_bits_from_array (bits), context, true);
  if (!decoded.ok)
    {
      return false;
    }
  if (message_out)
    {
      *message_out = decoded.msgsent;
    }
  return true;
}

bool encode_codeword77 (std::array<signed char, kFt2Bits> const& bits,
                        std::array<signed char, kFt2Codeword>* codeword_out)
{
  if (!codeword_out)
    {
      return false;
    }
  if (ftx_encode174_91_message77_c (bits.data (), codeword_out->data ()) == 0)
    {
      codeword_out->fill (0);
      return false;
    }
  return true;
}

bool message77_to_ft2_tones (std::array<signed char, kFt2Bits> const& bits,
                             std::array<int, kFt2Nn>* tones_out)
{
  if (!tones_out)
    {
      return false;
    }
  if (ftx_ft2_message77_to_itone_c (bits.data (), tones_out->data ()) == 0)
    {
      tones_out->fill (0);
      return false;
    }
  return true;
}

ApSetup build_ap_setup (Stage7State const& state, QString const& mycall, QString const& hiscall,
                        decodium::txmsg::Decode77Context* context)
{
  ApSetup setup;
  QString const my = mycall.trimmed ();
  if (my.size () < 3)
    {
      return setup;
    }

  QString dx = hiscall.trimmed ();
  bool no_hiscall = false;
  if (dx.size () < 3)
    {
      dx = my;
      no_hiscall = true;
    }

  QString const message = QStringLiteral ("%1 %2 RR73").arg (my, dx);
  std::array<signed char, kFt2Bits> packed_bits {};
  QByteArray canonical;
  int i3 = -1;
  int n3 = -1;
  if (!pack_message77_with_context (message, context, 1, &packed_bits, &canonical, &i3, &n3))
    {
      return setup;
    }
  if (i3 != 1 || canonical != fixed_latin1 (message, kFt2DecodedChars))
    {
      return setup;
    }

  for (int i = 0; i < 28; ++i)
    {
      int const lhs = static_cast<int> (packed_bits[static_cast<size_t> (i)]);
      int const rhs = state.rvec[static_cast<size_t> (i + 1)];
      setup.apmy_ru[static_cast<size_t> (i)] = 2 * ((lhs + rhs) & 1) - 1;
    }
  for (int i = 0; i < 28; ++i)
    {
      int const lhs = static_cast<int> (packed_bits[static_cast<size_t> (29 + i)]);
      int const rhs = state.rvec[static_cast<size_t> (28 + i)];
      setup.aphis_fd[static_cast<size_t> (i)] = 2 * ((lhs + rhs) & 1) - 1;
    }

  std::array<signed char, kFt2Bits> scrambled {};
  for (int i = 0; i < kFt2Bits; ++i)
    {
      scrambled[static_cast<size_t> (i)] =
          static_cast<signed char> ((packed_bits[static_cast<size_t> (i)] + state.rvec[static_cast<size_t> (i)]) & 1);
    }

  std::array<signed char, kFt2Codeword> codeword {};
  if (!encode_codeword77 (scrambled, &codeword))
    {
      return setup;
    }

  for (int i = 0; i < kFt2Codeword; ++i)
    {
      setup.apbits[static_cast<size_t> (i)] = 2 * static_cast<int> (codeword[static_cast<size_t> (i)]) - 1;
    }
  if (no_hiscall)
    {
      setup.apbits[29] = 99;
    }
  return setup;
}

void stage7_debug_compare_with_reference (std::array<float, kFt2Codeword> const& llra,
                                          std::array<float, kFt2Codeword> const& llrb,
                                          std::array<float, kFt2Codeword> const& llrc,
                                          std::array<float, kFt2Codeword> const& llrd,
                                          std::array<float, kFt2Codeword> const& llre,
                                          DecodePassResult const& cpp_result,
                                          int ndepth0, int ncontest, int qso_progress,
                                          bool lapcqonly, int nfqso, float f_for_ap,
                                          bool averaged, bool doosd, float apmag,
                                          QString const& mycall, QString const& hiscall)
{
  static_cast<void> (llra);
  static_cast<void> (llrb);
  static_cast<void> (llrc);
  static_cast<void> (llrd);
  static_cast<void> (llre);
  static_cast<void> (cpp_result);
  static_cast<void> (ndepth0);
  static_cast<void> (ncontest);
  static_cast<void> (qso_progress);
  static_cast<void> (lapcqonly);
  static_cast<void> (nfqso);
  static_cast<void> (f_for_ap);
  static_cast<void> (averaged);
  static_cast<void> (doosd);
  static_cast<void> (apmag);
  static_cast<void> (mycall);
  static_cast<void> (hiscall);
}

void build_coherent_llr (Complex const* cd, std::array<float, kFt2Codeword>& llr,
                         std::array<float, kFt2Codeword>* alt = nullptr, bool fitOffset = false,
                         float* scores = nullptr, bool fixed = false)
{
  std::array<float, kFt2Rows> phase {};
  std::array<float, kFt2Rows> linear {};
  ftx_ft2_bitmetrics_phase_iq_c (cd, phase.data (), alt ? linear.data () : nullptr, fitOffset, scores,
                                scores ? scores + 4 * kFt2Nn : nullptr, fixed);
  // Three blocks of 58 data bits, each preceded by eight sync bits.
  for (int j = 0; j < kFt2Codeword; ++j)
    {
      int const row = j + 8 * (1 + j / 58);
      llr[j] = 2.83f * phase[row];
      if (alt) (*alt)[j] = 2.83f * linear[row];
    }
}

// Use the four quadrature bins as a noise proxy independent of the
// winning tone. Only attenuate excess energy, never amplify quiet symbols.
bool ft2_weight_quadrature (float const* scores,
                            std::array<float, kFt2Codeword> const& coherent,
                            std::array<float, kFt2Codeword>& weighted, int mode)
{
  constexpr int symbols = kFt2Codeword / 2;
  std::array<float, symbols> power {};
  float const* q = scores + 4 * kFt2Nn;
  for (int j = 0; j < symbols; ++j)
    {
      int const s = j + 4 * (1 + j / 29);
      for (int i = 4*s; i < 4*s + 4; ++i) power[j] += q[i] * q[i];
      if (!std::isfinite (power[j])) return false;
    }
  auto sorted = power;
  auto mid = sorted.begin () + symbols / 2;
  std::nth_element (sorted.begin (), mid, sorted.end ());
  float const ref = *mid;
  if (!(ref > 0.f)) return false;
  for (int j = 0; j < symbols; ++j)
    {
      float const excess = std::max (0.f, power[j] / ref - 1.f);
      float const gain = std::max (0.4f, 1.f / (1.f + (mode == 1 ? 0.25f : 0.75f) * excess));
      weighted[2*j] = gain * coherent[2*j];
      weighted[2*j+1] = gain * coherent[2*j+1];
    }
  return true;
}

bool ft2_prime_v4 ()
{
  static bool const enabled = [] {
    auto flag = std::getenv ("DECODIUM_FT2_PRIMESYNC_V4");
    return flag && flag[0] == '1';
  } ();
  return enabled;
}

bool ft2_qso_pilot ()
{
  static bool const enabled = [] {
    auto flag = std::getenv ("DECODIUM_FT2_QSO_PILOT");
    return flag ? flag[0] == '1' : ft2_prime_v4 ();
  } ();
  return enabled;
}

int ft2_phase_mode ()
{
  static int const mode = [] {
    auto e = std::getenv ("DECODIUM_FT2_PHASE_MARGINAL");
    return e && e[0] >= '1' && e[0] <= '3' ? int (e[0] - '0') : 0;
  } ();
  return mode;
}

// Fit a small residual phase and frequency error from soft symbol estimates.
// The two half-frame phasors refer to centres 51.5 symbols apart.
void refine_phase_llr (float const* scores, float const* ext, float* llr)
{
  auto const q = scores + 4 * kFt2Nn;
  Complex sums[2] {};
  for (int s = 0; s < kFt2Nn; ++s)
    {
      if (s % 33 < 4) continue;
      int const j = 2 * (s - 4 * (1 + s / 33));
      float logp[4];
      for (int i = 0; i < 4; ++i)
        logp[i] = scores[4*s+i] + ((i & 2) ? ext[j] : 0.f) + ((i & 1) ? ext[j+1] : 0.f);
      float const peak = *std::max_element (logp, logp + 4);
      Complex sum {};
      float total = 0;
      for (int i = 0; i < 4; ++i)
        {
          float const p = std::exp (logp[i] - peak);
          sum += p * Complex (scores[4*s+i], q[4*s+i]);
          total += p;
        }
      sums[s >= 52] += sum / total;
    }
  float const left = std::arg (sums[0]), right = std::arg (sums[1]);
  float const slope = std::clamp ((right - left) / 51.5f, -0.02f, 0.02f);
  Complex rot = std::polar (1.f, 51.f * slope - 0.5f * (left + right));
  Complex const step = std::polar (1.f, -slope);
  std::array<float, 4 * kFt2Nn> adjusted;
  for (int s = 0; s < kFt2Nn; ++s, rot *= step)
    for (int i = 4*s; i < 4*s+4; ++i)
      adjusted[i] = scores[i] * rot.real () - q[i] * rot.imag ();
  ftx_ft2_bicm_c (adjusted.data (), ext, llr);
}

// Fit a shared phase to overlapping 17-symbol windows. Use max-log over
// the four labels at each data symbol, using known labels only for sync.
void window_phase_llr (float const* scores, float const* ext, float* llr)
{
  constexpr int bins = 8, radius = 8;
  constexpr int sync[4][4] = {{0,1,2,3}, {1,0,3,2}, {3,2,1,0}, {2,3,0,1}};
  auto const q = scores + 4 * kFt2Nn;
  std::array<float, 4 * kFt2Nn> marginal;
  marginal.fill (-1.e30f);
  for (int b = 0; b < bins; ++b)
    {
      Complex const rot = std::polar (1.f, 6.28318530718f * b / bins);
      float prefix[kFt2Nn + 1] {};
      float projected[4 * kFt2Nn];
      for (int s = 0; s < kFt2Nn; ++s)
        {
          float* w = projected + 4*s;
          for (int i = 0; i < 4; ++i)
            w[i] = scores[4*s+i] * rot.real () - q[4*s+i] * rot.imag ();
          if (s % 33 < 4)
            prefix[s+1] = prefix[s] + w[sync[s/33][s%33]];
          else
            {
              int const j = 2 * (s - 4 * (1 + s / 33));
              float const a = std::max (w[0], w[1] + ext[j+1]);
              float const c = std::max (w[2], w[3] + ext[j+1]);
              prefix[s+1] = prefix[s] + std::max (a, c + ext[j]);
            }
        }
      for (int s = 0; s < kFt2Nn; ++s)
        {
          // Remove this symbol before combining its four alternatives.
          float const neighbours = prefix[s] - prefix[std::max (0, s-radius)]
              + prefix[std::min (kFt2Nn, s+radius+1)] - prefix[s+1];
          for (int i = 4*s; i < 4*s+4; ++i)
            marginal[i] = std::max (marginal[i], neighbours + projected[i]);
        }
    }
  ftx_ft2_bicm_c (marginal.data (), ext, llr);
}

void build_llr_sets (float const* metrics,
                     std::array<float, kFt2Codeword>& llra,
                     std::array<float, kFt2Codeword>& llrb,
                     std::array<float, kFt2Codeword>& llrc,
                     std::array<float, kFt2Codeword>& llrd,
                     std::array<float, kFt2Codeword>& llre)
{
  float const scalefac = 2.83f;
  for (int i = 0; i < 58; ++i)
    {
      llra[static_cast<size_t> (i)] = metrics[8 + i] * scalefac;
      llra[static_cast<size_t> (58 + i)] = metrics[74 + i] * scalefac;
      llra[static_cast<size_t> (116 + i)] = metrics[140 + i] * scalefac;

      llrb[static_cast<size_t> (i)] = metrics[8 + i + kFt2Rows] * scalefac;
      llrb[static_cast<size_t> (58 + i)] = metrics[74 + i + kFt2Rows] * scalefac;
      llrb[static_cast<size_t> (116 + i)] = metrics[140 + i + kFt2Rows] * scalefac;

      llrc[static_cast<size_t> (i)] = metrics[8 + i + 2 * kFt2Rows] * scalefac;
      llrc[static_cast<size_t> (58 + i)] = metrics[74 + i + 2 * kFt2Rows] * scalefac;
      llrc[static_cast<size_t> (116 + i)] = metrics[140 + i + 2 * kFt2Rows] * scalefac;
    }

  for (int i = 0; i < kFt2Codeword; ++i)
    {
      float const a = llra[static_cast<size_t> (i)];
      float const b = llrb[static_cast<size_t> (i)];
      float const c = llrc[static_cast<size_t> (i)];
      if (std::fabs (a) >= std::fabs (b) && std::fabs (a) >= std::fabs (c))
        {
          llrd[static_cast<size_t> (i)] = a;
        }
      else if (std::fabs (b) >= std::fabs (c))
        {
          llrd[static_cast<size_t> (i)] = b;
        }
      else
        {
          llrd[static_cast<size_t> (i)] = c;
        }
      llre[static_cast<size_t> (i)] = (a + b + c) / 3.0f;
    }
}

void stage7_debug_compare_bitmetrics_with_reference (
    std::array<Complex, kFt2NSeg> const& cd,
    std::array<float, kFt2Rows * 3> const& stage7_bitmetrics,
    int isp, int icand, int iseg, int ibest, float f1)
{
  static_cast<void> (cd);
  static_cast<void> (stage7_bitmetrics);
  static_cast<void> (isp);
  static_cast<void> (icand);
  static_cast<void> (iseg);
  static_cast<void> (ibest);
  static_cast<void> (f1);
}

void stage7_debug_compare_search_with_reference (
    std::array<float, kFt2NMax> const& dd,
    float f0,
    int isp,
    int icand,
    int ndepth0,
    std::array<SegmentSearchTrace, 3> const& cpp_segments)
{
  static_cast<void> (dd);
  static_cast<void> (f0);
  static_cast<void> (isp);
  static_cast<void> (icand);
  static_cast<void> (ndepth0);
  static_cast<void> (cpp_segments);
}

int count_matches (int const* actual, int const* expected, int count);

void extract_ft2_window (std::array<Complex, kFt2NSeg>& cd,
                         std::array<Complex, kFt2NdMax> const& cb,
                         int istart)
{
  std::fill (cd.begin (), cd.end (), Complex {});
  if (istart >= 0)
    {
      int const it = std::min (kFt2NdMax - 1, istart + kFt2NSeg - 1);
      int const np = it - istart + 1;
      if (np > 0)
        {
          std::copy_n (cb.begin () + istart, np, cd.begin ());
        }
    }
  else
    {
      int const start = -istart;
      int const count = kFt2NSeg - start;
      if (start >= 0 && count > 0 && start + count <= kFt2NSeg)
        {
          std::copy_n (cb.begin (), count, cd.begin () + start);
        }
    }
}

int ft2_sync_quality (float const* bitmetrics)
{
  int const costas1[8] = {0,0,0,1,1,0,1,1};
  int const costas2[8] = {0,1,0,0,1,1,1,0};
  int const costas3[8] = {1,1,1,0,0,1,0,0};
  int const costas4[8] = {1,0,1,1,0,0,0,1};
  int hbits[kFt2Rows] {};
  for (int i = 0; i < kFt2Rows; ++i)
    {
      hbits[i] = bm_at (bitmetrics, i, 0) >= 0.0f ? 1 : 0;
    }
  return count_matches (hbits + 0, costas1, 8)
       + count_matches (hbits + 66, costas2, 8)
       + count_matches (hbits + 132, costas3, 8)
       + count_matches (hbits + 198, costas4, 8);
}

// Flipped-bit cap as a function of the candidate's sync quality. OFF by
// default and experimental: set DECODIUM_FT2_MAX_HARD_SYNC=26 (24..30) to
// turn it on.
//
// The LDPC stage rejects FT2 words that flip more than 22 hard decisions:
// that cap is what keeps noise-only candidates from turning into ghost
// callsigns (full decoder on 3000 synthetic noise-only slots: 0 false
// decodes at 22, 6 at 26, 76 at 30, 303 at 34, 1029 at 40). It also throws
// away the true decodes near threshold that need 23..30 flips. Dmin, the OSD
// distance and the LLR magnitudes do not tell the two apart, the sync does:
// a false word from noise comes from a candidate with ft2_sync_quality()
// around 18 of 32 and smax below ~1.8, a true one sits around 27 and above
// 1.8. With the option on, the cap is raised only for candidates with
// nsync >= 22 AND smax >= 1.9; every other candidate keeps 22.
//
// The main pass tests the candidate's own nsync and smax. The local-rescue
// and drift-rescue retries test the nsync of the retried demodulation but
// the smax of the candidate they retry: smax comes from the sync search,
// which a retry does not repeat. The accumulation, averaged and external
// entry paths never raise the cap.
//
// Why it is not the default: on synthetic noise-only and interference-only
// slots it adds no false decode (0 at 24..30, like the plain 22), and at 30
// it recovers 13% more decodes on weak-signal slots (6% over all slots with
// signals), but a wrong word found ON a real, undecoded signal has good
// sync too and gets through. False decodes in 4650 slots with signals (four
// seed sets): 1 at 22, and 2, 3, 4 and 13 at 24, 26, 28 and 30.
// Numbers and method in doc/FT2_FLIPPED_BIT_CAP.md.
//
//   DECODIUM_FT2_MAX_HARD_SYNC        raised cap (unset, or <= 22: off)
//   DECODIUM_FT2_MAX_HARD_SYNC_NSYNC  minimum nsync (default 22)
//   DECODIUM_FT2_MAX_HARD_SYNC_SMAX   minimum smax (default 1.9)
//
// Returns the cap to request, or 0 to keep the decoder default.
int ft2_max_hard_sync (int nsync, float smax)
{
  static int const cap = [] {
    char const* e = std::getenv ("DECODIUM_FT2_MAX_HARD_SYNC");
    int const n = (e && e[0]) ? std::atoi (e) : 0;
    return (n > 22 && n <= kFt2Codeword) ? n : 0;
  }();
  static int const nsync_min = [] {
    char const* e = std::getenv ("DECODIUM_FT2_MAX_HARD_SYNC_NSYNC");
    int const n = (e && e[0]) ? std::atoi (e) : 22;
    return (n >= 0 && n <= 32) ? n : 22;
  }();
  static float const smax_min = [] {
    char const* e = std::getenv ("DECODIUM_FT2_MAX_HARD_SYNC_SMAX");
    float const v = (e && e[0]) ? static_cast<float> (std::atof (e)) : 1.9f;
    return v >= 0.0f ? v : 1.9f;
  }();
  return (cap > 0 && nsync >= nsync_min && smax >= smax_min) ? cap : 0;
}

bool any_message_bits (std::array<signed char, kFt2Message91> const& message91)
{
  for (int i = 0; i < kFt2Bits; ++i)
    {
      if (message91[static_cast<size_t> (i)] != 0)
        {
          return true;
        }
    }
  return false;
}

// A priori "tipo 8" per FT2: TUTTI i 77 bit del messaggio sentito due slot fa
// alla stessa frequenza. E' la decodifica predittiva fatta attraverso l'LDPC:
// con 77 bit imposti i 14 della CRC sono determinati e resta UNA parola di
// codice compatibile, quindi il decoder non cerca un messaggio ma VERIFICA se
// quel segnale c'e'. In FT8 (FtxDecodeBookkeeping.cpp) ha spostato la soglia
// di 4,4 dB con zero falsi su ipotesi sbagliate; qui e' la stessa cosa con le
// differenze di FT2: i bit dell'AP vivono nel dominio scrambled con rvec, la
// finestra e' di due slot da 3,75 s, e l'ipotesi entra come passata in piu'
// nello stesso blocco batch, quindi non costa una chiamata al decoder.
//
// ACCESO di default dal 7 settembre 2026: +3,0dB (soglia -16,6->-19,6dB nella
// scala di ft2_make_test_wav), 0 falsi su 541 verifiche offline (rumore,
// ipotesi sbagliata, ipotesi correlata), e confermato in aria in una sessione
// overnight: 649 conferme su 87982 verifiche, zero falsi osservati (vedi
// project_ft2_predictive_decoding_type8 in memoria). DECODIUM_FT2_AP_MSG=0
// lo spegne (torna bit-identico a prima di questo meccanismo); qualunque
// altro valore o l'assenza della variabile lo lascia acceso. Da non
// confondere con l'AP MORBIDO (DECODIUM_FT2_AP_SOFT), un meccanismo diverso
// e imparentato che e' stato ritirato per pericolo reale (decodifiche
// fabbricate a -26dB in aria) e resta spento con avviso "NON SICURO".
// L'archivio e' quello di FtxApStorico, globale con mutex, perche' lo stato
// di Stage7 e' thread_local.
bool ft2_ap_msg_attivo ()
{
  static bool const attivo = [] {
    char const* e = std::getenv ("DECODIUM_FT2_AP_MSG");
    return !e || e[0] != '0';
  }();
  return attivo;
}

// Passata coerente: una sesta passata cieca con la fase stimata dai simboli di
// sincronismo (ftx_ft2_bitmetrics_coherent_c). SPENTA di default.
//
// Misurato sul banco (lab/misure/20260909_genio_ft8_e_fase.md), contro le
// cinque passate vere e non contro la sola llra: +23% di decodifiche e +6% di
// fantasmi, con +67% alla soglia di -21 dB. Ma e' AWGN sintetico con un solo
// segnale, senza fading ne' QRM: finche' non c'e' una prova in aria resta
// opt-in, come l'accumulo fra slot.
//
// NON va usata al posto delle altre: da sola peggiora a rapporto
// segnale-rumore alto, dove il non coerente va gia' bene e l'errore di stima
// della fase butta via segnale. Serve solo come passata IN PIU'.
bool ft2_coerente_attivo ()
{
  static bool const attivo = [] {
    char const* e = std::getenv ("DECODIUM_FT2_COERENTE");
    return e && e[0] != '0';
  }();
  return attivo;
}

long long ft2_ap_msg_env_ms (char const* nome, long long predefinito)
{
  char const* e = std::getenv (nome);
  if (!e || !*e) return predefinito;
  long long const v = std::atoll (e);
  return v >= 0 ? v : predefinito;
}

// Due slot FT2 sono 7,5 s; la finestra lascia un margine per l'istante in cui
// il decoder viene invocato dentro lo slot (in FT2 ce n'e' piu' d'uno).
long long ft2_ap_msg_min_ms ()
{
  static long long const v = ft2_ap_msg_env_ms ("DECODIUM_FT2_AP_MSG_MIN_MS", 5500);
  return v;
}

long long ft2_ap_msg_max_ms ()
{
  static long long const v = ft2_ap_msg_env_ms ("DECODIUM_FT2_AP_MSG_MAX_MS", 9500);
  return v;
}

// Tolleranza in frequenza. Misurato (lab/README.md, deriva): la ricerca del
// sincronismo trova e affina il candidato anche con 8-10 Hz di deriva vera
// (range nativo +-12 Hz intorno alla frequenza attesa), ma la VERIFICA finale
// guarda il candidato alla sua frequenza GIA' AFFINATA (f_for_ap), che porta
// sopra il rumore di stima qualche Hz in piu' della deriva vera -- a 10 Hz di
// deriva il candidato si affinava a 10,99 Hz e uno scarto di 10 Hz lo
// escludeva. Allargata a 20 Hz: la sicurezza non dipende da questa soglia
// (la da' nd, sul contenuto del messaggio, non sulla frequenza -- misurato
// zero falsi su 541 verifiche a 10 Hz, da riconfermare a 20), la frequenza
// decide solo QUALE messaggio in memoria si prova a verificare.
float ft2_ap_msg_hz ()
{
  static float const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_AP_MSG_HZ");
    float const f = e ? static_cast<float> (std::atof (e)) : 0.0f;
    return f > 0.0f ? f : 20.0f;
  }();
  return v;
}

// Genie del sincronismo, SOLO per il banco di misura
// (lab/tools/genie_sync_ft2.sh). DECODIUM_FT2_GENIE_F = frequenza audio VERA
// del segnale in Hz: un candidato viene forzato li', esente dai quattro
// cancelli del sincronismo come il candidato atteso del tipo 8, ma senza
// memoria dei messaggi e senza alcun bit noto -- l'LDPC lavora alla cieca.
// La differenza fra questa curva e quella normale e' il costo della RICERCA
// dei candidati. 0 (default, variabile assente) = spento, nessun effetto.
float ft2_genie_f ()
{
  static float const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_GENIE_F");
    float const f = e ? static_cast<float> (std::atof (e)) : 0.0f;
    return f > 0.0f ? f : 0.0f;
  }();
  return v;
}

// Tolleranza entro cui un candidato NORMALE gia' in lista riceve l'esenzione
// al posto della forzatura (DECODIUM_FT2_GENIE_HZ). Default 3 Hz, stretta:
// qui la frequenza e' nota esattamente, non ricordata da due slot fa.
float ft2_genie_hz ()
{
  static float const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_GENIE_HZ");
    float const f = e ? static_cast<float> (std::atof (e)) : 0.0f;
    return f > 0.0f ? f : 3.0f;
  }();
  return v;
}

// Genie del TEMPO, stessa famiglia: DECODIUM_FT2_GENIE_DT_MS = inizio vero
// del burst nel WAV, in millisecondi (ft2_make_test_wav: --offset-ms, 600 di
// default). Per il candidato genie il ritardo e' imposto e la frequenza fine
// azzerata, cosi' la misura separa la RICERCA dei candidati (solo GENIE_F)
// dalla stima fine di tempo e frequenza (GENIE_F + GENIE_DT_MS). -1 = spento.
int ft2_genie_ibest ()
{
  static int const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_GENIE_DT_MS");
    if (!e || e[0] == '\0') return -1;
    double const ms = std::atof (e);
    return ms >= 0.0 ? static_cast<int> (std::lround (ms / (1000.0 * kFt2FreqDtScale))) : -1;
  }();
  return v;
}

// ---------------------------------------------------------------------------
// Accumulo fra slot: DECODIUM_FT2_ACCUMULO=1 lo accende (spento di default,
// bit-identico con la variabile assente). Vedi Stage7State::accumulo.
//
// ATTENZIONE, prima di pensarlo per l'aria: il decoder asincrono gira ogni
// 100 ms su una finestra scorrevole, quindi lo STESSO burst arriverebbe qui
// decine di volte. La tabella distingue le chiamate con un contatore
// (accumulo_call), che nel banco ft2_stage_compare coincide con lo slot, ma
// in aria servirebbe la chiave sul tempo assoluto del burst. Per ora e' un
// meccanismo da banco.
// Interruttore da UI (pulsante nella zona FT2): -1 = mai toccato dall'app,
// vale ancora la variabile d'ambiente (banchi/test); 0/1 = impostato dal
// pulsante, vince su tutto e si puo' cambiare in ogni momento senza
// riavviare. Un semplice atomic basta: la scrittura da qualunque thread
// (l'interfaccia) e la lettura da qualunque altro (il decoder) sono gia'
// sicure per costruzione, non serve instradare la chiamata sul thread del
// worker come per le richieste di decodifica vere.
std::atomic<int> g_ft2_accumulo_da_ui {-1};
std::atomic<unsigned> g_ft2_accumulo_generation {0};

extern "C" void ftx_ft2_set_accumulo_enabled_c (int on)
{
  g_ft2_accumulo_da_ui.store (on != 0 ? 1 : 0);
  if (!on) ++g_ft2_accumulo_generation;
}

bool ft2_accumulo_attivo ()
{
  int const da_ui = g_ft2_accumulo_da_ui.load ();
  if (da_ui >= 0)
    {
      return da_ui != 0;
    }
  static bool const da_env = [] {
    char const* e = std::getenv ("DECODIUM_FT2_ACCUMULO");
    return e && e[0] != '\0' && e[0] != '0';
  }();
  return da_env;
}

float ft2_accumulo_env_f (char const* nome, float fallback)
{
  char const* e = std::getenv (nome);
  float const f = e ? static_cast<float> (std::atof (e)) : 0.0f;
  return f > 0.0f ? f : fallback;
}

// Tolleranza di aggancio in frequenza (Hz) e in tempo (s) fra uno slot e il
// successivo della stessa stazione: 10 Hz come bm_avg, 2 simboli in tempo.
float ft2_accumulo_hz ()
{
  static float const v = ft2_accumulo_env_f ("DECODIUM_FT2_ACCUMULO_HZ", 10.0f);
  return v;
}

float ft2_accumulo_dt ()
{
  static float const v = ft2_accumulo_env_f ("DECODIUM_FT2_ACCUMULO_DT", 0.05f);
  return v;
}

// Quanti slot si sommano (2..8) e dopo quante chiamate senza contributi una
// voce decade.
int ft2_accumulo_max_slot ()
{
  static int const v = [] {
    int const n = static_cast<int> (ft2_accumulo_env_f ("DECODIUM_FT2_ACCUMULO_SLOT", 8.0f));
    return std::max (2, std::min (n, Stage7State::kAccumuloSlot));
  }();
  return v;
}

int ft2_accumulo_max_age ()
{
  static int const v = static_cast<int> (ft2_accumulo_env_f ("DECODIUM_FT2_ACCUMULO_AGE", 6.0f));
  return v;
}

// Identita' di SLOT per l'accumulo -- non un contatore di chiamate.
//
// In aria decode_ft2_stage7 gira ogni 100 ms sulla stessa finestra
// scorrevole (DecodiumBridge.cpp:47028, la cadenza asincrona di FT2, la
// stessa gia' nota dal tipo 8): dentro UN SOLO slot fisico da 3,75 s la
// funzione viene chiamata circa 37 volte. Un contatore di chiamate come
// state.accumulo_call prima di questo fix avanzerebbe di 37 scatti in un
// solo slot, e con ft2_accumulo_max_age() a 6 (di default) ogni voce
// decadrebbe in ~600 ms -- MOLTO prima che la ripetizione vera, 3,75 s dopo,
// abbia una sola occasione di aggiungersi. Con questo bug l'accumulo, acceso
// in aria, non avrebbe MAI accumulato niente fra due slot diversi: avrebbe
// solo continuato a ri-catturare la STESSA finestra dello stesso slot,
// scambiando "37 sguardi allo stesso burst" per "37 slot", indistinguibile
// da un banco che passa un file al secondo invece che ogni 3,75 s.
//
// Qui l'identita' e' l'orologio reale diviso in bucket da 3,75 s -- lo
// stesso periodo che DecodiumBridge.cpp usa in utcTokenForSlotStart() per
// gli stessi slot, ricalcolato in locale per non dover far viaggiare un
// parametro nuovo attraverso tre livelli di firme extern "C"
// (ftx_ft2_async_decode_stage7_c, ft2_async_decode_, ft2_triggered_decode_)
// fino a qui. Tutte le chiamate della STESSA finestra reale condividono lo
// stesso numero, quindi il dedup gia' esistente in accumulo_raccogli
// ("stesso burst visto di nuovo: tieni il migliore") si estende da solo
// dai 3 segmenti di UNA chiamata a tutte le ~37 chiamate di UN vero slot:
// un solo scatto netto per slot fisico, non uno a chiamata.
//
// DECODIUM_FT2_ACCUMULO_BANCO=1 torna al contatore di chiamate: e' quello
// che usano gia' tutti i banchi di questa sessione
// (accumulo_ft2_misura.sh, accumulo_tipo8_misura.sh,
// due_stazioni_vicine_misura.sh), dove un file WAV = una chiamata = uno
// slot logico, indipendentemente da quanto tempo reale passa fra un file e
// l'altro (che e' millisecondi, non 3,75 s: l'orologio reale li
// confonderebbe tutti in un solo "slot" e romperebbe ogni misura di
// stanotte).
long long ft2_accumulo_slot_id ()
{
  static bool const modo_banco = [] {
    char const* e = std::getenv ("DECODIUM_FT2_ACCUMULO_BANCO");
    return e && e[0] != '\0' && e[0] != '0';
  }();
  if (modo_banco)
    {
      static long long contatore = 0;
      return ++contatore;
    }
  auto const ora = std::chrono::system_clock::now ().time_since_epoch ();
  long long const ms = std::chrono::duration_cast<std::chrono::milliseconds> (ora).count ();
  constexpr long long kFt2SlotMs = 3750;
  return ms / kFt2SlotMs;
}

// Cancello sulla SOMMA: si tenta la decodifica accumulata solo se la qualita'
// del sincronismo delle bit-metrics sommate (bit Costas azzeccati su 32, come
// ft2_sync_quality) supera questa soglia. Il rumore sta a 16 +- 2,8: a 20 ne
// passa il 10%, a 22 il 2,5%. Tiene basso il numero di parole date alla CRC
// per le voci di rumore, che in tabella ci sono sempre.
int ft2_accumulo_nsync_min ()
{
  static int const v = static_cast<int> (ft2_accumulo_env_f ("DECODIUM_FT2_ACCUMULO_NSYNC", 20.0f));
  return v;
}

// Apertura larga (DECODIUM_FT2_ACCUMULO_APERTURA=1): una voce nuova si apre
// anche con badsync, basta lo smax. Misura dell'avvio a freddo: a due slot
// il banco dava +1,2 dB contro i +2,0 attesi, e il sospetto e' che la prima
// finestra non riesca ad aprire la voce.
bool ft2_accumulo_apertura_larga ()
{
  static bool const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_ACCUMULO_APERTURA");
    return e && e[0] != '\0' && e[0] != '0';
  }();
  return v;
}

std::atomic<int> g_ft2_accumulo_tentativi {0};
std::atomic<int> g_ft2_accumulo_successi {0};

int accumulo_trova (Stage7State const& state, float f, float dt)
{
  for (int i = 0; i < Stage7State::kAccumuloVoci; ++i)
    {
      auto const& v = state.accumulo[static_cast<size_t> (i)];
      if (!v.valid) continue;
      if (std::fabs (v.f - f) <= ft2_accumulo_hz () && std::fabs (v.dt - dt) <= ft2_accumulo_dt ())
        {
          return i;
        }
    }
  return -1;
}

// Registra la finestra di un candidato nella tabella. `nuova_ammessa` dice se
// il candidato ha passato i cancelli normali del sincronismo: solo allora
// puo' APRIRE una voce; per aggiungersi a una voce esistente basta smax_min.
void accumulo_raccogli (Stage7State& state, float f, float dt, float smax,
                        Complex const* cd, bool nuova_ammessa)
{
  int idx = accumulo_trova (state, f, dt);
  if (idx < 0)
    {
      if (!nuova_ammessa) return;

      // Il GEMELLO: un'altra voce gia' occupa questa FREQUENZA (dt escluso,
      // altrimenti accumulo_trova l'avrebbe gia' trovata). Trovato coi log
      // (DECODIUM_FT2_STAGE7_DEBUG=1, "accumulo: APRE voce"): un segnale
      // forte apre una voce vera, e la sua STESSA correlazione di
      // sincronismo ha un lobo laterale a pochi Hz di distanza ma con un dt
      // tutto diverso, abbastanza alto da passare comunque i cancelli e
      // aprire una voce fantasma accanto a quella vera. Un debole con
      // timing rumoroso puo' agganciarsi al fantasma invece che alla voce
      // vera, sprecando la cattura (misurato: il primo debole dopo un forte
      // si e' agganciato al lobo laterale, non alla voce del forte).
      //
      // Non si puo' sapere a priori quale delle due sia il lobo: vince lo
      // smax migliore, come nello sfratto qui sotto ma ristretto al vicino
      // invece che a tutta la tabella. Se il vicino e' piu' forte il
      // candidato si scarta (niente voce gemella); se il candidato e' piu'
      // forte prende il POSTO del vicino, non se ne apre una terza.
      for (int i = 0; i < Stage7State::kAccumuloVoci; ++i)
        {
          auto& altra = state.accumulo[static_cast<size_t> (i)];
          if (!altra.valid || std::fabs (altra.f - f) > ft2_accumulo_hz ()) continue;
          if (smax <= altra.smax_best)
            {
              return;                          // il vicino e' piu' forte: scarta il gemello
            }
          idx = i;
          altra = Stage7State::AccumuloVoce {};
          altra.valid = true;
          altra.f = f;
          altra.dt = dt;
          stage7_debug_logf (
              "accumulo: SOSTITUISCE voce %d f=%.1f dt=%.3f smax=%.3f (gemello piu' forte del vicino) chiamata=%lld",
              idx, f, dt, smax, state.accumulo_call);
          break;
        }

      if (idx < 0)
        {
          // Voce libera; altrimenti si sfratta quella col punteggio piu'
          // basso: una voce con almeno due slot vale piu' di una appena
          // aperta, a parita' conta lo smax migliore. Se il nuovo candidato
          // e' piu' debole della voce piu' debole, non entra.
          int peggiore = -1;
          float punteggio_peggiore = 1.0e30f;
          for (int i = 0; i < Stage7State::kAccumuloVoci; ++i)
            {
              auto const& v = state.accumulo[static_cast<size_t> (i)];
              if (!v.valid) { peggiore = i; punteggio_peggiore = -1.0f; break; }
              float const punteggio = (v.nslot >= 2 ? 100.0f : 0.0f) + v.smax_best;
              if (punteggio < punteggio_peggiore) { punteggio_peggiore = punteggio; peggiore = i; }
            }
          if (peggiore < 0 || (punteggio_peggiore >= 0.0f && smax <= punteggio_peggiore)) return;
          idx = peggiore;
          auto& v = state.accumulo[static_cast<size_t> (idx)];
          v = Stage7State::AccumuloVoce {};
          v.valid = true;
          v.f = f;
          v.dt = dt;
          stage7_debug_logf ("accumulo: APRE voce %d f=%.1f dt=%.3f smax=%.3f chiamata=%lld",
                             idx, f, dt, smax, state.accumulo_call);
        }
    }
  auto& v = state.accumulo[static_cast<size_t> (idx)];
  // stesso burst visto di nuovo (altro segmento o passata): tieni il migliore
  if (v.nslot > 0)
    {
      int const last = (v.next - 1 + Stage7State::kAccumuloSlot) % Stage7State::kAccumuloSlot;
      if (v.slot[static_cast<size_t> (last)].call == state.accumulo_call)
        {
          if (smax <= v.slot[static_cast<size_t> (last)].smax) return;
          v.next = last;
          --v.nslot;
        }
    }
  auto& s = v.slot[static_cast<size_t> (v.next)];
  ftx_ft2_symbol_spectra_c (cd, s.cs.data (), &s.beta);
  s.smax = smax;
  s.call = state.accumulo_call;
  v.next = (v.next + 1) % Stage7State::kAccumuloSlot;
  v.nslot = std::min (v.nslot + 1, Stage7State::kAccumuloSlot);
  v.last_call = state.accumulo_call;
  v.smax_best = std::max (v.smax_best, smax);
  if (v.nslot >= 2)
    {
      stage7_debug_logf ("accumulo: voce %d f=%.1f dt=%.3f smax=%.3f nslot=%d chiamata=%lld",
                         idx, v.f, v.dt, smax, v.nslot, state.accumulo_call);
    }
}

// Raggio (in Hz, coincide con le unita' di idf) della ricerca GENERALE del
// sincronismo attorno al candidato trovato da FtxCandidates.cpp -- non solo
// il percorso del tipo 8. 12 Hz e' il valore nativo di sempre, mai misurato
// come parametro prima del 6 settembre 2026.
//
// MISURATO E SCARTATO (6 settembre 2026): l'ipotesi era che questo raggio
// fosse il collo di bottiglia della deriva DENTRO lo slot, per analogia col
// limite +-12 Hz gia' noto per il tipo 8 -- ma quello riguarda la deriva FRA
// due slot (gia' risolta a parte con DECODIUM_FT2_AP_MSG_HZ, che scavalca i
// cancelli del sincronismo), un problema diverso. Banco con deriva sintetica
// lineare dentro lo slot (tests/ft2_make_test_wav.cpp --drift-hz, trasformata
// di Hilbert), -14 dB, 15 semi per punto, confronto 12 Hz contro 16 Hz:
//   deriva Hz   0    4    6    8   10   12   14   16
//   raggio 12  15/15 15/15 15/15 14/15 14/15 13/15 11/15 10/15
//   raggio 16  15/15 15/15 15/15 14/15 14/15 13/15 11/15 10/15
// IDENTICO punto per punto: il calo di decodifiche con la deriva e' reale
// (15/15 -> 10/15) ma allargare questo raggio non ne recupera NEMMENO UNA.
// Il collo di bottiglia per la deriva dentro lo slot non e' qui -- probabile
// candidato la demodulazione 4-GFSK simbolo per simbolo, che perde energia
// quando il tono si sposta durante lo slot indipendentemente da quanto bene
// il sincronismo si aggancia. NON RIPROVARE questo allargamento per lo stesso
// motivo: e' gia' stato misurato.
//
// Il parametro resta (default 12, comportamento invariato) come strumento di
// misura per esperimenti futuri: DECODIUM_FT2_SYNC_HZ=16 lo allarga a mano.
//
// Limite a 16: state.ctwk2 (sopra, riga 607) e' dimensionato a 33 celle
// indicizzate da idf_index(idf)=idf+16, cioe' idf in [-16,16]. Andare oltre
// leggerebbe/scriverebbe fuori dall'array -- non e' un limite di misura, e'
// un limite di memoria, quindi si taglia qui invece di fidarsi di chi lancia
// il banco con la variabile d'ambiente.
int ft2_sync_freq_radius_hz ()
{
  static int const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_SYNC_HZ");
    int const n = e ? std::atoi (e) : 0;
    int const requested = n > 0 ? n : 12;
    return std::min (requested, 16);
  }();
  return v;
}

// Candidati dal sincronismo (ftx_ft2_sync_candidates_c). 0 = spento (bit-identico); 1 = si
// aggiungono ai candidati dello spettro medio, in testa; 2 = li sostituiscono.
// Impostato dall'app (ftx_ft2_set_sync_candidates_c); la variabile d'ambiente
// DECODIUM_FT2_SYNC2D vince su tutto, per i banchi.
std::atomic<int> g_ft2_sync_candidates_ui {-1};

extern "C" void ftx_ft2_set_sync_candidates_c (int mode)
{
  g_ft2_sync_candidates_ui.store (mode < 0 ? -1 : std::clamp (mode, 0, 2));
}

int ft2_sync_candidates_mode ()
{
  static int const env_value = [] {
    char const* e = std::getenv ("DECODIUM_FT2_SYNC2D");
    return (e && e[0] != '\0') ? std::clamp (std::atoi (e), 0, 2) : -1;
  }();
  if (env_value >= 0)
    {
      return env_value;
    }
  return std::max (0, g_ft2_sync_candidates_ui.load ());
}

int ft2_sync_candidates_count ()
{
  static int const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_SYNC2D_N");
    int const n = e ? std::atoi (e) : 0;
    return n > 0 ? std::min (n, 40) : 6;
  }();
  return v;
}

// In modo 1, quanti candidati dello spettro medio si tengono dopo quelli del sincronismo (default 5).
int ft2_sync_candidates_legacy ()
{
  static int const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_SYNC2D_LEGACY");
    int const n = e ? std::atoi (e) : 0;
    return n > 0 ? std::min (n, kFt2MaxCand) : 5;
  }();
  return v;
}

float ft2_sync_candidates_min_score ()
{
  static float const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_SYNC2D_MIN");
    return e ? static_cast<float> (std::atof (e)) : 0.0f;
  }();
  return v;
}

int ft2_report_db (double ratio)
{
  if (!(ratio > 0) || !std::isfinite (ratio)) return static_cast<int> (kFt2SnrFloor);
  return static_cast<int> (std::lround (std::max<double> (kFt2SnrFloor, 10.0 * std::log10 (ratio))));
}

int ft2_candidate_report (float excess)
{
  // getcandidates2 averages 15 FFT bins and 152 symbol-spaced windows.
  // Refer the excess power to the 103 active symbols and 2500 Hz.
  constexpr double bandwidth = 15.0 * 12000.0 / (2 * kFt2Nh1);
  constexpr int windows = (kFt2NMax - 2 * kFt2Nh1) / kFt2Nsps;
  return ft2_report_db (excess * bandwidth * windows / (2500.0 * kFt2Nn));
}

// Diagnostica per la deriva DENTRO lo slot (vedi ft2_sync_freq_radius_hz
// sopra): il raggio del sincronismo non aiuta perche' l'intero messaggio
// viene demodulato con UNA frequenza costante (ftx_ft2_downsample_c su tutto
// lo slot con un solo f1). Se la perdita e' davvero li', il margine
// tono-vero-contro-gli-altri-tre deve peggiorare andando dal primo
// all'ultimo simbolo, su un messaggio con deriva vera. DECODIUM_FT2_SYMBOL_MARGIN_LOG=1
// stampa il margine per simbolo di ogni decodifica riuscita (serve
// symbol_mags, altrimenti calcolato solo per il tipo 8).
bool ft2_symbol_margin_log ()
{
  static bool const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_SYMBOL_MARGIN_LOG");
    return e && e[0] != '0' && e[0] != 0;
  }();
  return v;
}

// RISOLTO (6 settembre 2026): il comportamento era dipendente in modo
// deterministico da DECODIUM_FT2_STAGE7_DEBUG -- stesso comando/file/seme,
// sempre successo con debug acceso, sempre fallimento senza, sintomo
// classico di comportamento indefinito. Causa isolata con Dr. Memory (dopo
// aver ricostruito un eseguibile con simboli non troncati dal link -- il
// link.txt generato da CMake applica -Wl,-s -Wl,--strip-all anche quando
// -g -gdwarf-4 e' nei flag di compilazione): un accesso 8 byte oltre la
// cima dello stack, sempre sulla stessa catena di chiamate
// decode_ft2_stage7 -> run_decode_passes. Diagnosi: -O3 inlineava
// run_decode_passes (frame locale non piccolo, un PreparedPass per
// passata) dentro decode_ft2_stage7, gia' enorme; il nuovo ciclo di
// ricerca della deriva aggiungeva altri array locali per tentativo, e la
// somma dei due frame diventava sensibile a variazioni minime di codice
// intorno al punto di chiamata (come i rami is-debug-enabled dei log, che
// pur essendo no-op quando spenti cambiano comunque quel poco di codice
// che basta a spostare la soglia euristica di inlining di GCC). Fix:
// __attribute__((noinline)) su run_decode_passes (commento li' vicino) --
// tiene il suo frame separato in ogni condizione di ottimizzazione,
// indipendente da cosa succede al punto di chiamata. Verificato con
// sweep incrociati (centinaia di combinazioni drift/SNR/seme, confronto
// bit-per-bit fra DECODIUM_FT2_STAGE7_DEBUG acceso/spento): zero mismatch,
// sia con sia senza __attribute__((optimize("O0"))) su decode_ft2_stage7
// (attributo quindi NON necessario e non tenuto -- costerebbe l'ottimizzazione
// sull'intero hot path del decoder FT2 per nessun beneficio aggiuntivo).
// ASan non disponibile per mingw-w64 su questa toolchain (verificato:
// mingw-w64-x86_64-compiler-rt non include il runtime asan su Windows);
// Dr. Memory con simboli e' bastato.
//
// Ricerca del tasso di deriva (Hz/s), FASE 2 della diagnostica sopra: la
// misura con DECODIUM_FT2_SYMBOL_MARGIN_LOG ha mostrato un arco simmetrico
// (margine basso agli estremi del messaggio, buono al centro) -- prova
// diretta che la ricerca sceglie la frequenza giusta per il centro del
// messaggio e la deriva vera se ne allontana ai due lati. Spento di default:
// DECODIUM_FT2_DRIFT_SEARCH=1 lo accende. Si aggancia al meccanismo di
// "rescue" gia' esistente (freq_deltas/ibest_deltas qui sotto, righe
// ~2700+), che gia' riprova candidati promettenti falliti sotto lo stesso
// cancello (enable_local_rescue): stessa logica di rischio/budget, un
// tentativo in piu' per lo stesso motivo (correggere una stima imperfetta),
// non un percorso nuovo e non sorvegliato.
bool ft2_drift_search_attivo ()
{
  static bool const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_DRIFT_SEARCH");
    return e && e[0] != '0' && e[0] != 0;
  }();
  return v;
}

// Budget per-chiamata dei tentativi di drift-rescue, SEPARATO da
// stage7_local_rescue_budget() (che resta a 0 di default: e' la manopola
// sperimentale del rescue locale piu' vecchio, non tocca questa). Prima del
// 7 settembre 2026 i due meccanismi condividevano lo stesso budget, che
// default a 0 -- quindi DECODIUM_FT2_DRIFT_SEARCH=1 da solo non bastava mai
// ad attivare nulla, serviva ANCHE impostare a mano
// DECODIUM_FT2_STAGE7_LOCAL_RESCUE_BUDGET. Un budget dedicato, non nullo di
// default quando la ricerca e' accesa, rende la singola variabile
// sufficiente com'era documentato. 16 tentativi/chiamata: costa una
// dechirp+bitmetrics+decode_passes completo per tentativo, sul solo
// sottoinsieme di candidati che gia' supera nsync>=18 e smax alto (vedi
// enable_drift_rescue) -- raro nel traffico normale.
int ft2_drift_rescue_budget ()
{
  static int const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_DRIFT_RESCUE_BUDGET");
    if (e && e[0] != 0)
      {
        int const n = std::atoi (e);
        return n > 0 ? n : 0;
      }
    return ft2_drift_search_attivo () ? 16 : 0;
  }();
  return v;
}

// Estensione del raggio di ricerca del tasso di deriva, in Hz/s, su tutta la
// durata del messaggio. Il 6 settembre 2026 un tasso di 14 Hz / 2,47 s ≈
// 5,7 Hz/s mostrava gia' un arco misurabile: 8,0 Hz/s da' margine sopra
// quel punto senza esagerare (a tassi molto piu' alti il segnale smette di
// somigliare a un tono FT2 comunque, deriva o non deriva).
float ft2_drift_search_range_hz_s ()
{
  static float const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_DRIFT_RANGE");
    float const f = e ? static_cast<float> (std::atof (e)) : 0.0f;
    return f > 0.0f ? f : 8.0f;
  }();
  return v;
}

// Passi per lato (oltre lo zero, gia' tentato dal percorso normale prima
// che scatti qualunque rescue): 4 passi per lato = 8 tassi provati nel caso
// peggiore, MAI nel caso comune (si arriva qui solo se il rescue a
// frequenza/tempo e' gia' stato tentato e fallito, sotto lo stesso cancello
// enable_local_rescue).
int ft2_drift_search_steps ()
{
  static int const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_DRIFT_STEPS");
    int const n = e ? std::atoi (e) : 0;
    return n > 0 ? n : 4;
  }();
  return v;
}

// Rotazione di fase in-place: toglie una deriva lineare di drift_rate_hz_s
// Hz/s dalla finestra gia' estratta (cd, banda base, kFt2NSeg campioni a
// 12000/kFt2NDown Hz), t=0 al campione CENTRALE -- coerente con l'arco
// misurato (la ricerca normale sceglie gia' la frequenza giusta per il
// centro). Nessuna trasformata: a differenza di tests/ft2_make_test_wav.cpp
// (che parte da un segnale REALE e deve prima costruire l'inviluppo
// analitico via Hilbert), cd e' gia' complesso a banda base.
void apply_dechirp (std::array<Complex, kFt2NSeg>& cd, float drift_rate_hz_s)
{
  if (drift_rate_hz_s == 0.0f)
    {
      return;
    }
  constexpr float kPi = 3.14159265358979323846f;
  float const sample_rate = 12000.0f / static_cast<float> (kFt2NDown);
  float const center = 0.5f * static_cast<float> (kFt2NSeg - 1);
  for (int i = 0; i < kFt2NSeg; ++i)
    {
      float const t = (static_cast<float> (i) - center) / sample_rate;
      float const phase = -kPi * drift_rate_hz_s * t * t;
      Complex const rot (std::cos (phase), std::sin (phase));
      cd[static_cast<size_t> (i)] *= rot;
    }
}

// Conferma a livello di TONO: con la sequenza di toni del messaggio atteso,
//   T = somma sui simboli dati di (|tono atteso| - media degli altri tre)
//       / somma su tutti i simboli dati e i quattro toni di |tono|.
// Su rumore T vale 0; sul segnale cresce verso ~0,25 (un tono su quattro porta
// tutta l'energia). Il modello (lab/neural/train/predict.py) la da' 1 dB piu'
// sensibile della via "bit". Accetta se T >= DECODIUM_FT2_AP_MSG_TONE; il
// default e' tarato al banco come nd (vedi lab/README.md). 1.0 la spegne.
float ft2_ap_msg_tone_min ()
{
  static float const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_AP_MSG_TONE");
    float const f = e ? static_cast<float> (std::atof (e)) : 0.0f;
    return (f > 0.0f && f <= 1.0f) ? f : 1.0f;
  }();
  return v;
}

bool ft2_symbol_is_costas (int k)
{
  // 4 blocchi Costas da 4 simboli: 0-3, 33-36, 66-69, 99-102 (ft2_sync_quality).
  return (k >= 0 && k <= 3) || (k >= 33 && k <= 36) || (k >= 66 && k <= 69) || (k >= 99 && k <= 102);
}

// An old message can cross the LDPC threshold when noise is added. Require
// independent tone contrast in the newest slot, excluding shared sync tones.
bool ft2_current_slot_supports (Complex const* newest,
                                std::array<signed char, kFt2Bits> const& bits)
{
  std::array<int, kFt2Nn> tones {};
  if (!message77_to_ft2_tones (bits, &tones)) return false;
  double sum = 0.0, squares = 0.0;
  for (int k = 0; k < kFt2Nn; ++k)
    {
      if (ft2_symbol_is_costas (k)) continue;
      auto const* row = newest + 4 * k;
      double const hit = std::abs (row[tones[k] & 3]);
      double const total = std::abs (row[0]) + std::abs (row[1])
                         + std::abs (row[2]) + std::abs (row[3]);
      double const contrast = 4.0 * hit - total;
      sum += contrast;
      squares += contrast * contrast;
    }
  return sum > 2.5 * std::sqrt (squares);
}

// Averaging recovers the bits, but only the latest burst determines its
// report. Compare the decoded data tones with the other three bins in the
// same symbol. Shared sync tones do not identify the recovered message.
int ft2_recovered_report (Complex const* newest,
                          std::array<signed char, kFt2Bits> const& bits)
{
  std::array<int, kFt2Nn> tones {};
  if (!newest || !message77_to_ft2_tones (bits, &tones)) return static_cast<int> (kFt2SnrFloor);
  double on = 0, off = 0;
  for (int k = 0; k < kFt2Nn; ++k)
    {
      if (ft2_symbol_is_costas (k)) continue;
      for (int j = 0; j < 4; ++j)
        {
          double const power = std::norm (newest[4 * k + j]);
          if (j == tones[k]) on += power;
          else off += power;
        }
    }
  constexpr double binHz = 12000.0 / kFt2Nsps;
  return ft2_report_db (off > 0 ? (3.0 * on / off - 1.0) * (binHz / 2500.0) : 0.0);
}

std::atomic<int> g_ft2_msg_tentativi {0};
std::atomic<int> g_ft2_msg_successi {0};
std::atomic<int> g_ft2_msg_candidati {0};

// Evento rescued-drift esposto al worker (FT2DecodeWorker.cpp) per il log
// "in aria": seq incrementato ad ogni recupero riuscito, messaggio/tasso
// protetti da mutex (evento raro, nessun impatto sulle prestazioni). Il
// chiamante confronta la sua ultima seq vista con quella corrente per
// sapere se c'e' un nuovo evento da loggare (ftx_ft2_drift_rescue_poll_c).
std::atomic<unsigned long long> g_ft2_drift_rescue_seq {0};
std::mutex g_ft2_drift_rescue_mutex;
float g_ft2_drift_rescue_rate = 0.0f;
std::string g_ft2_drift_rescue_msg;

// AP MORBIDO dal frame precedente (3b della spec): a differenza del tipo 8,
// che verifica un messaggio ripetuto TALE E QUALE, questo aiuta un QSO che
// AVANZA -- stesso mittente e stesso destinatario, ma il rapporto o il
// saluto sono cambiati da uno slot al successivo. I bit del messaggio dello
// slot precedente diventano una spinta LIMITATA sugli LLR (non un blocco
// come apmask): un bit realmente cambiato ha comunque il segnale vero a
// smentirlo, un bit rumoroso ma davvero rimasto uguale viene aiutato a
// superare la soglia. Passa dall'LDPC/OSD normale: la CRC-14 resta l'unico
// giudice finale, la spinta non e' mai sufficiente da sola a decidere.
//
// Finestra piu' stretta del tipo 8 (uno slot indietro, non due): qui serve
// il messaggio APPENA PRIMA, non "sentito di recente".
long long ft2_ap_soft_min_ms ()
{
  static long long const v = ft2_ap_msg_env_ms ("DECODIUM_FT2_AP_SOFT_MIN_MS", 0);
  return v;
}

long long ft2_ap_soft_max_ms ()
{
  static long long const v = ft2_ap_msg_env_ms ("DECODIUM_FT2_AP_SOFT_MAX_MS", 8500);
  return v;
}

bool ft2_ap_soft_attivo ()
{
  static bool const attivo = [] {
    char const* e = std::getenv ("DECODIUM_FT2_AP_SOFT");
    return e && e[0] == '1';
  }();
  return attivo;
}

// Magnitudine della spinta, nelle stesse unita' di llrc. A 2,0 il decoder
// puo' "tornare" al messaggio VECCHIO invece di leggere quello vero
// (misurato: "IU8LMC DL9XYZ RR73" letto come "IU8LMC DL9XYZ -12").
//
// ATTENZIONE (3 settembre, notte): una prova in aria sembrava mostrare un
// segnale fortissimo che "decodificava" rumore puro altrove nella banda
// (stesso messaggio su ~300 Hz, SNR -26 dB in alcune righe) con questo flag
// acceso. Riprovato con IL FLAG SPENTO: lo stesso pattern si ripresenta
// identico -- e' un difetto preesistente (probabile aliasing/cache piu'
// vecchia), non causato dall'AP morbido. La prova che l'aveva fatto ritirare
// era viziata. Questo pero' NON lo rimette fra le cose provate sicure: il
// banco isolato (coppia di frequenze, forte fisso a -8 dB) non ha mai testato
// "segnale fortissimo (+2/+5 dB) + centinaia di candidati intorno", che resta
// da fare. Stato: APERTO, ne' sicuro ne' provato pericoloso dal vivo. Storia
// completa in lab/README.md.
float ft2_ap_soft_mag ()
{
  static float const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_AP_SOFT_MAG");
    float const f = e ? static_cast<float> (std::atof (e)) : 0.0f;
    return f > 0.0f ? f : 1.2f;
  }();
  return v;
}

std::atomic<int> g_ft2_soft_tentativi {0};
std::atomic<int> g_ft2_soft_successi {0};

// Soglia della VERIFICA DIRETTA: distanza soft normalizzata fra la parola di
// codice del messaggio atteso e i 174 LLR del candidato,
//   nd = somma |llr| sui bit in disaccordo / somma |llr| su tutti i bit.
// Misurato al banco (lab/README.md, 3 settembre) su 541 verifiche di ipotesi
// FALSE -- rumore puro, messaggio scorrelato, messaggio correlato della stessa
// stazione -- nd ha media 0,50 e deviazione 0,065, minimo 0,319. Le ipotesi
// GIUSTE confermano a 0,00-0,23, con tre code fino a 0,29. A 0,22 la soglia
// dista 4,3 deviazioni dai falsi (~1 su 100 000 verifiche) e costa 3 conferme
// su 30; a 0,30 ne disterebbe 3 (~1 su 1000), troppo poco per una funzione che
// puo' fare decine di verifiche per slot. DECODIUM_FT2_AP_MSG_ND la cambia.
float ft2_ap_msg_nd_max ()
{
  static float const v = [] {
    char const* e = std::getenv ("DECODIUM_FT2_AP_MSG_ND");
    float const f = e ? static_cast<float> (std::atof (e)) : 0.0f;
    return (f > 0.0f && f <= 1.0f) ? f : 0.22f;
  }();
  return v;
}

// Registra i 77 bit (de-scrambled) di una riga emessa, se il tipo 8 e' acceso.
// ---------------------------------------------------------------------------
// MEMORIA DEI MITTENTI IN FT2 (accesa di serie; DECODIUM_FT2_STORICO=0 la spegne)
//
// FT8 ha da tempo l'elenco delle stazioni sentite di recente a ogni frequenza
// (FtxApStorico) e ci costruisce sopra l'a priori tipo 7, che al banco vale un
// terzo delle righe. FT2 quella memoria non ce l'ha mai avuta: tiene solo i
// MESSAGGI interi degli ultimi 25-35 s (tipo 8).
//
// Sul traffico FT2 vero (7355 decodifiche, lab/tools/pool_ipotesi.py) il
// mittente era gia' stato sentito entro +-5 Hz nei dieci cicli precedenti
// nell'86,2% dei casi, con 1,7 ipotesi per candidato: piu' copertura e meta'
// del costo di FT8 (83% con 2,9 ipotesi). Uno slot FT2 dura 3,75 s, quindi
// dieci cicli sono 37 s: le stazioni non fanno in tempo a spostarsi.
//
// Qui si registra soltanto. Chi legge la memoria arriva dopo, misurato a parte.

void ft2_storico_registra (float freq, QByteArray const& messaggio)
{
  if (!ft2_storico_attivo ())
    {
      return;
    }
  decodium::apstorico::registra_da_messaggio (freq, messaggio.constData (), decodium::apstorico::kModoFt2);
  g_ft2_storico_voci.fetch_add (1, std::memory_order_relaxed);
}

void ft2_ap_msg_registra (float freq, int nap, std::array<signed char, kFt2Bits> const& bits)
{
  // Registra se un QUALUNQUE meccanismo che legge questo archivio e' acceso:
  // il tipo 8 (verifica esatta) e l'AP morbido (spinta sul frame successivo)
  // condividono lo stesso archivio in FtxApStorico. Senza questo OR, accendere
  // solo l'AP morbido lasciava la memoria sempre vuota, perche' registrava
  // solo se il tipo 8 era attivo -- scoperto misurando: ap_soft_tentativi
  // restava a zero anche con DECODIUM_FT2_AP_SOFT=1.
  if (!ft2_ap_msg_attivo () && !ft2_ap_soft_attivo ())
    {
      return;
    }
  if (nap == 8)
    {
      g_ft2_msg_successi.fetch_add (1);
    }
  decodium::apstorico::registra_messaggio (freq, bits.data (), decodium::apstorico::kModoFt2);
}

bool prepare_ap_pass (Stage7State const& state, ApSetup const& setup,
                      std::array<float, kFt2Codeword> const& llrc, int ncontest,
                      int qso_progress, bool lapcqonly, int nfqso, float f_for_ap,
                      float apmag, int pass_index, std::array<float, kFt2Codeword>& llr,
                      std::array<signed char, kFt2Codeword>& apmask, int* iaptype_out)
{
  llr = llrc;

  int iaptype = state.naptypes[static_cast<size_t> (qso_progress)]
                            [static_cast<size_t> (pass_index - 6)];
  if (lapcqonly)
    {
      iaptype = 1;
    }
  if (iaptype_out)
    {
      *iaptype_out = iaptype;
    }

  int const napwid = 75;
  // I tre cancelli qui sotto riguardano gli a priori legati al QSO in corso,
  // che hanno senso solo vicino alla frequenza del corrispondente e solo se i
  // due nominativi sono noti. Il tipo 7 non dipende da nessuno dei due e vale
  // su TUTTA la banda -- ed e' anzi li' che serve: in FT8 lo stesso controllo
  // lo scartava per ogni candidato lontano dal QSO, cioe' quasi tutti, e il
  // meccanismo sembrava inutile solo per questo.
  if (iaptype != 7)
    {
      if (ncontest <= 5 && iaptype >= 3
          && std::fabs (f_for_ap - static_cast<float> (nfqso)) > static_cast<float> (napwid))
        {
          return false;
        }
      if (iaptype >= 2 && setup.apbits[0] > 1)
        {
          return false;
        }
      if (iaptype >= 3 && setup.apbits[29] > 1)
        {
          return false;
        }
    }

  if (iaptype == 1)
    {
      apmask.fill (0);
      for (int i = 0; i < 29; ++i)
        {
          apmask[static_cast<size_t> (i)] = 1;
        }
      std::array<int, 29> const* source = &state.mcq;
      if (ncontest == 1 || ncontest == 2) source = &state.mcqtest;
      else if (ncontest == 3) source = &state.mcqfd;
      else if (ncontest == 4) source = &state.mcqru;
      else if (ncontest == 5) source = &state.mcqww;
      for (int i = 0; i < 29; ++i)
        {
          llr[static_cast<size_t> (i)] = apmag * static_cast<float> ((*source)[static_cast<size_t> (i)]);
        }
    }

  if (iaptype == 2)
    {
      apmask.fill (0);
      if (ncontest == 0 || ncontest == 1 || ncontest == 5)
        {
          for (int i = 0; i < 29; ++i)
            {
              apmask[static_cast<size_t> (i)] = 1;
              llr[static_cast<size_t> (i)] = apmag * static_cast<float> (setup.apbits[static_cast<size_t> (i)]);
            }
        }
      else if (ncontest == 2 || ncontest == 3)
        {
          for (int i = 0; i < 28; ++i)
            {
              apmask[static_cast<size_t> (i)] = 1;
              llr[static_cast<size_t> (i)] = apmag * static_cast<float> (setup.apbits[static_cast<size_t> (i)]);
            }
        }
      else if (ncontest == 4)
        {
          for (int i = 0; i < 28; ++i)
            {
              apmask[static_cast<size_t> (i + 1)] = 1;
              llr[static_cast<size_t> (i + 1)] = apmag * static_cast<float> (setup.apmy_ru[static_cast<size_t> (i)]);
            }
        }
    }

  // TIPO 7 -- il mittente e' una stazione sentita di recente a questa
  // frequenza. Ventinove bit, l'ipotesi piu' sicura che esista (in FT8
  // un'ipotesi sbagliata a questo livello viene accettata 0-1 volte su 20000),
  // e non dipende dal QSO in corso: salta i controlli su mycall/hiscall.
  // I bit vengono dal pack77 e vanno mescolati con rvec, come tutto il resto
  // in FT2.
  if (iaptype == 7)
    {
      int slot = 0;
      for (size_t k = 0; k + 6 < static_cast<size_t> (pass_index); ++k)
        {
          if (state.naptypes[static_cast<size_t> (qso_progress)][k] == 7) ++slot;
        }
      char trovati[kFt2StoricoMaxIpotesi][decodium::apstorico::kLunghezzaCall] {};
      int const n = decodium::apstorico::vicini (f_for_ap, ft2_storico_hz (), kFt2StoricoMaxIpotesi, trovati,
                                                 decodium::apstorico::kModoFt2);
      if (slot >= n)
        {
          return false;
        }
      int bits[29] {};
      if (ftx_ft8_ap_bits_mittente_c (trovati[slot], bits) != 1)
        {
          return false;              // nominativo non codificabile: si salta
        }
      apmask.fill (0);
      for (int i = 0; i < 29; ++i)
        {
          size_t const idx = static_cast<size_t> (29 + i);
          int const msgbit = bits[i] > 0 ? 1 : 0;
          int const mescolato = (msgbit + state.rvec[idx]) & 1;
          apmask[idx] = 1;
          llr[idx] = apmag * static_cast<float> (2 * mescolato - 1);
        }
      g_ft2_storico_tentativi.fetch_add (1, std::memory_order_relaxed);
      return true;
    }

  if (iaptype == 3)
    {
      apmask.fill (0);
      if (ncontest == 0 || ncontest == 1 || ncontest == 2 || ncontest == 5)
        {
          for (int i = 0; i < 58; ++i)
            {
              apmask[static_cast<size_t> (i)] = 1;
              llr[static_cast<size_t> (i)] = apmag * static_cast<float> (setup.apbits[static_cast<size_t> (i)]);
            }
        }
      else if (ncontest == 3)
        {
          for (int i = 0; i < 28; ++i)
            {
              apmask[static_cast<size_t> (i)] = 1;
              llr[static_cast<size_t> (i)] = apmag * static_cast<float> (setup.apbits[static_cast<size_t> (i)]);
            }
          for (int i = 0; i < 28; ++i)
            {
              apmask[static_cast<size_t> (28 + i)] = 1;
              llr[static_cast<size_t> (28 + i)] = apmag * static_cast<float> (setup.aphis_fd[static_cast<size_t> (i)]);
            }
        }
      else if (ncontest == 4)
        {
          for (int i = 0; i < 28; ++i)
            {
              apmask[static_cast<size_t> (i + 1)] = 1;
              llr[static_cast<size_t> (i + 1)] = apmag * static_cast<float> (setup.apmy_ru[static_cast<size_t> (i)]);
            }
          for (int i = 0; i < 28; ++i)
            {
              apmask[static_cast<size_t> (29 + i)] = 1;
              llr[static_cast<size_t> (29 + i)] = apmag * static_cast<float> (setup.apbits[static_cast<size_t> (29 + i)]);
            }
        }
    }

  if (iaptype == 4 || iaptype == 5 || iaptype == 6)
    {
      if (ncontest <= 5)
        {
          apmask.fill (0);
          for (int i = 0; i < 77; ++i)
            {
              apmask[static_cast<size_t> (i)] = 1;
              if (iaptype == 6)
                {
                  llr[static_cast<size_t> (i)] = apmag * static_cast<float> (setup.apbits[static_cast<size_t> (i)]);
                }
            }
        }
    }

  return true;
}

// The fading tracker (Detector/FtxShortFading.hpp) on the candidates that the passes leave
// undecoded. DECODIUM_FT2_FADING=0 takes it out, and with it the glance that spares the passes
// most of the noise, and what it says of the messages of type 8.
bool ft2_fading_on ()
{
  static bool const on = [] {
    auto flag = std::getenv ("DECODIUM_FT2_FADING");
    return !flag || flag[0] != '0';
  } ();
  return on;
}

// A station that goes on to its next message often changes only the last word, and most of the
// bits still agree with the message before. The symbols do not: they give it 13 nats at most, and
// some 70 to the one that is really there.
bool ft2_another_message (Complex const* samples, int start, std::array<signed char, kFt2Codeword> const& codeword)
{
  constexpr float kSame = 20.0f;
  if (!samples || !ft2_fading_on ()) return false;
  decodium::ftx::ShortFading tracker;
  return tracker.lock (samples, kFt2NdMax, start) && tracker.information (codeword) < kSame;
}

// noinline: run_decode_passes ha gia' un frame locale non piccolo
// (PreparedPass per passata, fino a npasses), e decode_ft2_stage7 (l'unica
// chiamante) e' essa stessa enorme. Misurato il 6 settembre 2026: col nuovo
// ciclo di ricerca della deriva (righe piu' sotto, altri array locali per
// tentativo) il comportamento del decoder diventava dipendente da
// DECODIUM_FT2_STAGE7_DEBUG -- stesso comando/file/seme, 5/5 successi con
// debug (meno inlining con -O3), 5/5 fallimenti senza (inlining aggressivo
// che soma i frame locali di run_decode_passes dentro quello gia' enorme di
// decode_ft2_stage7). Dr. Memory ha confermato un accesso 8 byte oltre la
// cima dello stack esattamente su questa catena di chiamate. noinline tiene
// il frame di run_decode_passes separato in ogni condizione di
// ottimizzazione, invece di sperare che l'euristica di GCC per l'inlining
// non superi mai una soglia critica.
//
// max_hard: flipped-bit cap for this candidate, 0 = the decoder default (22);
// callers obtain it from ft2_max_hard_sync().
__attribute__((noinline))
DecodePassResult run_decode_passes (Stage7State const& state, ApSetup const& setup,
                                    decodium::txmsg::Decode77Context* context,
                                    std::array<float, kFt2Codeword> const& llra,
                                    std::array<float, kFt2Codeword> const& llrb,
                                    std::array<float, kFt2Codeword> const& llrc,
                                    std::array<float, kFt2Codeword> const& llrd_base,
                                    std::array<float, kFt2Codeword> const& llre,
                                    int ndepth0, int ncontest, int qso_progress,
                                    bool doosd, bool lapcqonly, int nfqso, float f_for_ap,
                                    bool averaged, float apmag,
                                    float const* symbol_mags = nullptr,
                                    std::array<float, kFt2Codeword> const* llr_coerente = nullptr,
                                    int max_hard = 0,
                                    std::array<float, kFt2Codeword> const* localPhase = nullptr,
                                    float const* scores = nullptr,
                                    std::array<float, kFt2Codeword> const* weightedPhase = nullptr,
                                    std::array<float, kFt2Codeword> const* alignedPhase = nullptr,
                                    std::array<float, kFt2Codeword> const* jointPhase = nullptr,
                                    float const* jointScores = nullptr,
                                    prime_short::Budget* prime = nullptr, int syncQuality = 0,
                                    Complex const* base = nullptr, int start = 0)
{
  DecodePassResult result;

  int npasses = 5 + state.nappasses[static_cast<size_t> (qso_progress)];
  if (lapcqonly)
    {
      npasses = 6;
    }
  if (ndepth0 == 1)
    {
      npasses = 5;
    }
  if (ncontest == 6)
    {
      npasses = averaged ? 5 : 6;
    }

  // The legacy FT2 decoder intentionally reuses the previous AP mask when an
  // AP pass resolves to iaptype=0. Weak-signal cases rely on that quirk, so
  // the stage-7 port keeps the same mask state within a single decode attempt.
  // Le passate AP sono indipendenti fra loro: llr e apmask non dipendono
  // dall'esito di quelle precedenti (per ipass 1..5 sono vettori gia' pronti,
  // dalla 6 li costruisce prepare_ap_pass a partire dallo stato del QSO). Si
  // possono quindi preparare tutte, decodificarle in un blocco solo e poi
  // scorrere i risultati nell'ordine originale: la semantica resta quella del
  // ciclo sequenziale, ma il min-sum lavora a 16 parole per registro invece
  // che con quindici corsie vuote su sedici.
  struct PreparedPass
  {
    bool aligned {false};
    bool joint {false};
    std::array<float, kFt2Codeword> llr {};
    std::array<signed char, kFt2Codeword> apmask {};
    int ipass {0};
    int iaptype {0};
  };
  std::vector<PreparedPass> prepared;
  prepared.reserve (static_cast<size_t> (npasses));

  std::array<signed char, kFt2Codeword> apmask {};
  int coherentLane = -1;
  for (int ipass = 1; ipass <= npasses; ++ipass)
    {
      if (stage7_should_cancel ())
        {
          return result;
        }
      std::array<float, kFt2Codeword> llr {};
      int iaptype = 0;
      if (ipass == 1)
        {
          llr = llra;
          apmask.fill (0);
        }
      else if (ipass == 2)
        {
          llr = llrb;
          apmask.fill (0);
        }
      else if (ipass == 3)
        {
          llr = llrc;
          apmask.fill (0);
        }
      else if (ipass == 4)
        {
          // Reuse pass 4 on the initial narrow search or pass 2
          // on refinement, where pass 4 already carries quadratic LLRs.
          llr = llrd_base;
          apmask.fill (0);
        }
      else if (ipass == 5)
        {
          if (scores && !llr_coerente) coherentLane = static_cast<int> (prepared.size ());
          llr = llre;
          apmask.fill (0);
        }
      else if (!prepare_ap_pass (state, setup, llrc, ncontest, qso_progress, lapcqonly,
                                 nfqso, f_for_ap, apmag, ipass, llr, apmask, &iaptype))
        {
          continue;
        }

      if (scores && ipass == (weightedPhase ? 4 : 2))
        {
          static int const qWeight = [] {
            auto e = std::getenv ("DECODIUM_FT2_Q_WEIGHT");
            return e && e[0] == '1' ? 1 : e && e[0] == '2' ? 2 : 0;
          } ();
          if (qWeight)
            ft2_weight_quadrature (scores, llr_coerente ? *llr_coerente : llre, llr, qWeight);
        }

      stage7_debug_log_llr_state (ipass, iaptype, f_for_ap, llr, apmask);
      PreparedPass entry;
      entry.llr = llr;
      entry.apmask = apmask;
      entry.ipass = ipass;
      entry.iaptype = iaptype;
      prepared.push_back (entry);
    }

  // AP morbido: una passata IN PIU' (le altre restano intatte), con gli LLR
  // di llrc spostati verso il messaggio dello slot precedente. iaptype=9 la
  // distingue nei log e nel campo nap della riga emessa.
  if (ft2_ap_soft_attivo () && !lapcqonly && ndepth0 != 1
      && ncontest == 0 /* il rapporto contest non deve farsi trascinare */)
    {
      std::array<signed char, kFt2Bits> bits {};
      if (decodium::apstorico::trova_messaggio (f_for_ap, ft2_ap_msg_hz (),
                                                ft2_ap_soft_min_ms (), ft2_ap_soft_max_ms (),
                                                bits.data (), decodium::apstorico::kModoFt2) == 1)
        {
          std::array<signed char, kFt2Bits> scrambled {};
          for (int i = 0; i < kFt2Bits; ++i)
            {
              scrambled[static_cast<size_t> (i)] = static_cast<signed char> (
                  (static_cast<int> (bits[static_cast<size_t> (i)])
                   + state.rvec[static_cast<size_t> (i)]) & 1);
            }
          std::array<signed char, kFt2Codeword> codeword {};
          if (encode_codeword77 (scrambled, &codeword))
            {
              g_ft2_soft_tentativi.fetch_add (1);
              float const mag = ft2_ap_soft_mag ();
              PreparedPass entry;
              entry.llr = llrc;
              entry.apmask.fill (0);
              for (int i = 0; i < kFt2Codeword; ++i)
                {
                  float const spinta = codeword[static_cast<size_t> (i)] ? mag : -mag;
                  entry.llr[static_cast<size_t> (i)] += spinta;
                }
              entry.ipass = npasses + 2;
              entry.iaptype = 9;
              stage7_debug_log_llr_state (entry.ipass, entry.iaptype, f_for_ap, entry.llr, entry.apmask);
              prepared.push_back (entry);
            }
        }
    }

  // Passata COERENTE: una in piu' (le altre restano intatte), con le metriche
  // calcolate proiettando le ipotesi di tono sulla fase del canale stimata dai
  // simboli di sincronismo, invece di ignorarla. Vedi ft2_coerente_attivo() e
  // ftx_ft2_bitmetrics_coherent_c. Nessun bit imposto: e' un insieme di LLR
  // come gli altri cinque, giudicato da CRC, plausibilita' e gate allo stesso
  // modo.
  if (llr_coerente != nullptr)
    {
      coherentLane = static_cast<int> (prepared.size ());
      PreparedPass entry;
      entry.llr = *llr_coerente;
      entry.apmask.fill (0);
      entry.ipass = npasses + 3;
      entry.iaptype = 0;
      stage7_debug_log_llr_state (entry.ipass, entry.iaptype, f_for_ap, entry.llr, entry.apmask);
      prepared.push_back (entry);
      if (weightedPhase && *weightedPhase != *llr_coerente)
        {
          entry.llr = *weightedPhase;
          entry.ipass = npasses + 4;
          stage7_debug_log_llr_state (entry.ipass, entry.iaptype, f_for_ap, entry.llr, entry.apmask);
          prepared.push_back (entry);
        }
      if (alignedPhase)
        {
          entry.aligned = true;
          entry.llr = *alignedPhase;
          entry.ipass = npasses + 5;
          stage7_debug_log_llr_state (entry.ipass, entry.iaptype, f_for_ap, entry.llr, entry.apmask);
          prepared.push_back (entry);
          if (jointPhase && *jointPhase != *alignedPhase)
            {
              entry.llr = *jointPhase;
              entry.joint = true;
              entry.ipass = npasses + 6;
              stage7_debug_log_llr_state (entry.ipass, entry.iaptype, f_for_ap, entry.llr, entry.apmask);
              prepared.push_back (entry);
            }
        }
      else if (localPhase)
        {
          // Both estimates use the same samples. Average instead of adding
          // evidence, so conflicting signs reduce confidence in that bit.
          for (int i = 0; i < kFt2Codeword; ++i)
            entry.llr[i] = 0.5f * (entry.llr[i] + (*localPhase)[i]);
          entry.ipass = npasses + 4;
          stage7_debug_log_llr_state (entry.ipass, entry.iaptype, f_for_ap, entry.llr, entry.apmask);
          prepared.push_back (entry);
        }
    }

  // Tipo 8: VERIFICA DIRETTA del messaggio atteso, fuori dall'LDPC.
  //
  // Passare i 77 bit come a priori al decoder non basta: con 77 bit imposti
  // l'OSD deve ancora indovinare i 14 bit d'informazione liberi fra quelli
  // rumorosi, e sotto la soglia non ci riesce (misurato: a -19 dB con
  // nd_max=1 nessuna decodifica). Ma il messaggio noto determina CRC e
  // parita': la parola di codice compatibile e' UNA, e la domanda "questo
  // segnale c'e'?" si risponde confrontandola con i 174 LLR. E' la statistica
  // "bit" di lab/neural/train/predict.py, che nel modello vale +6,5 dB.
  //
  // Priorita': le decodifiche normali del blocco vincono; la verifica entra
  // solo se il blocco non ha prodotto niente (in fondo alla funzione).
  DecodePassResult atteso;
  if (ft2_ap_msg_attivo () && !lapcqonly && ndepth0 != 1)
    {
      std::array<signed char, kFt2Bits> bits {};
      if (decodium::apstorico::trova_messaggio (f_for_ap, ft2_ap_msg_hz (),
                                                ft2_ap_msg_min_ms (), ft2_ap_msg_max_ms (),
                                                bits.data (), decodium::apstorico::kModoFt2) == 1)
        {
          g_ft2_msg_tentativi.fetch_add (1);
          std::array<signed char, kFt2Bits> scrambled {};
          for (int i = 0; i < kFt2Bits; ++i)
            {
              scrambled[static_cast<size_t> (i)] = static_cast<signed char> (
                  (static_cast<int> (bits[static_cast<size_t> (i)])
                   + state.rvec[static_cast<size_t> (i)]) & 1);
            }
          std::array<signed char, kFt2Codeword> codeword {};
          if (encode_codeword77 (scrambled, &codeword))
            {
              float disaccordo = 0.0f;
              float totale = 0.0f;
              int nhard = 0;
              for (int i = 0; i < kFt2Codeword; ++i)
                {
                  float const l = llrc[static_cast<size_t> (i)];
                  int const hard = l > 0.0f ? 1 : 0;   // Decodium: positivo = bit 1
                  float const mag = std::fabs (l);
                  totale += mag;
                  if (hard != static_cast<int> (codeword[static_cast<size_t> (i)]))
                    {
                      disaccordo += mag;
                      ++nhard;
                    }
                }
              float const nd = totale > 0.0f ? disaccordo / totale : 1.0f;

              float tone = -1.0f;
              std::array<int, kFt2Nn> tones {};
              if (symbol_mags && message77_to_ft2_tones (bits, &tones))
                {
                  float num = 0.0f;
                  float den = 0.0f;
                  for (int k = 0; k < kFt2Nn; ++k)
                    {
                      if (ft2_symbol_is_costas (k))
                        {
                          continue;
                        }
                      float const* m = symbol_mags + k * 4;
                      float const sum = m[0] + m[1] + m[2] + m[3];
                      float const hit = m[tones[static_cast<size_t> (k)] & 3];
                      num += hit - (sum - hit) / 3.0f;
                      den += sum;
                    }
                  tone = den > 0.0f ? num / den : 0.0f;
                }

              stage7_debug_logf ("atteso f=%.1f nd=%.3f nhard=%d tone=%.3f soglie=%.3f/%.3f",
                                 f_for_ap, nd, nhard, tone, ft2_ap_msg_nd_max (),
                                 ft2_ap_msg_tone_min ());
              if (std::getenv ("DECODIUM_FT2_AP_MSG_LOG"))
                {
                  std::fprintf (stderr, "[APMSG] f=%.1f nd=%.3f nhard=%d tone=%.3f\n",
                                f_for_ap, static_cast<double> (nd), nhard, static_cast<double> (tone));
                  std::fflush (stderr);
                }
              if (nd <= ft2_ap_msg_nd_max () || tone >= ft2_ap_msg_tone_min ())
                {
                  QByteArray decoded;
                  if (unpack_message77_with_context (bits, context, &decoded)
                      && is_plausible_ft2_decoded_message (decoded)
                      && !ft2_another_message (base, start, codeword))
                    {
                      atteso.ok = true;
                      atteso.stop_candidate = true;
                      atteso.message_fixed = decoded;
                      atteso.bits = bits;
                      atteso.iaptype = 8;
                      atteso.selected_pass = npasses + 1;
                      atteso.nharderror = nhard;
                      atteso.maxosd = -1;
                      atteso.dmin = disaccordo;
                    }
                }
            }
        }
    }

  if (prepared.empty ())
    {
      return atteso.ok ? atteso : result;
    }

  // The scalar decoder's deep OSD dominates runtime on pre-AVX2 CPUs.
  // Keep BP and all AP passes/validation, but use one order-1 OSD search
  // on the channel LLRs instead of four order-3 searches per pass.
  // A pre-AVX2 x86-64 CPU running the superldpc SSE2 backend does not need
  // this: it decodes the batch like the AVX2 build (about 10% slower), and
  // the 2 s compatibility deadline above still guards the whole decode.
  bool const compatibility = !superldpc_is_available_c ()
                             && superldpc_active_tier_c () == 0;
  int maxosd = compatibility ? 0 : 3;
  if (!doosd)
    {
      maxosd = -1;
    }

  int const nprep = static_cast<int> (prepared.size ());
  std::vector<float> batch_llr (static_cast<size_t> (nprep) * kFt2Codeword);
  std::vector<signed char> batch_apmask (static_cast<size_t> (nprep) * kFt2Codeword);
  for (int k = 0; k < nprep; ++k)
    {
      std::copy (prepared[static_cast<size_t> (k)].llr.begin (),
                 prepared[static_cast<size_t> (k)].llr.end (),
                 batch_llr.begin () + static_cast<size_t> (k) * kFt2Codeword);
      std::copy (prepared[static_cast<size_t> (k)].apmask.begin (),
                 prepared[static_cast<size_t> (k)].apmask.end (),
                 batch_apmask.begin () + static_cast<size_t> (k) * kFt2Codeword);
    }
  std::vector<signed char> batch_msg (static_cast<size_t> (nprep) * kFt2Message91);
  std::vector<signed char> batch_cw (static_cast<size_t> (nprep) * kFt2Codeword);
  std::vector<int> batch_ntype (static_cast<size_t> (nprep));
  std::vector<int> batch_nhard (static_cast<size_t> (nprep));
  std::vector<float> batch_dmin (static_cast<size_t> (nprep));

  // Taratura FT2: soglia stretta sui bit ribaltati, contro i fantasmi.
  superldpc_set_ft8_mode_c (0);
  if (!compatibility)
    {
      superldpc_set_ft2_max_hard_c (max_hard);
      static bool const traceBits = std::getenv ("DECODIUM_FT2_TRACE_BITS") != nullptr;
      auto traceLane = [&] (int k, int lane) {
        auto const& pass = prepared[k];
        std::array<float, kFt2Codeword> delta {};
        // With input clipping correction disabled the exported difference
        // is posterior minus raw input. Read it before the next SIMD call.
        if (superldpc_extrinsic174_91_v2_c (pass.llr.data (), 3, lane, 0, 1.e6f, delta.data ()) != 0) return;
        char header[96];
        std::snprintf (header, sizeof header, "FT2BITS %.3f %d %d %d", f_for_ap,
                       pass.ipass, pass.iaptype, batch_nhard[k]);
        QByteArray row (header);
        row.reserve (2048);
        for (int j = 0; j < kFt2Codeword; ++j)
          {
            row.append (' ');
            row.append (QByteArray::number (pass.llr[j], 'g', 6));
            row.append (pass.llr[j] + delta[j] > 0.f ? '+' : '-');
          }
        row.append ('\n');
        std::fwrite (row.constData (), 1, row.size (), stderr);
      };
      superldpc_decode174_91_batch_c (nprep, batch_llr.data (), batch_apmask.data (),
                                     91, maxosd, 3,
                                     batch_msg.data (), batch_cw.data (),
                                     batch_ntype.data (), batch_nhard.data (),
                                     batch_dmin.data ());
      // Only a single batch has addressable posteriors for all its lanes.
      bool const traceNear = traceBits && !averaged && std::fabs (f_for_ap - nfqso) <= 2.f;
      if (traceNear && nprep <= 16)
        for (int k = 0; k < nprep; ++k) traceLane (k, k);
      if (scores && coherentLane >= 0 && nprep <= 16
          && !stage7_should_cancel ()
          && std::all_of (batch_nhard.begin (), batch_nhard.end (), [] (int h) { return h < 0; }))
        {
          std::array<float, kFt2Codeword> ext {};
          int const k = coherentLane;
          auto& pass = prepared[k];
          if (superldpc_extrinsic174_91_v2_c (pass.llr.data (), 3, k, 1, 2.0f, ext.data ()) == 0)
            {
              // Keep the first extrinsic estimate fixed to avoid feeding the
              // second demapping decision back into its own symbol prior.
              static bool const multiSymbol = [] {
                auto e = std::getenv ("DECODIUM_FT2_MULTISYMBOL");
                return e && e[0] == '1';
              } ();
              static bool const driftFit = [] {
                auto e = std::getenv ("DECODIUM_FT2_BICM_DRIFT");
                return !e || e[0] != '0';
              } ();
              static bool const fineTiming = [] {
                auto e = std::getenv ("DECODIUM_FT2_FINE_TIMING");
                return !e || e[0] != '0';
              } ();
              static bool const localNoise = [] {
                auto e = std::getenv ("DECODIUM_FT2_LOCAL_NOISE");
                return !e || e[0] != '0';
              } ();
              int const phaseMode = ft2_phase_mode ();
              float const phaseStep = phaseMode == 2 ? 0.34906585f : 0.174532925f;
              int const attempts = phaseMode == 3 ? 9 : phaseMode ? 8 : 7;
              static bool const fastQso = [] {
                auto flag = std::getenv ("DECODIUM_FT2_QSO_FAST");
                return flag && flag[0] == '1';
              } ();
              // Each retry uses the same fixed extrinsic estimate. Decode
              // independent metrics together, retaining their original order.
              bool const batchRetries = fastQso && ft2_qso_pilot () && qso_progress > 0
                  && ncontest == 0 && setup.apbits[29] <= 1 && !traceNear;
              constexpr int capacity = 9;
              std::array<float, capacity * kFt2Codeword> retryLlr;
              std::array<signed char, capacity * kFt2Codeword> retryMask;
              std::array<int, capacity> retryPass;
              int count = 0;
              for (int attempt = 0; attempt < attempts && batch_nhard[k] < 0; ++attempt)
                {
                  if (attempt == 2 && !multiSymbol) continue;
                  if (attempt == 3 && !driftFit) continue;
                  if ((attempt == 4 || attempt == 5) && !fineTiming) continue;
                  if (attempt == 6 && !localNoise) continue;
                  if (stage7_should_cancel ()) break;
                  if (attempt == 0) ftx_ft2_bicm_c (scores, ext.data (), pass.llr.data ());
                  else if (attempt == 1) refine_phase_llr (scores, ext.data (), pass.llr.data ());
                  else if (attempt == 2) window_phase_llr (scores, ext.data (), pass.llr.data ());
                  else if (attempt == 3) ftx_ft2_drift_llr_c (scores, ext.data (), pass.llr.data ());
                  else if (attempt == 8)
                    {
                      if (!ftx_ft2_adaptive_carrier_c (scores, ext.data (), pass.llr.data ())) continue;
                    }
                  else if (attempt == 7) ftx_ft2_phase_marginal_c (scores, ext.data (), phaseStep, pass.llr.data ());
                  else if (attempt == 6) ftx_ft2_local_noise_llr_c (scores, ext.data (), pass.llr.data ());
                  else ftx_ft2_timing_llr_c (scores, ext.data (), attempt == 4 ? -1.5f : 1.5f,
                                             pass.llr.data ());
                  pass.ipass = npasses + 5 + attempt;
                  stage7_debug_log_llr_state (pass.ipass, pass.iaptype, f_for_ap, pass.llr, pass.apmask);
                  if (batchRetries)
                    {
                      std::copy_n (pass.llr.data (), kFt2Codeword, retryLlr.data () + count * kFt2Codeword);
                      std::copy_n (pass.apmask.data (), kFt2Codeword, retryMask.data () + count * kFt2Codeword);
                      retryPass[count++] = pass.ipass;
                      continue;
                    }
                  superldpc_decode174_91_batch_c (1, pass.llr.data (), pass.apmask.data (),
                      91, maxosd, 3, batch_msg.data () + k * kFt2Message91,
                      batch_cw.data () + k * kFt2Codeword, &batch_ntype[k], &batch_nhard[k], &batch_dmin[k]);
                  if (traceNear) traceLane (k, 0);
                }
              if (count && !stage7_should_cancel ())
                {
                  std::array<signed char, capacity * kFt2Message91> messages {};
                  std::array<signed char, capacity * kFt2Codeword> words {};
                  std::array<int, capacity> types {}, hard {};
                  std::array<float, capacity> distances {};
                  superldpc_decode174_91_batch_c (count, retryLlr.data (), retryMask.data (),
                      91, maxosd, 3, messages.data (), words.data (), types.data (), hard.data (), distances.data ());
                  int lane = 0;
                  while (lane + 1 < count && hard[lane] < 0) ++lane;
                  pass.ipass = retryPass[lane];
                  std::copy_n (retryLlr.data () + lane * kFt2Codeword, kFt2Codeword, pass.llr.data ());
                  std::copy_n (messages.data () + lane * kFt2Message91, kFt2Message91, batch_msg.data () + k * kFt2Message91);
                  std::copy_n (words.data () + lane * kFt2Codeword, kFt2Codeword, batch_cw.data () + k * kFt2Codeword);
                  batch_ntype[k] = types[lane];
                  batch_nhard[k] = hard[lane];
                  batch_dmin[k] = distances[lane];
                }
            }
        }
      // Require independent phase agreement
      // between Costas and the complete symbols of the known prefix.
      static bool const cqPilot = [] {
        auto e = std::getenv ("DECODIUM_FT2_CQ_PILOT");
        return e ? e[0] == '1' : ft2_prime_v4 ();
      } ();
      if ((cqPilot || ft2_qso_pilot ()) && scores && coherentLane >= 0 && ncontest == 0 && doosd
          && !stage7_should_cancel ()
          && std::all_of (batch_nhard.begin (), batch_nhard.end (), [] (int h) { return h < 0; }))
        {
          constexpr int sync[4][4] = {{0,1,2,3},{1,0,3,2},{3,2,1,0},{2,3,0,1}};
          auto tone = [scores] (int s, int k) {
            return Complex (scores[4*s+k], scores[412+4*s+k]);
          };
          Complex anchors {};
          float energy = 0.f;
          for (int s = 0; s < kFt2Nn; ++s)
            {
              if (s % 33 < 4) anchors += tone (s, sync[s/33][s%33]);
              for (int k = 0; k < 4; ++k) energy += std::norm (tone (s,k));
            }
          float const noise = energy / 412.f;
          // Use only calls already permitted by the current AP stage. Never
          // constrain the reply flag, report or sign-off for a direct QSO.
          for (int type : {1, 3, 2})
            {
              if (stage7_should_cancel () || batch_nhard[coherentLane] >= 0) break;
              if (type == 1 ? !cqPilot : !ft2_qso_pilot ()) continue;
              if (std::none_of (prepared.begin (), prepared.end (),
                    [type] (PreparedPass const& p) { return p.iaptype == type; })) continue;
              int const count = type == 3 ? 58 : 29;
              auto const* signs = type == 1 ? state.mcq.data () : setup.apbits.data ();
              Complex prefix {};
              for (int j = 0; j + 1 < count; j += 2)
                prefix += tone (4+j/2, 2*(signs[j] > 0) + (signs[j+1] > 0));
              float const agreement = std::real (prefix * std::conj (anchors));
              float const scale = type == 3 ? 1.5f : 1.f;
              if (!(agreement > 24.f * scale * noise
                    && std::norm (prefix + anchors) > 240.f * scale * noise)) continue;
              int const k = coherentLane;
              auto& pass = prepared[k];
              auto const rotation = std::conj (prefix + anchors) / std::abs (prefix + anchors);
              std::array<float, 412> projected {};
              std::array<float, kFt2Codeword> neutral {};
              for (int i = 0; i < 412; ++i)
                projected[i] = std::real (rotation * tone (i/4, i%4));
              ftx_ft2_bicm_c (projected.data (), neutral.data (), pass.llr.data ());
              pass.iaptype = type;
              pass.ipass = npasses + 14;
              pass.apmask.fill (0);
              for (int j = 0; j < count; ++j)
                {
                  pass.apmask[j] = 1;
                  pass.llr[j] = apmag * signs[j];
                }
              // Standard type 1. Only CQ fixes the reply flag.
              for (int j : {57,58,74,75,76})
                {
                  if (type != 1 && j < 74) continue;
                  pass.apmask[j] = 1;
                  pass.llr[j] = ((j == 76) != bool (state.rvec[j])) ? apmag : -apmag;
                }
              superldpc_decode174_91_batch_c (1, pass.llr.data (), pass.apmask.data (),
                  91, maxosd, 3, batch_msg.data () + k * kFt2Message91,
                  batch_cw.data () + k * kFt2Codeword, &batch_ntype[k], &batch_nhard[k], &batch_dmin[k]);
            }
        }
      // Restart only failed joint accumulation batches. A uniform change
      // in confidence preserves hard signs and normalized distance.
      static bool const jointRestart = [] {
        auto flag = std::getenv ("DECODIUM_FT2_ACCUMULO_RESTART");
        return !flag || flag[0] != '0';
      } ();
      if (jointPhase && jointRestart && !stage7_should_cancel ()
          && std::all_of (batch_nhard.begin (), batch_nhard.end (), [] (int h) { return h < 0; }))
        for (int k = 0; k < nprep; ++k)
          {
            auto& pass = prepared[k];
            if (!pass.joint) continue;
            auto const original = pass.llr;
            // Read the original posterior before any restart overwrites it.
            std::array<float, kFt2Codeword> ext {};
            static bool const useExtrinsic = [] {
              auto flag = std::getenv ("DECODIUM_FT2_ACCUMULO_EXTRINSIC");
              return !flag || flag[0] != '0';
            } ();
            bool const remap = useExtrinsic && jointScores && !scores && nprep <= 16
                && superldpc_extrinsic174_91_v2_c (original.data (), 3, k, 1, 2.f, ext.data ()) == 0;
            constexpr float scales[] = {0.7f, 1.35f};
            for (int attempt = 0; attempt < (remap ? 3 : 2); ++attempt)
              {
                if (stage7_should_cancel ()) break;
                if (attempt == 2)
                  ftx_ft2_bicm_c (jointScores, ext.data (), pass.llr.data ());
                else
                  for (int j = 0; j < kFt2Codeword; ++j) pass.llr[j] = original[j] * scales[attempt];
                superldpc_decode174_91_batch_c (1, pass.llr.data (), pass.apmask.data (),
                    91, maxosd, 3, batch_msg.data () + k * kFt2Message91,
                    batch_cw.data () + k * kFt2Codeword, &batch_ntype[k], &batch_nhard[k], &batch_dmin[k]);
                stage7_debug_logf ("joint restart attempt=%d nharderror=%d", attempt, batch_nhard[k]);
                if (batch_nhard[k] >= 0) break;
              }
          }
      superldpc_set_ft2_max_hard_c (0);
    }

  for (int k = 0; k < nprep; ++k)
    {
      if (stage7_should_cancel ())
        {
          return result;
        }
      if (compatibility)
        {
          // Decode lazily: accept the first valid pass and honour cancellation
          // between short scalar calls, without computing an entire batch.
          ftx_decode174_91_c (prepared[static_cast<size_t> (k)].llr.data (),
                              91, maxosd, 1,
                              prepared[static_cast<size_t> (k)].apmask.data (),
                              batch_msg.data () + static_cast<size_t> (k) * kFt2Message91,
                              batch_cw.data () + static_cast<size_t> (k) * kFt2Codeword,
                              batch_ntype.data () + k, batch_nhard.data () + k,
                              batch_dmin.data () + k);
        }
      // Reuse the last failed output lane only after all ordinary lanes failed.
      bool const extra = prime && k == nprep - 1 && !atteso.ok && syncQuality >= 18
          && std::all_of (batch_nhard.begin (), batch_nhard.end (), [] (int h) { return h < 0; })
          && !stage7_should_cancel () && prime->begin (f_for_ap, syncQuality, nfqso);
      if (extra)
        {
          auto mixed = prime_short::consensus (llra, llrb, llrc);
          result.correction = prime_short::refine (base, kFt2NdMax, start,
              1.f / kFt2FreqDtScale, ftx_ft2_bitmetrics_c, 2.83f, syncQuality, mixed);
          std::array<signed char, kFt2Codeword> blind {};
          superldpc_decode174_91_c (mixed.data (), 91, maxosd, 2, blind.data (),
              batch_msg.data () + k * kFt2Message91, batch_cw.data () + k * kFt2Codeword,
              &batch_ntype[k], &batch_nhard[k], &batch_dmin[k]);
          prime->finish (batch_nhard[k]);
          if (stage7_should_cancel ()) return result;
          for (int pass = 0; pass < 14 && batch_nhard[k] < 0 && base
               && start >= 0 && start <= kFt2NdMax - kFt2NSeg; ++pass)
            {
              if (pass >= 3)
                {
                  if (pass >= 7 && (start < 2 || start > kFt2NdMax - kFt2NSeg - 2)) break;
                  if (!prime->beginSweep (f_for_ap, syncQuality, nfqso, pass - 3)) break;
                }
              else if (pass == 2 ? !prime->beginDrift (syncQuality)
                  : pass == 0 ? !prime->beginPhase (f_for_ap, syncQuality, nfqso)
                            : (start < 2 || start > kFt2NdMax - kFt2NSeg - 2
                               || !prime->beginTiming (syncQuality)))
                {
                  if (!prime->sweepLeft) break;
                  pass = 2;
                  continue;
                }
              result.phaseAttempt = true;
              result.correction = {};
              auto phase = pass >= 3 ? prime_short::sweepLLR (base + start, 2.83f, pass - 3, 1.f / kFt2FreqDtScale, result.correction)
                  : pass == 2 ? prime_short::driftLLR (base + start)
                  : pass == 0 ? prime_short::phaseLLR (base + start, 2.83f)
                  : prime_short::alternate (base + start, 2.83f, result.correction.samples);
              superldpc_decode174_91_c (phase.data (), 91, maxosd, pass >= 11 ? 3 : 2, blind.data (),
                  batch_msg.data () + k * kFt2Message91, batch_cw.data () + k * kFt2Codeword,
                  &batch_ntype[k], &batch_nhard[k], &batch_dmin[k]);
              prime->finish (batch_nhard[k]);
              if (stage7_should_cancel ()) return result;
            }
        }
      int const ipass = extra ? 1 : prepared[static_cast<size_t> (k)].ipass;
      int const iaptype = extra ? 0 : prepared[static_cast<size_t> (k)].iaptype;
      std::array<signed char, kFt2Message91> message91 {};
      std::copy_n (batch_msg.begin () + static_cast<size_t> (k) * kFt2Message91,
                   kFt2Message91, message91.begin ());
      int const ntype = batch_ntype[static_cast<size_t> (k)];
      int const nharderror = batch_nhard[static_cast<size_t> (k)];
      float const dmin = batch_dmin[static_cast<size_t> (k)];
      (void) ntype;
      stage7_debug_logf ("pass=%d iaptype=%d maxosd=%d nharderror=%d dmin=%.3f",
                        ipass, iaptype, maxosd, nharderror, dmin);
      if (!any_message_bits (message91))
        {
          continue;
        }
      if (iaptype == 9)
        {
          g_ft2_soft_successi.fetch_add (1);
        }

      // Il gate anti-fantasma che stava qui e' stato consolidato dentro il
      // decoder, in Detector/FtxLdpc.cpp (ldpc174_reject_by_nd): li' agisce
      // sul CANDIDATO invece che sul risultato finale, quindi l'OSD puo'
      // ancora cercarne uno migliore, e vale anche per FT8 e FT4, che usano
      // lo stesso decoder. Include entrambi i criteri sviluppati qui -- nd
      // e numero di bit ribaltati -- piu' l'esclusione dei bit noti per
      // ipotesi a priori dal calcolo di nd, senza la quale il loro |LLR|
      // grande gonfia il denominatore e disattiva il gate proprio quando
      // l'AP e' attivo.
      //
      // Soglie: DECODIUM_LDPC_ND_MAX (0,075) e DECODIUM_LDPC_MAX_HARD (30).
      // I vecchi nomi DECODIUM_FT2_LDPC_* restano riconosciuti.
      if (nharderror < 0)
        {
          continue;
        }

      result.stop_candidate = true;

      std::array<signed char, kFt2Bits> message77 {};
      for (int i = 0; i < kFt2Bits; ++i)
        {
          message77[static_cast<size_t> (i)] =
              static_cast<signed char> ((message91[static_cast<size_t> (i)] + state.rvec[static_cast<size_t> (i)]) & 1);
        }

      // The CQ prior fixes the first call. A Field Day acknowledgement
      // (type 0.3/0.4 with R set) instead requires two station calls.
      if (iaptype == 1 && message77[56] && !message77[74] && !message77[75] && !message77[76])
        {
          int const n3 = 4*message77[71] + 2*message77[72] + message77[73];
          if (n3 == 3 || n3 == 4)
            {
              result.stop_candidate = false;
              continue;
            }
        }
      QByteArray decoded;
      if (!unpack_message77_with_context (message77, context, &decoded))
        {
          stage7_debug_logf ("pass=%d unpack failed after nharderror=%d", ipass, nharderror);
          break;
        }

      if (!is_plausible_ft2_decoded_message (decoded))
        {
          stage7_debug_logf ("pass=%d rejected implausible decode=\"%s\"",
                             ipass, decoded.constData ());
          result.stop_candidate = false;
          continue;
        }

      stage7_debug_logf ("pass=%d decoded=\"%s\" nharderror=%d dmin=%.3f",
                         ipass, decoded.constData (), nharderror, dmin);

      // Traccia il messaggio accanto al suo nharderror: serve a tarare la
      // soglia del gate sul traffico vero invece che sul rumore sintetico.
      if (std::getenv ("DECODIUM_FT2_LDPC_ND_LOG"))
        {
          std::fprintf (stderr, "[NDMSG] nharderror=%d dmin=%.2f msg=\"%s\"\n",
                        nharderror, static_cast<double> (dmin), decoded.constData ());
          std::fflush (stderr);
        }
      result.ok = true;
      result.message_fixed = decoded;
      result.bits = message77;
      result.iaptype = iaptype;
      result.selected_pass = ipass;
      result.primeLdpc = extra;
      result.aligned = !extra && prepared[static_cast<size_t> (k)].aligned;
      result.joint = !extra && prepared[static_cast<size_t> (k)].joint;
      result.nharderror = nharderror;
      result.maxosd = maxosd;
      result.dmin = dmin;
      return result;
    }

  if (atteso.ok)
    {
      return atteso;
    }
  return result;
}

int count_matches (int const* actual, int const* expected, int count)
{
  int matches = 0;
  for (int i = 0; i < count; ++i)
    {
      if (actual[i] == expected[i])
        {
          ++matches;
        }
    }
  return matches;
}

void copy_decode_row (int index, float sync, int snr, float dt, float freq, int nap, float qual,
                      std::array<signed char, kFt2Bits> const& bits,
                      QByteArray const& decoded,
                      float* syncs, int* snrs, float* dts, float* freqs, int* naps, float* quals,
                      signed char* bits77, char* decodeds)
{
  if (syncs) syncs[index] = sync;
  snrs[index] = snr;
  dts[index] = dt;
  freqs[index] = freq;
  naps[index] = nap;
  quals[index] = qual;
  std::copy (bits.begin (), bits.end (), bits77 + index * kFt2Bits);
  fill_fixed_chars (decodeds + index * kFt2DecodedChars, kFt2DecodedChars, decoded);
}

void clear_outputs (float* syncs, int* snrs, float* dts, float* freqs, int* naps, float* quals,
                    signed char* bits77, char* decodeds, int* nout)
{
  if (syncs) std::fill_n (syncs, kFt2MaxLines, 0.0f);
  if (snrs) std::fill_n (snrs, kFt2MaxLines, 0);
  if (dts) std::fill_n (dts, kFt2MaxLines, 0.0f);
  if (freqs) std::fill_n (freqs, kFt2MaxLines, 0.0f);
  if (naps) std::fill_n (naps, kFt2MaxLines, 0);
  if (quals) std::fill_n (quals, kFt2MaxLines, 0.0f);
  if (bits77) std::fill_n (bits77, kFt2MaxLines * kFt2Bits, static_cast<signed char> (0));
  if (decodeds) std::fill_n (decodeds, kFt2MaxLines * kFt2DecodedChars, ' ');
  if (nout) *nout = 0;
}

struct FadingPlace
{
  float hz;
  int start;      // samples at 1333 Hz from the beginning of the window
  float sync;

  bool beside (FadingPlace const& other, float most_hz, int most_samples) const
  {
    return std::fabs (hz - other.hz) <= most_hz && std::abs (start - other.start) <= most_samples;
  }
};

// A transmission is whole in a dozen windows of the live decoder, 100 ms apart, and what the
// tracker cannot read in one it cannot read in the next. These are the places it has been to: it
// goes back only when more of the neighbours have come out of the audio.
struct FadingMemory
{
  struct Visit { long long start; float hz; int neighbours; };
  long long end {-1};
  std::vector<Visit> visits;
};
using FadingMemories = std::array<FadingMemory, 2>;   // of the ordinary searches, of the second ones
DECODIUM_THREAD_OBJECT (FadingMemories, g_ft2FadingMemories, {});

// What a type of a priori takes for granted of the message: bits not scrambled, -1 for the others.
struct FadingSupposed
{
  int type;
  float hz, reach;      // where
  std::array<signed char, kFt2Bits> bits;
};

// My call as the one that is called; in a QSO, near RX, also that of the other station.
std::vector<FadingSupposed> fading_supposed (Stage7State const& state, ApSetup const& setup, int ncontest,
                                             int qso_progress, int nfqso)
{
  std::vector<FadingSupposed> list;
  if (setup.apbits[0] > 1 || ncontest == 3 || ncontest == 4 || ncontest > 5) return list;
  auto const suppose = [&] (int type, size_t count, float hz, float reach) {
    list.push_back ({type, hz, reach, {}});
    list.back ().bits.fill (-1);
    for (size_t i = 0; i < count; ++i)
      list.back ().bits[i] = static_cast<signed char> ((setup.apbits[i] > 0) != (state.rvec[i] != 0));
  };
  if (qso_progress > 0 && setup.apbits[29] <= 1) suppose (3, 58, static_cast<float> (nfqso), 75.0f);
  suppose (2, 29, 0.0f, 1.0e6f);
  return list;
}

// Whether a standard message ends with a locator: the 15 bits after the two calls hold one up to
// 32400 and a report above, so 99 words of 100 that noise makes up have a locator. RR73 is sent
// as the locator that it also is, 32373.
bool fading_locator (std::array<signed char, kFt2Bits> const& bits)
{
  int const i3 = 4 * bits[74] + 2 * bits[75] + bits[76];
  int field = 0;
  for (size_t i = 59; i < 74; ++i) field = 2 * field + bits[i];
  return (i3 == 1 || i3 == 2) && field <= 32400 && field != 32373;
}

// `places` were left undecoded, `decoded` are the signals already out of `dd`. Calls
// row (place, start, esn0, nap, bits, message) for every message. False when told to stop.
template<class Stopped, class Row>
bool decode_fading_places (std::array<float, kFt2NMax>& dd, std::vector<FadingPlace> places,
                           std::vector<FadingPlace> const& decoded, std::vector<FadingSupposed> const& supposed,
                           decodium::txmsg::Decode77Context& context, Stopped&& stopped, Row&& row)
{
  using decodium::ftx::ShortFading;
  // Nats that a word must explain. Those near the right one pass the CRC once in a thousand
  // messages, with up to 58 in the windows of the live decoder, or 48 when one call was supposed.
  // They make up one station at least: less is enough when all were already heard, or when the
  // locator of the new one is in its country. With both calls supposed only 19 bits are left to
  // make up. But the other station is there also when it answers somebody else, and its call
  // alone earns up to 20 nats: "MYCALL HIS R KI89" came out with 28 while HIS was sending RR73 to
  // another, 11 of them outside its call. The answers to me earn more than 20 there, all but one
  // in a hundred, and the locator of such a word must be in the country of the other station.
  struct Need { float heard, placed, alone; };
  constexpr Need kNeed {50.0f, 60.0f, 60.0f}, kNeedOfSender {44.0f, 50.0f, 50.0f}, kNeedOfMe {44.0f, 48.0f, 55.0f},
                 kNeedOfBoth {25.0f, 25.0f, 25.0f};
  constexpr float kNeedBesideHim = 20.0f;
  constexpr float kNeighbour = 170.0f;    // Hz; the width of a signal
  struct Candidate { FadingPlace place; ShortFading tracker; };

  bool const live = g_ft2WindowEnd >= 0;
  long long const origin = live ? (g_ft2WindowEnd - kFt2NMax) / kFt2NDown : 0;
  FadingMemory& memory = g_ft2FadingMemories[g_ft2SecondSearch ? 1 : 0];
  std::vector<FadingMemory::Visit> visits;
  if (live && g_ft2WindowEnd >= memory.end)    // or the audio has started again
    for (FadingMemory::Visit const& visit : memory.visits)
      if (visit.start >= origin - 800) visits.push_back (visit);    // the search goes back to -688

  std::vector<Complex> samples (kFt2NdMax);
  int newdata = 1;
  auto const lock = [&] (Candidate& candidate) {
    ftx_ft2_downsample_c (dd.data (), &newdata, candidate.place.hz, samples.data ());
    newdata = 0;
    return candidate.tracker.lock (samples.data (), kFt2NdMax, candidate.place.start); };

  std::sort (places.begin (), places.end (), [] (FadingPlace const& a, FadingPlace const& b) { return a.sync > b.sync; });
  std::vector<FadingPlace> seen;
  std::vector<Candidate> candidates;
  for (FadingPlace const& place : places)
    {
      if (stopped ()) return false;
      if (place.start > kFt2NdMax - kFt2NSeg) continue;     // the end of it is still to come
      if (std::any_of (decoded.begin (), decoded.end (), [&] (FadingPlace const& p) { return p.beside (place, 5.0f, 24); })
          || std::any_of (seen.begin (), seen.end (), [&] (FadingPlace const& p) { return p.beside (place, 2.5f, 12); })) continue;
      seen.push_back (place);
      if (live)
        {
          long long const start = origin + place.start;
          int const neighbours = static_cast<int> (std::count_if (decoded.begin (), decoded.end (), [&] (FadingPlace const& p) {
            return p.beside (place, kNeighbour, kFt2NSeg); }));
          auto const visit = std::find_if (visits.begin (), visits.end (), [&] (FadingMemory::Visit const& v) {
            return std::fabs (v.hz - place.hz) <= 2.5f && std::llabs (v.start - start) <= 12; });
          if (visit == visits.end ()) visits.push_back ({start, place.hz, neighbours});
          else if (visit->neighbours < neighbours) visit->neighbours = neighbours;
          else continue;
        }
      candidates.emplace_back ();
      candidates.back ().place = place;
      if (!lock (candidates.back ())) candidates.pop_back ();
    }

  std::sort (candidates.begin (), candidates.end (), [] (Candidate const& a, Candidate const& b) {
    return a.tracker.likelihood () > b.tracker.likelihood (); });
  for (size_t i = 0; i < candidates.size (); ++i)
    {
      if (stopped ()) return false;
      FadingPlace const place = candidates[i].place;
      ShortFading& tracker = candidates[i].tracker;
      std::array<signed char, kFt2Bits> bits {};
      QByteArray message;
      int nap = 0;
      auto const read = [&] (int type, signed char const* known, Need const& need) {
        nap = type;
        return tracker.decode (known, [&] (ShortFading::Word const& word) {
          bits = word.message;
          if (word.information < need.heard || !unpack_message77_with_context (bits, &context, &message)
              || !is_plausible_ft2_decoded_message (message)) return false;
          using Support = decodium::ftx::HeardCalls::Support;
          auto& calls = decodium::ftx::heard_calls ();
          std::string const text = message.trimmed ().toStdString ();
          if (type == 3
              && (tracker.information_outside (word, 29, 58) < kNeedBesideHim
                  || (fading_locator (bits) && calls.support (text, bits.data (), type) != Support::place)))
            return false;
          if (word.information >= kNeed.alone) return true;
          if (!calls.believe_rest (text, bits.data ())) return false;
          if (word.information >= need.alone) return true;
          Support const support = calls.support (text, bits.data (), type);
          return support == Support::station || (support == Support::place && word.information >= need.placed); }); };
      bool found = read (0, nullptr, kNeed);
      for (size_t k = 0; k < supposed.size () && !found; ++k)
        if (std::fabs (place.hz - supposed[k].hz) <= supposed[k].reach)
          found = read (supposed[k].type, supposed[k].bits.data (), supposed[k].type == 3 ? kNeedOfBoth : kNeedOfMe);
      if (!found)
        {
          // The stations decoded here a moment ago may be sending again.
          char senders[kFt2StoricoMaxIpotesi][decodium::apstorico::kLunghezzaCall] {};
          int const count = decodium::apstorico::vicini (place.hz, ft2_storico_hz (), kFt2StoricoMaxIpotesi, senders,
                                                         decodium::apstorico::kModoFt2);
          for (int k = 0; k < count && !found; ++k)
            {
              int call[29] {};
              if (ftx_ft8_ap_bits_mittente_c (senders[k], call) != 1) continue;
              std::array<signed char, kFt2Bits> known;
              known.fill (-1);
              for (size_t b = 0; b < 29; ++b) known[29 + b] = call[b] > 0 ? 1 : 0;
              found = read (7, known.data (), kNeedOfSender);
            }
        }
      std::array<int, kFt2Nn> tones {};
      if (!found || !message77_to_ft2_tones (bits, &tones)) continue;
      float const start = static_cast<float> (place.start) + tracker.delay ();
      ftx_subtract_ft2_c (dd.data (), tones.data (), place.hz, start * kFt2FreqDtScale);
      newdata = 1;
      row (place, start, tracker.esn0 (), nap, bits, message);
      // Its neighbours are clearer now, and what looked like a station may have been part of it.
      for (size_t k = i + 1; k < candidates.size ();)
        if (std::fabs (candidates[k].place.hz - place.hz) <= kNeighbour && !lock (candidates[k]))
          candidates.erase (candidates.begin () + static_cast<std::ptrdiff_t> (k));
        else ++k;
    }
  if (live)
    {
      memory.end = g_ft2WindowEnd;
      memory.visits = std::move (visits);
    }
  return true;
}

void decode_ft2_stage7 (short const* iwave, int nqsoprogress, int nfqso, int nfa, int nfb,
                        int ndepth, int ncontest, QString const& mycall, QString const& hiscall,
                        float* syncs, int* snrs, float* dts, float* freqs, int* naps, float* quals,
                        signed char* bits77, char* decodeds, int* nout)
{
  prime_short::recovered.clear ();
  clear_outputs (syncs, snrs, dts, freqs, naps, quals, bits77, decodeds, nout);
  if (!iwave || !snrs || !dts || !freqs || !naps || !quals || !bits77 || !decodeds || !nout)
    {
      return;
    }

  CompatibilityBudget const budget;
  auto const deadline = compatibility_deadline;
  int ndecodes = 0;
  Stage7State& state = stage7_state ();
  ensure_tweaks (state);
  ensure_symbol_tables (state);
  // Chi non dice l'ora decodifica uno slot dopo l'altro.
  if (!g_ft2_ora_detta) decodium::apstorico::imposta_ora (decodium::apstorico::ora (decodium::apstorico::kModoFt2) + 3750, decodium::apstorico::kModoFt2);
  // Marca temporale unica per tutti i candidati di questo ciclo (dump LLR).
  double const inizio_ciclo_utc = llr_dump_adesso_utc ();
  decodium::txmsg::Decode77Context context = make_decode77_context (mycall, hiscall);
  auto abort_if_cancelled = [&state, &ndecodes, nout] () {
    if (!stage7_should_cancel ())
      {
        return false;
      }
    reset_average_state (state);
    if (nout)
      {
        // A compatibility time limit ends the search, not the valid results
        // already collected. Explicit stop/mode-change cancellation still
        // discards them as before.
        *nout = stage7_cancel_requested ().load (std::memory_order_relaxed)
            ? 0 : std::min (ndecodes, kFt2MaxLines);
      }
    return true;
  };
  if (abort_if_cancelled ())
    {
      return;
    }

  ApSetup const ap_setup = build_ap_setup (state, mycall, hiscall, &context);

  // Accumulo fra slot: identita' dello SLOT (non della chiamata), le voci
  // troppo vecchie decadono. Vedi ft2_accumulo_slot_id() per il motivo:
  // senza questo, in aria (dove questa funzione gira ogni 100 ms) l'eta'
  // sarebbe misurata in centesimi di slot invece che in slot, e ogni voce
  // decadrebbe ben prima della ripetizione vera 3,75 s dopo.
  bool const accumulo = !g_ft2SecondSearch && ft2_accumulo_attivo ();
  if (accumulo)
    {
      state.accumulo_call = ft2_accumulo_slot_id ();
      // The UI can switch off and on between worker calls. Discard old spectra
      // here on the worker, even if it never observed the disabled state.
      auto const generation = g_ft2_accumulo_generation.load ();
      for (auto& v : state.accumulo)
        {
          if (v.valid && (state.accumulo_generation != generation
                          || state.accumulo_call < v.last_call
                          || state.accumulo_call - v.last_call > ft2_accumulo_max_age ()))
            {
              v = Stage7State::AccumuloVoce {};
            }
        }
      state.accumulo_generation = generation;
    }

  std::array<float, kFt2NMax> dd {};
  for (int i = 0; i < kFt2NMax; ++i)
    {
      dd[static_cast<size_t> (i)] = static_cast<float> (iwave[i]);
    }

  int const qso_progress = std::max (0, std::min (5, nqsoprogress));
  int const ndepth0 = ndepth & 7;
  static bool const removeCarrier = [] {
    auto flag = std::getenv ("DECODIUM_FT2_REMOVE_CARRIER");
    return !flag || flag[0] != '0';
  } ();
  if (removeCarrier && ndepth0 >= 3 && nfb > nfa && nfb - nfa <= 300
      && nfqso >= nfa && nfqso <= nfb && g_ft2AsyncIbHi < g_ft2AsyncIbLo
      && g_ft2ExpectHi < g_ft2ExpectLo)
    ftx_ft2_clean_carriers_c (dd.data (), nfqso);
  bool dosubtract = true;
  bool doosd = true;
  int nsp = 4;
  if (ndepth0 == 2)
    {
      nsp = 3;
      doosd = false;
    }
  else if (ndepth0 <= 1)
    {
      nsp = 1;
      dosubtract = false;
      doosd = false;
    }

  float syncmin = 0.80f;
  if (ndepth0 >= 2) syncmin = 0.78f;
  if (ndepth0 >= 3) syncmin = 0.70f;

  int nwork_decodes = 0;
  int nd1 = 0;
  int nd2 = 0;
  float best_sync_avg = -99.0f;
  float best_f1_avg = 0.0f;
  int best_ibest_avg = 0;
  bool got_candidate = false;
  std::array<float, kFt2Rows * 3> best_bm {};
  std::vector<Complex> best_spectra_avg;
  std::vector<QByteArray> seen_decodes;
  seen_decodes.reserve (kFt2MaxLines);
  bool const fading = ft2_fading_on ();
  std::vector<FadingPlace> decodedPlaces, undecodedPlaces;

  std::array<float, kFt2Nh1> savg {};
  std::array<float, kFt2Nh1> sbase {};
  std::array<float, 2 * kFt2MaxCand> candidate {};
  std::array<Complex, kFt2NdMax> cd2 {};
  std::array<Complex, kFt2NdMax> cb {};
  std::array<Complex, kFt2NSeg> cd {};
  std::array<float, kFt2Rows * 3> bitmetrics {};

  int primeRemaining = prime_short::enabled () ? 4 : 0;
  prime_short::Budget primeBudget (2, primeRemaining && ndepth0 >= 3);
  // Keep the normal SIC chain intact. At most one extra tuned candidate,
  // on an isolated copy, after all ordinary passes and cancellation checks.
  std::vector<float> alternate29;
  bool swapped29 = false;
  float carrier29 = 0.f;
  int anchor31 = -1;
  bool try29 = primeRemaining && ndepth0 >= 3 && prime_sic::shortModes ();
  static bool const primeV3 = [] {
    auto flag = std::getenv ("DECODIUM_FT2_PRIMESYNC_V3");
    return ft2_prime_v4 () || (flag && flag[0] == '1');
  } ();
  static int const primeMode = [] {
    auto flag = std::getenv ("DECODIUM_FT2_PRIMESYNC");
    if (flag && flag[0] == '0') return 0;
    if (flag && flag[0] == '1') return 1;
    return 2;
  } ();
  static int const cochannelMs = [] {
    auto flag = std::getenv ("DECODIUM_FT2_COCHANNEL_MS");
    // V4 may run an additional pilot decode on the residual. Keep the
    // caller's outer deadline and any explicit cochannel budget authoritative.
    return flag ? std::clamp (std::atoi (flag), 0, 100) : (ft2_prime_v4 () ? 65 : 45);
  } ();
  bool const allowCochannel = cochannelMs && primeMode == 2 && ndepth0 >= 3
      && !accumulo && !(ndepth & 16) && nfqso >= nfa && nfqso <= nfb
      && nfqso > 10 && nfqso < 4990 && nfb > nfa && ft2_sync_candidates_mode () == 1
      && g_ft2ExpectHi < g_ft2ExpectLo && ft2_genie_f () <= 0.f;
  int cochannelCenter = -1;
  std::vector<float> wave, quad;
  for (int pass = 1; pass <= nsp + (allowCochannel ? 2 : 1); ++pass)
    {
      bool const cochannel = allowCochannel && pass > nsp;
      int const isp = cochannel ? 1 : pass;
      if (cochannel)
        {
          if (abort_if_cancelled ()) return;
          // Only a single accepted near-RX station can seed this search.
          // Neither attempt changes the number of slots in AP history.
          if (ndecodes != 1 || std::fabs (freqs[0] - nfqso) > 7.f
              || naps[0] == 7 || naps[0] == 8) break;
          bool const track = pass == nsp + 1;
          if (track)
            {
              // Share one cooperative deadline across both fits and the LDPC
              // passes. CompatibilityBudget restores the outer deadline.
              auto const limit = std::chrono::steady_clock::now () + std::chrono::milliseconds (cochannelMs);
              if (compatibility_deadline == std::chrono::steady_clock::time_point {} || limit < compatibility_deadline)
                compatibility_deadline = limit;
              cochannelCenter = static_cast<int> (std::lround ((dts[0] + .5f) / kFt2FreqDtScale));
              if (cochannelCenter < kFt2Nss || cochannelCenter + kFt2NSeg + kFt2Nss > kFt2NdMax) break;
              std::array<signed char, kFt2Bits> bits {};
              std::copy_n (bits77, kFt2Bits, bits.begin ());
              std::array<int, kFt2Nn> tones {};
              if (!message77_to_ft2_tones (bits, &tones)) break;
              wave.resize ((kFt2Nn + 2) * kFt2Nsps);
              quad.resize (wave.size ());
              ftx_ft2_reference_iq_c (tones.data (), nfqso, wave.data (), quad.data ());
            }
          else if (std::fabs (freqs[0] - nfqso) > 3.f) break;
          std::vector<short> residual (iwave, iwave + kFt2NMax);
          int const start = cochannelCenter * kFt2NDown - kFt2Nsps;
          bool const fitted = track
              ? decodium::ft2::cancel_tracking (residual, wave, quad, start, kFt2Nsps, 12000, stage7_should_cancel)
              : decodium::ft2::cancel_constant (residual, wave, quad, start, kFt2Nsps, true, 1.f, stage7_should_cancel);
          if (abort_if_cancelled ()) return;
          if (!fitted) continue;
          std::copy (residual.begin (), residual.end (), dd.begin ());
        }
      int local_rescue_budget = stage7_local_rescue_budget ();
      int drift_rescue_budget = ft2_drift_rescue_budget ();
      if (abort_if_cancelled ())
        {
          return;
        }
      bool const residual29 = isp > nsp;
      if (residual29)
        {
          if (alternate29.empty ()) break;
          std::swap_ranges (alternate29.begin (), alternate29.end (), dd.begin ());
          swapped29 = true;
        }
      else if (isp == 2)
        {
          if (nwork_decodes == 0)
            {
              if (alternate29.empty ()) break;
              pass = nsp;
              continue;
            }
          nd1 = nwork_decodes;
        }
      else if (isp == 3)
        {
          nd2 = nwork_decodes - nd1;
          if (nd2 == 0)
            {
              pass = nsp;
              continue;
            }
        }
      else if (isp == 4)
        {
          int const nd3 = nwork_decodes - nd1 - nd2;
          if (nd3 == 0)
            {
              pass = nsp;
              continue;
            }
        }

      float syncmin_pass = syncmin;
      if (isp >= 2) syncmin_pass *= 0.88f;
      if (isp >= 3) syncmin_pass *= 0.76f;

      if (stage7_trace_pass_only (isp))
        {
          char tag[64];
          std::snprintf (tag, sizeof(tag), "pass=%d before getcand", isp);
          stage7_debug_log_dd_state (tag, dd.data (), kFt2NMax);
        }

      int ncand = 0;
      ftx_getcandidates2_c (dd.data (), static_cast<float> (nfa), static_cast<float> (nfb),
                            syncmin_pass, static_cast<float> (nfqso), kFt2MaxCand,
                            savg.data (), candidate.data (), &ncand, sbase.data ());
      if (stage7_trace_pass_only (isp))
        {
          stage7_debug_logf ("pass=%d ncand=%d", isp, ncand);
        }

      // Candidati dal sincronismo: vedi ftx_ft2_sync_candidates_c.
      if (int const sync_mode = ft2_sync_candidates_mode (); !cochannel && sync_mode > 0)
        {
          std::array<float, 64> sf {};
          std::array<float, 64> ss {};
          int const ns = ftx_ft2_sync_candidates_c (dd.data (), kFt2NMax, static_cast<float> (nfa),
                                                    static_cast<float> (nfb),
                                                    ft2_sync_candidates_count (), sf.data (), ss.data ());
          std::array<float, 2 * kFt2MaxCand> merged {};
          int nm = 0;
          for (int k = 0; k < ns && nm < kFt2MaxCand; ++k)
            {
              if (ss[static_cast<size_t> (k)] < ft2_sync_candidates_min_score ())
                {
                  continue;
                }
              merged[static_cast<size_t> (nm * 2)] = sf[static_cast<size_t> (k)];
              merged[static_cast<size_t> (nm * 2 + 1)] =
                  decodium::ftx::four_tone_ratio (savg, sbase, sf[static_cast<size_t> (k)]);
              ++nm;
            }
          if (sync_mode == 1)
            {
              int const nsync = nm;
              int const legacy_max = ft2_sync_candidates_legacy ();
              for (int j = 0; j < ncand && nm < kFt2MaxCand; ++j)
                {
                  if (legacy_max > 0 && nm - nsync >= legacy_max)
                    {
                      break;
                    }
                  float const fj = candidate[static_cast<size_t> (j * 2)];
                  bool vicino = false;
                  for (int k = 0; k < nsync && !vicino; ++k)
                    {
                      vicino = std::fabs (merged[static_cast<size_t> (k * 2)] - fj) < 10.0f;
                    }
                  if (!vicino)
                    {
                      merged[static_cast<size_t> (nm * 2)] = fj;
                      merged[static_cast<size_t> (nm * 2 + 1)] = candidate[static_cast<size_t> (j * 2 + 1)];
                      ++nm;
                    }
                }
            }
          candidate = merged;
          ncand = nm;
          // A weak reply at the tuned frequency may be hidden by stronger peaks.
          // Keep the ordinary sync and LDPC checks for this extra hypothesis.
          if (sync_mode == 1 && g_ft2ExpectHi < g_ft2ExpectLo && nfb > nfa && nfb - nfa <= 300
              && nfqso >= nfa && nfqso <= nfb && ncand < kFt2MaxCand)
            {
              bool covered = false;
              for (int j = 0; j < ncand; ++j)
                if (std::fabs (candidate[2 * j] - nfqso) <= 1.0f)
                  {
                    covered = true;
                    break;
                  }
              if (!covered)
                {
                  candidate[2 * ncand] = static_cast<float> (nfqso);
                  candidate[2 * ncand + 1] = decodium::ftx::four_tone_ratio (savg, sbase, nfqso);
                  ++ncand;
                }
            }
        }

      // Candidato ATTESO: dove la memoria ha un messaggio sentito due slot
      // fa e la ricerca non ha trovato niente entro la tolleranza, si forza un
      // candidato a quella frequenza. Per lui i cancelli del sincronismo
      // (smax, segmento 1, badsync, nsync) non valgono: la verifica la fa
      // l'LDPC con i 77 bit noti, che in FT8 non ha prodotto un falso su
      // ipotesi sbagliate, correlate o rumore puro.
      std::array<unsigned char, kFt2MaxCand> cand_atteso {};
      std::array<unsigned char, kFt2MaxCand> cand_genie {};   // solo banco, vedi ft2_genie_f
      std::array<unsigned char, kFt2MaxCand> cand_expect {};  // F5: risposta attesa nel tempo
      if (!cochannel && ft2_ap_msg_attivo () && ndepth0 != 1)
        {
          std::array<float, 16> fmem {};
          int const nmem = decodium::apstorico::frequenze_messaggi (
              ft2_ap_msg_min_ms (), ft2_ap_msg_max_ms (), fmem.data (),
              static_cast<int> (fmem.size ()), decodium::apstorico::kModoFt2);
          for (int k = 0; k < nmem && ncand < kFt2MaxCand; ++k)
            {
              float const fm = fmem[static_cast<size_t> (k)];
              if (fm < static_cast<float> (nfa) || fm > static_cast<float> (nfb))
                {
                  continue;
                }
              // Se un candidato NORMALE e' gia' vicino a fm non serve un altro
              // slot, ma quel candidato deve avere comunque l'esenzione: senza,
              // resta soggetto ai cancelli del sincronismo e li perde lo stesso
              // se il segnale e' debole -- il motivo per cui il tipo 8 serve.
              // (Misurato: senza questa marcatura, la conferma crolla da 8/10
              // a 3/10 e poi 0/10 fra 8 e 12 Hz di deriva, perche' la ricerca
              // normale comincia a proporre un candidato proprio in quella
              // fascia e la forzatura si fermava li'.)
              int vicino = -1;
              for (int j = 0; j < ncand; ++j)
                {
                  if (std::fabs (candidate[static_cast<size_t> (j * 2)] - fm) <= ft2_ap_msg_hz ())
                    {
                      vicino = j;
                      break;
                    }
                }
              if (vicino >= 0)
                {
                  cand_atteso[static_cast<size_t> (vicino)] = 1;
                  continue;
                }
              candidate[static_cast<size_t> (ncand * 2)] = fm;
              candidate[static_cast<size_t> (ncand * 2 + 1)] = 1.0f;
              cand_atteso[static_cast<size_t> (ncand)] = 1;
              ++ncand;
              g_ft2_msg_candidati.fetch_add (1);
              stage7_debug_logf ("pass=%d candidato atteso f=%.1f", isp, fm);
            }
        }

      // Stessa idea, ma dalla memoria dei MITTENTI invece che dei messaggi
      // interi (DECODIUM_FT2_STORICO=0 la spegne). Copre molto di piu': il messaggio
      // intero si ritrova nel 48,8% dei casi e solo entro 25-35 s, il mittente
      // nell'86,2% ed entro dieci cicli, cioe' 37 s. Il banco del 16/9 ha
      // mostrato che cio' che si perde lo perde l'aggancio, non il
      // decodificatore: qui si da' un candidato dove una stazione e' attesa,
      // esente dai cancelli del sincronismo come quelli del tipo 8.
      if (!cochannel && ft2_storico_attivo () && ndepth0 != 1)
        {
          std::array<float, 24> fmit {};
          int const nmit = decodium::apstorico::frequenze_mittenti (
              ft2_storico_hz (), fmit.data (), static_cast<int> (fmit.size ()), decodium::apstorico::kModoFt2);
          for (int k = 0; k < nmit && ncand < kFt2MaxCand; ++k)
            {
              float const fm = fmit[static_cast<size_t> (k)];
              if (fm < static_cast<float> (nfa) || fm > static_cast<float> (nfb))
                {
                  continue;
                }
              int vicino = -1;
              for (int j = 0; j < ncand; ++j)
                {
                  if (std::fabs (candidate[static_cast<size_t> (j * 2)] - fm) <= ft2_storico_hz ())
                    {
                      vicino = j;
                      break;
                    }
                }
              if (vicino >= 0)
                {
                  cand_atteso[static_cast<size_t> (vicino)] = 1;
                  continue;
                }
              candidate[static_cast<size_t> (ncand * 2)] = fm;
              candidate[static_cast<size_t> (ncand * 2 + 1)] = 1.0f;
              cand_atteso[static_cast<size_t> (ncand)] = 1;
              ++ncand;
              g_ft2_storico_candidati.fetch_add (1, std::memory_order_relaxed);
              stage7_debug_logf ("pass=%d candidato dal mittente f=%.1f", isp, fm);
            }
        }

      // Genie del sincronismo (SOLO banco di misura, vedi ft2_genie_f): un
      // candidato alla frequenza vera, esente dai cancelli, nessun bit noto.
      // Se la ricerca normale ha gia' un candidato entro ft2_genie_hz, e'
      // quello a ricevere l'esenzione, cosi' la curva misura il costo dei
      // cancelli e della lista insieme. Con la variabile assente non entra.
      if (float const fg = ft2_genie_f ();
          fg > 0.0f && ndepth0 != 1 && ncand < kFt2MaxCand
          && fg >= static_cast<float> (nfa) && fg <= static_cast<float> (nfb))
        {
          int vicino = -1;
          for (int j = 0; j < ncand; ++j)
            {
              if (std::fabs (candidate[static_cast<size_t> (j * 2)] - fg) <= ft2_genie_hz ())
                {
                  vicino = j;
                  break;
                }
            }
          if (vicino >= 0)
            {
              cand_atteso[static_cast<size_t> (vicino)] = 1;
              cand_genie[static_cast<size_t> (vicino)] = 1;
            }
          else
            {
              candidate[static_cast<size_t> (ncand * 2)] = fg;
              candidate[static_cast<size_t> (ncand * 2 + 1)] = 1.0f;
              cand_atteso[static_cast<size_t> (ncand)] = 1;
              cand_genie[static_cast<size_t> (ncand)] = 1;
              ++ncand;
            }
          stage7_debug_logf ("pass=%d genie f=%.1f in_lista=%d", isp, fg, vicino >= 0 ? 1 : 0);
        }

      // F5: la risposta attesa, a frequenza nota e in un intervallo di tempo
      // noto. Un candidato normale gia' vicino riceve l'esenzione e la finestra
      // temporale ristretta; altrimenti se ne aggiunge uno.
      if (g_ft2ExpectHi >= g_ft2ExpectLo && ndepth0 != 1 && g_ft2ExpectF > 0.0f
          && g_ft2ExpectF >= static_cast<float> (nfa) && g_ft2ExpectF <= static_cast<float> (nfb))
        {
          int vicino = -1;
          for (int j = 0; j < ncand; ++j)
            {
              if (std::fabs (candidate[static_cast<size_t> (j * 2)] - g_ft2ExpectF) <= 5.0f)
                {
                  vicino = j;
                  break;
                }
            }
          if (vicino >= 0)
            {
              cand_atteso[static_cast<size_t> (vicino)] = 1;
              cand_expect[static_cast<size_t> (vicino)] = 1;
            }
          else if (ncand < kFt2MaxCand)
            {
              candidate[static_cast<size_t> (ncand * 2)] = g_ft2ExpectF;
              candidate[static_cast<size_t> (ncand * 2 + 1)] = 1.0f;
              cand_atteso[static_cast<size_t> (ncand)] = 1;
              cand_expect[static_cast<size_t> (ncand)] = 2;   // forzato
              ++ncand;
            }
          g_ft2_expect_candidati.fetch_add (1, std::memory_order_relaxed);
        }

      // Accumulo fra slot: ogni stazione in tabella vale un candidato atteso
      // alla sua frequenza, esente dai cancelli, come il tipo 8. E' il
      // sincronismo accumulato nella forma piu' semplice: una stazione vista
      // una volta viene riprovata negli slot successivi anche se da sola non
      // passerebbe piu' la ricerca.
      if (accumulo && ndepth0 != 1)
        {
          for (auto const& v : state.accumulo)
            {
              if (!v.valid || v.decoded_call == state.accumulo_call) continue;
              if (v.f < static_cast<float> (nfa) || v.f > static_cast<float> (nfb)) continue;
              int vicino = -1;
              for (int j = 0; j < ncand; ++j)
                {
                  if (std::fabs (candidate[static_cast<size_t> (j * 2)] - v.f) <= ft2_accumulo_hz ())
                    {
                      vicino = j;
                      break;
                    }
                }
              if (vicino >= 0)
                {
                  cand_atteso[static_cast<size_t> (vicino)] = 1;
                }
              else if (ncand < kFt2MaxCand)
                {
                  candidate[static_cast<size_t> (ncand * 2)] = v.f;
                  candidate[static_cast<size_t> (ncand * 2 + 1)] = 1.0f;
                  cand_atteso[static_cast<size_t> (ncand)] = 1;
                  ++ncand;
                }
            }
        }

      // Try the tuned frequency last. A stronger, unrelated Costas peak
      // can hide a weak reply at a different start time.
      int retry = -1;
      int alternate = -1;
      int coherent = -1;
      int prime = -1;
      bool subtractedNearRx = false;
      std::array<int, 3> primaryTime {};
      bool offsetTried = false;
      if (cochannel)
        {
          ncand = 1;
          retry = 0;
          candidate[0] = static_cast<float> (nfqso);
          candidate[1] = decodium::ftx::four_tone_ratio (savg, sbase, nfqso);
        }
      bool const allowTuned = !cochannel && isp == 1 && !accumulo && ndepth0 >= 3 && nfb > nfa
          && nfqso >= nfa && nfqso <= nfb && ncand < kFt2MaxCand
          && g_ft2ExpectHi < g_ft2ExpectLo && ft2_sync_candidates_mode () == 1;
      if (allowTuned && nfb - nfa <= 300)
        {
          retry = ncand++;
          candidate[2 * retry] = static_cast<float> (nfqso);
          candidate[2 * retry + 1] = decodium::ftx::four_tone_ratio (savg, sbase, nfqso);
          static bool const secondPeak = [] {
            auto flag = std::getenv ("DECODIUM_FT2_SECOND_PEAK");
            return !flag || flag[0] != '0';
          } ();
          if (secondPeak && ncand < kFt2MaxCand)
            {
              alternate = ncand++;
              candidate[2 * alternate] = candidate[2 * retry];
              candidate[2 * alternate + 1] = candidate[2 * retry + 1];
              static bool const commonPhase = [] {
                auto flag = std::getenv ("DECODIUM_FT2_COSTAS_COHERENT");
                return flag && flag[0] == '1';
              } ();
              if ((commonPhase || primeV3 || ft2_phase_mode () == 3) && ncand < kFt2MaxCand)
                {
                  coherent = ncand++;
                  candidate[2 * coherent] = candidate[2 * retry];
                  candidate[2 * coherent + 1] = candidate[2 * retry + 1];
                }
            }
        }
      if (residual29)
        {
          ncand = 1;
          if (prime_sic::aligned () && anchor31>=0 && anchor31<=kFt2NdMax - 103*32)
            {
              ncand = 2;
              candidate[2] = carrier29;
            }
          candidate[0] = carrier29;
          candidate[1] = decodium::ftx::four_tone_ratio (savg, sbase, carrier29);
          candidate[3] = candidate[1];
          cand_atteso[1] = cand_expect[1] = cand_genie[1] = 0;
          cand_atteso[0] = cand_expect[0] = cand_genie[0] = 0;
          retry = alternate = coherent = -1;
        }
      else if (allowTuned && primeMode && ncand < kFt2MaxCand)
        {
          prime = ncand++;
          candidate[2 * prime] = static_cast<float> (nfqso);
          candidate[2 * prime + 1] = decodium::ftx::four_tone_ratio (savg, sbase, nfqso);
        }
      int newdata = 1;
      for (int icand = 0; icand < ncand; ++icand)
        {
          bool const tuned = icand == retry || icand == alternate || icand == coherent || icand == prime;
          // Only the experimental narrow search probes the original spectrum.
          if (icand == prime && !subtractedNearRx && (primeMode == 2 || retry < 0)) break;
          if (!cochannel && tuned && ndecodes > 0)
            {
              // A decoded neighbour may have masked the tuned signal.
              // Keep skipping ordinary retries, then refresh the spectrum
              // once for PrimeSync after subtraction.
              if (prime < 0 || ndecodes >= kFt2MaxLines) break;
              if (icand != prime) continue;
            }
          if (icand == prime && (subtractedNearRx || ndecodes > 0)) newdata = 1;
          if (abort_if_cancelled ())
            {
              return;
            }
          bool const atteso = cand_atteso[static_cast<size_t> (icand)] != 0;
          float const f0 = candidate[static_cast<size_t> (icand * 2)];
          float const snr = candidate[static_cast<size_t> (icand * 2 + 1)] - 1.0f;
          std::array<SegmentSearchTrace, 3> search_trace {};
          std::array<float, kFt2NMax> const dd_before_candidate = dd;
          if (!stage7_trace_active () || stage7_trace_match (isp, f0))
            {
              stage7_debug_logf ("pass=%d cand=%d/%d f0=%.1f snr_est=%.3f",
                                isp, icand + 1, ncand, f0, snr);
            }

          ftx_ft2_downsample_c (dd.data (), &newdata, f0, cd2.data ());
          newdata = 0;
          // The residual retry always demodulates at f0. Preserve its unscaled
          // samples because sync and demodulation use different normalizations.
          if (icand == prime) cb = cd2;

          float sum2 = 0.0f;
          for (size_t i = 0; i < cd2.size (); ++i)
            {
              sum2 += std::norm (cd2[i]);
            }
          float const rawEnergy = sum2;
          sum2 /= static_cast<float> (kFt2NdMax);
          if (sum2 > 0.0f)
            {
              float const scale = 1.0f / std::sqrt (sum2);
              for (size_t i = 0; i < cd2.size (); ++i)
                {
                  cd2[i] *= scale;
                }
            }

          float segment1_smax = -99.0f;
          bool const expect_window = cand_expect[static_cast<size_t> (icand)] != 0;
          bool const async_incremental = cochannel || g_ft2AsyncIbHi >= g_ft2AsyncIbLo || expect_window;
          int const range_lo = cochannel ? cochannelCenter - 12 : expect_window ? g_ft2ExpectLo : g_ft2AsyncIbLo;
          int const range_hi = cochannel ? cochannelCenter + 12 : expect_window ? g_ft2ExpectHi : g_ft2AsyncIbHi;
          for (int iseg = 1; iseg <= 3; ++iseg)
            {
              if (abort_if_cancelled ())
                {
                  return;
                }
              // F3: un solo segmento, l'intervallo dei frame appena completati.
              if (async_incremental && iseg > 1)
                {
                  continue;
                }
              SegmentSearchTrace& segment_trace = search_trace[static_cast<size_t> (iseg - 1)];
              int ibest = -1;
              int idfbest = 0;
              float smax = -99.0f;

              if (icand == coherent || icand == prime)
                {
                  if (iseg != 1) break;
                  int const lo = async_incremental ? std::max (range_lo, 0) : 216;
                  int const hi = async_incremental ? std::min (range_hi, kFt2NdMax - kFt2NSeg) : 1120;
                  if (hi < lo) break;
                  if (icand == prime && primeMode == 2)
                    ftx_sync2d_scan_c (cd2.data (), kFt2NdMax, lo, hi, 1,
                        state.ctwk2[idf_index (0)].data (), 1, &smax, &ibest);
                  else
                    {
                      auto const peak = icand == prime ? ftx_ft2_primesync_peak_c : ftx_ft2_costas_peak_c;
                      ibest = peak (cd2.data (), kFt2NdMax, lo, hi);
                    }
                  if (ibest < 0) break;
                  if (icand != prime || primeMode != 2)
                    ftx_sync2d_c (cd2.data (), kFt2NdMax, ibest, state.ctwk2[idf_index (0)].data (), 1, &smax);
                }
              bool const aligned31 = residual29 && icand == 1;
              if (aligned31)
                {
                  if (iseg != 1) break;
                  ibest = anchor31;
                  ftx_sync2d_c (cd2.data (), kFt2NdMax, ibest,
                      state.ctwk2[static_cast<size_t> (idf_index (0))].data (), 1, &smax);
                }
              for (int isync = 1; icand != coherent && icand != prime && !aligned31 && isync <= 2; ++isync)
                {
                  if (abort_if_cancelled ())
                    {
                      return;
                    }
                  int const sync_radius = ft2_sync_freq_radius_hz ();
                  int idfmin = -sync_radius;
                  int idfmax = sync_radius;
                  int idfstp = 3;
                  int ibmin = -688;
                  int ibmax = 2024;
                  int ibstp = 4;

                  if (isync == 1 && async_incremental)
                    {
                      ibmin = range_lo;
                      ibmax = range_hi;
                    }
                  else if (isync == 1)
                    {
                      if (iseg == 1)
                        {
                          ibmin = 216;
                          ibmax = 1120;
                        }
                      else if (iseg == 2)
                        {
                          ibmin = 1120;
                          ibmax = 2024;
                        }
                      else
                        {
                          ibmin = -688;
                          ibmax = 216;
                        }
                    }
                  else
                    {
                      // The fine search also has to fit the 33 stored templates.
                      idfmin = std::max (-16, idfbest - 4);
                      idfmax = std::min (16, idfbest + 4);
                      idfstp = 1;
                      ibmin = ibest - 5;
                      ibmax = ibest + 5;
                      ibstp = 1;
                    }

                  if (tuned)
                    {
                      idfmin = -2;
                      idfmax = 2;
                      idfstp = 1;
                    }
                  ibest = -1;
                  idfbest = 0;
                  smax = -99.0f;
                  for (int idf = idfmin; idf <= idfmax; idf += idfstp)
                    {
                      if (abort_if_cancelled ())
                        {
                          return;
                        }
                      // One scan per frequency step: the tweaked sync templates are built once for
                      // all the start offsets (same first-strict-maximum rule as the per-offset loop).
                      float scan_sync = -1.0e30f;
                      int scan_ibest = 0;
                      auto scan = [&] (int lo, int hi) {
                        if (lo > hi) return;
                        float score = 0.f;
                        int pos = 0;
                        ftx_sync2d_scan_c (cd2.data (), kFt2NdMax, lo, hi, ibstp,
                            state.ctwk2[static_cast<size_t> (idf_index (idf))].data (),
                            1, &score, &pos);
                        if (score > scan_sync) { scan_sync = score; scan_ibest = pos; }
                      };
                      if (icand == alternate && isync == 1)
                        {
                          // Exclude half a symbol around the failed peak.
                          int const center = primaryTime[iseg - 1];
                          scan (ibmin, std::min (ibmax, center - 16));
                          scan (std::max (ibmin, center + 16), ibmax);
                        }
                      else scan (ibmin, ibmax);
                      if (scan_sync > smax)
                        {
                          smax = scan_sync;
                          ibest = scan_ibest;
                          idfbest = idf;
                        }
                    }
                  // A short incremental window may be entirely excluded.
                  if (icand == alternate && smax <= 0.f) break;
                }

              if (icand == retry) primaryTime[iseg - 1] = ibest;
              if (icand == alternate && smax <= 0.f) continue;
              // Prefer a comparable peak near an established repetition.
              static bool const trackRepeats = [] {
                char const* flag = std::getenv ("DECODIUM_FT2_ACCUMULO_TRACK");
                return !flag || flag[0] != '0';
              } ();
              if (accumulo && trackRepeats && atteso && !async_incremental
                  && std::fabs (f0 - nfqso) <= 10.0f)
                for (auto const& v : state.accumulo)
                  {
                    if (!v.valid || !v.nslot || v.last_call == state.accumulo_call
                        || std::fabs (v.f - f0) > 10.0f) continue;
                    int const center = static_cast<int> (std::lround (v.dt / kFt2FreqDtScale));
                    if (center < -676 || center > 2012
                        || iseg != (center < 216 ? 3 : center < 1120 ? 1 : 2)) continue;
                    int const df = static_cast<int> (std::lround (v.f - f0));
                    float local = 0.0f;
                    int best = 0, freq = 0;
                    auto scan = [&] (int delta)
                      {
                        if (delta < -16 || delta > 16) return;
                        float score = 0.0f;
                        int pos = 0;
                        ftx_sync2d_scan_c (cd2.data (), kFt2NdMax, center - 12, center + 12, 1,
                            state.ctwk2[static_cast<size_t> (idf_index (delta))].data (), 1, &score, &pos);
                        if (score > local) { local = score; best = pos; freq = delta; }
                      };
                    for (int delta = df - 4; delta <= df + 4; ++delta) scan (delta);
                    if (local < 0.8f * smax)
                      for (int shift = 5; shift <= 8; ++shift)
                        {
                          scan (df - shift);
                          scan (df + shift);
                        }
                    if (local >= 0.8f * smax && local > 0.0f)
                      {
                        smax = local;
                        ibest = best;
                        idfbest = freq;
                      }
                    break;
                  }

              // Genie del tempo (banco, vedi ft2_genie_ibest): per il
              // candidato genie il ritardo e' quello vero e la frequenza fine
              // e' esatta; smax resta quello stimato, serve solo ai cancelli
              // da cui il candidato e' comunque esente.
              const bool exactSync = cand_genie[static_cast<size_t> (icand)] != 0
                                     && ft2_genie_ibest () >= 0;
              if (exactSync) ibest = ft2_genie_ibest ();

              if (iseg == 1)
                {
                  segment1_smax = smax;
                }

              float smaxthresh = 0.60f;
              if (ndepth0 >= 3) smaxthresh = 0.50f;
              if (isp >= 2) smaxthresh *= 0.88f;
              if (isp >= 3) smaxthresh *= 0.76f;
              // The fine search uses integer Hz. Keep fractional truth
              // independent of the coarse candidate grid in benchmark mode.
              float const trace_f1 = exactSync ? ft2_genie_f () : f0 + static_cast<float> (idfbest);
              segment_trace.smax = smax;
              segment_trace.smaxthresh = smaxthresh;
              segment_trace.segment1_smax = segment1_smax;
              segment_trace.f1 = trace_f1;
              segment_trace.ibest = ibest;
              segment_trace.idfbest = idfbest;
              static bool const traceSync = std::getenv ("DECODIUM_FT2_TRACE_SYNC") != nullptr;
              if (traceSync)
                std::fprintf (stderr, "FT2SYNC peak %.3f %d\n", trace_f1, ibest);
              bool const primeRecovered = smax < smaxthresh && !atteso
                  && prime_short::retry (cd2.data (), kFt2NdMax, ibest,
                        state.ctwk2[static_cast<size_t> (idf_index (idfbest))].data (),
                        smax, smaxthresh, primeRemaining);
              if (smax < smaxthresh && !atteso && !primeRecovered)
                {
                  segment_trace.status = kFt2SearchRejectSmax;
                  if (stage7_trace_match (isp, trace_f1))
                    {
                      stage7_debug_logf (
                          "pass=%d cand=%d seg=%d rejected by smax %.3f < %.3f f1=%.3f",
                          isp, icand + 1, iseg, smax, smaxthresh, trace_f1);
                    }
                  continue;
                }
              if (iseg > 1 && smax < segment1_smax && !atteso)
                {
                  segment_trace.status = kFt2SearchRejectSegment1;
                  if (stage7_trace_match (isp, trace_f1))
                    {
                      stage7_debug_logf (
                          "pass=%d cand=%d seg=%d rejected by segment1 %.3f < %.3f f1=%.3f",
                          isp, icand + 1, iseg, smax, segment1_smax, trace_f1);
                    }
                  continue;
                }

              float const f1 = trace_f1;
              segment_trace.f1 = f1;
              if (f1 <= 10.0f || f1 >= 4990.0f)
                {
                  segment_trace.status = kFt2SearchRejectFreq;
                  continue;
                }

              sum2 = rawEnergy;
              if (icand != prime || f1 != f0)
                {
                  ftx_ft2_downsample_c (dd.data (), &newdata, f1, cb.data ());
                  sum2 = 0.0f;
                  for (auto const& sample : cb) sum2 += std::norm (sample);
                }
              sum2 /= static_cast<float> (kFt2NSeg);
              if (sum2 > 0.0f)
                {
                  float const scale = 1.0f / std::sqrt (sum2);
                  for (size_t i = 0; i < cb.size (); ++i)
                    {
                      cb[i] *= scale;
                    }
                }

              // Four candidates of five are noise, and a glance at the whole frame tells: it costs a
              // fifth of the metrics below. Not where someone has asked to search.
              bool const asked = accumulo || cochannel || residual29 || tuned || expect_window || exactSync
                  || primeRecovered || std::fabs (f1 - static_cast<float> (nfqso)) <= 100.0f;
              if (fading && !asked && !decodium::ftx::ShortFading::likely (cb.data (), kFt2NdMax, ibest))
                {
                  segment_trace.status = kFt2SearchRejectGlance;
                  continue;
                }

              extract_ft2_window (cd, cb, ibest);

              // Copia della finestra COSI' COM'E' (deriva zero), prima che il
              // rescue qui sotto riusi cb/cd per i suoi tentativi a
              // freq/tempo. Serve solo se DECODIUM_FT2_DRIFT_SEARCH e' acceso
              // e solo dopo che anche il rescue esistente ha fallito (vedi
              // piu' sotto) -- copiarla sempre e' piu' semplice che tracciare
              // quando serve davvero, e costa un array da kFt2NSeg Complex.
              std::array<Complex, kFt2NSeg> const cd_primary = cd;

              int badsync = 0;
              bitmetrics.fill (0.0f);
              ftx_ft2_bitmetrics_c (cd.data (), bitmetrics.data (), &badsync);
              stage7_debug_compare_bitmetrics_with_reference (
                  cd, bitmetrics, isp, icand + 1, iseg, ibest, f1);
              segment_trace.badsync = badsync;

              // Accumulo fra slot: la finestra di questo candidato entra in
              // tabella. Apre una voce nuova solo se ha passato da sola i
              // cancelli smax e badsync (o solo smax, con apertura larga);
              // a una voce esistente si aggiunge anche un candidato esente.
              if (accumulo)
                {
                  accumulo_raccogli (state, f1, static_cast<float> (ibest) * kFt2FreqDtScale,
                                     smax, cd.data (),
                                     smax >= smaxthresh
                                       && (badsync == 0 || ft2_accumulo_apertura_larga ()));
                }

              if (badsync != 0 && !atteso)
                {
                  segment_trace.status = kFt2SearchRejectBadsync;
                  if (stage7_trace_match (isp, f1))
                    {
                      stage7_debug_logf ("pass=%d cand=%d seg=%d f1=%.1f badsync",
                                        isp, icand + 1, iseg, f1);
                    }
                  continue;
                }

              if ((ndepth & 16) != 0
                  && std::fabs (f1 - static_cast<float> (nfqso)) < 100.0f
                  && smax > best_sync_avg)
                {
                  best_bm = bitmetrics;
                  best_spectra_avg.resize (kFt2Nn * 4);
                  float beta = 0.0f;
                  ftx_ft2_symbol_spectra_c (cd.data (), best_spectra_avg.data (), &beta);
                  best_sync_avg = smax;
                  best_f1_avg = f1;
                  best_ibest_avg = ibest;
                  got_candidate = true;
                }

              int nsync_qual = ft2_sync_quality (bitmetrics.data ());
              segment_trace.nsync = nsync_qual;
              // Diagnostica per capire perche' ACC (accumulo cieco) aggancia
              // poco quando una voce e' gia' aperta: il candidato FORZATO
              // riparte da f0=v.f ma la ricerca fine (idf +-sync_radius) lo
              // riaffina senza vincoli, e su segnale debole l'argmax puo'
              // cadere su un picco di rumore lontano da f0. Se scarto supera
              // ft2_accumulo_hz(), accumulo_trova() in accumulo_raccogli()
              // non trova la voce e la cattura va persa in silenzio (nessun
              // log, perche' quel percorso logga solo da nslot>=2). Solo
              // banco, gated su STAGE7_DEBUG.
              if (accumulo && atteso)
                {
                  stage7_debug_logf (
                      "accumulo-diag: f0=%.1f f1=%.1f scarto=%.1f smax=%.3f badsync=%d nsync=%d in_tolleranza=%d",
                      f0, f1, f1 - f0, smax, badsync, nsync_qual,
                      std::fabs (f1 - f0) <= ft2_accumulo_hz () ? 1 : 0);
                }
              int nsync_qual_min = 13;
              if (ndepth0 >= 3) nsync_qual_min = 10;
              // Limit expensive LDPC retries on poorly synchronized residuals.
              if (primeV3 && cochannel) nsync_qual_min = 14;
              if (primeV3 && icand == coherent) nsync_qual_min = 20;
              // Keep the V3 threshold on the alternate timing. A stronger
              // unrelated peak can displace a valid weak CQ or RR73.
              if (nsync_qual < nsync_qual_min && !atteso)
                {
                  segment_trace.status = kFt2SearchRejectNsync;
                  if (stage7_trace_match (isp, f1))
                    {
                      stage7_debug_logf ("pass=%d cand=%d seg=%d f1=%.1f nsync=%d < %d",
                                        isp, icand + 1, iseg, f1, nsync_qual, nsync_qual_min);
                    }
                  continue;
                }
              segment_trace.status = kFt2SearchAccept;
              undecodedPlaces.push_back ({f1, ibest, smax});
              if (traceSync)
                std::fprintf (stderr, "FT2SYNC input %.3f %d\n", f1, ibest);

              if (!stage7_trace_active () || stage7_trace_match (isp, f1))
                {
                  stage7_debug_logf ("pass=%d cand=%d seg=%d f1=%.1f smax=%.3f nsync=%d ibest=%d",
                                    isp, icand + 1, iseg, f1, smax, nsync_qual, ibest);
                }

              std::array<float, kFt2Codeword> llra {};
              std::array<float, kFt2Codeword> llrb {};
              std::array<float, kFt2Codeword> llrc {};
              std::array<float, kFt2Codeword> llrd {};
              std::array<float, kFt2Codeword> llre {};
              build_llr_sets (bitmetrics.data (), llra, llrb, llrc, llrd, llre);

              float apmag = 0.0f;
              for (size_t i = 0; i < llra.size (); ++i)
                {
                  apmag = std::max (apmag, std::fabs (llra[i]));
                }
              apmag *= 1.1f;

              std::array<float, kFt2Nn * 4> symbol_mags {};
              if (ft2_ap_msg_attivo () || ft2_symbol_margin_log ())
                {
                  ftx_ft2_symbol_mags_c (cd.data (), symbol_mags.data ());
                }

              // Sesta passata cieca con le metriche coerenti, se accesa.
              // Stessa mappatura di build_llr_sets: le 206 righe portano i 174
              // bit in tre blocchi da 58, saltando i simboli di sincronismo.
              std::array<float, kFt2Codeword> llr_coerente {};
              // Use the spare coherent pass near RX in deep narrow searches.
              // Preserve the explicitly requested quadratic metric.
              bool const narrowPhase = retry >= 0 && (cochannel || ndecodes == 0)
                  && std::fabs (f1 - nfqso) <= 6.0f && !ft2_coerente_attivo ();
              bool const usa_coerente = ft2_coerente_attivo () || narrowPhase;
              std::array<float, kFt2Codeword> quadratic {};
              static bool const bicm = [] {
                auto e = std::getenv ("DECODIUM_FT2_BICM");
                return !e || e[0] != '0';
              } ();
              std::array<float, kFt2Nn * 8> toneScores;
              auto scores = bicm && narrowPhase ? toneScores.data () : nullptr;
              if (narrowPhase)
                {
                  build_coherent_llr (cd.data (), quadratic, &llr_coerente, true, scores, icand == coherent);
                }
              else if (usa_coerente)
                {
                  build_coherent_llr (cd.data (), llr_coerente);
                }

              DecodePassResult const decoded = run_decode_passes (
                  state, ap_setup, &context, llra, llrb, llrc, llrd, llre, ndepth0, ncontest,
                  qso_progress, doosd, false, nfqso, f1, false, apmag,
                  ft2_ap_msg_attivo () ? symbol_mags.data () : nullptr,
                  usa_coerente ? &llr_coerente : nullptr,
                  ft2_max_hard_sync (nsync_qual, smax), narrowPhase ? &quadratic : nullptr, scores,
                  nullptr, nullptr, nullptr, nullptr, &primeBudget, nsync_qual, cb.data (), ibest);

              // Gli LLR di questo candidato, con l'esito che il decodificatore
              // di oggi ne ha tratto: il confronto con altri decodificatori si
              // fa offline, sugli stessi dati (doc/superldpc/llr_dump.md).
              llr_dump_scrivi (inizio_ciclo_utc, f1,
                               static_cast<float> (ibest) * kFt2FreqDtScale - 0.5f,
                               smax, decoded.ok, decoded.bits.data (), llra.data ());
              stage7_debug_compare_with_reference (
                  llra, llrb, llrc, llrd, llre, decoded, ndepth0, ncontest, qso_progress,
                  false, nfqso, f1, false, doosd, apmag, mycall, hiscall);

              if (ft2_symbol_margin_log () && decoded.ok)
                {
                  std::array<int, kFt2Nn> tones {};
                  if (message77_to_ft2_tones (decoded.bits, &tones))
                    {
                      for (int k = 0; k < kFt2Nn; ++k)
                        {
                          if (ft2_symbol_is_costas (k))
                            {
                              continue;
                            }
                          float const* m = symbol_mags.data () + k * 4;
                          float const sum = m[0] + m[1] + m[2] + m[3];
                          float const hit = m[tones[static_cast<size_t> (k)] & 3];
                          float const margin = sum > 0.0f ? (hit - (sum - hit) / 3.0f) / sum : 0.0f;
                          std::fprintf (stderr, "[SYMMARGIN] f1=%.1f k=%d margin=%.4f\n",
                                       static_cast<double> (f1), k, static_cast<double> (margin));
                        }
                      std::fflush (stderr);
                    }
                }

              DecodePassResult decoded_best = decoded;
              int ibest_best = ibest;
              float qual_best = nsync_qual;
              float f1_best = f1;
              float const freq_deltas[] = {
                  -0.500f, -0.375f, -0.250f, -0.1875f, -0.125f, -0.0625f,
                   0.0625f, 0.125f,  0.1875f, 0.250f,  0.375f,  0.500f
              };
              int const ibest_deltas[] = {0, -1, 1, -2, 2, -3, 3};

              if (!decoded_best.ok)
                {
                  // Only tuned retries can use the tuned frequency as a
                  // prior. Keep the existing rescue gates and all LDPC/CRC checks.
                  static bool const refineEnabled = [] {
                    char const* flag = std::getenv ("DECODIUM_FT2_REFINE_RETRY");
                    return !flag || flag[0] != '0';
                  } ();
                  // At most one ordinary peak close to RX gets a timing-only retry.
                  // Keep its measured frequency instead of pulling it onto the dial.
                  bool const offsetRetry = retry >= 0 && !tuned && !offsetTried
                      && !atteso && ndecodes == 0 && nsync_qual >= 20
                      && std::fabs (f1 - nfqso) > 2.0f && std::fabs (f1 - nfqso) <= 12.0f;
                  bool const refineRetry = refineEnabled && (tuned || offsetRetry) && nsync_qual >= 18
                      && smax >= smaxthresh + 0.10f && !decoded_best.stop_candidate;
                  if (refineRetry && offsetRetry) offsetTried = true;
                  bool const enable_local_rescue = refineRetry || (
                      local_rescue_budget > 0
                      && isp >= 2
                      && nsync_qual >= 18
                      && smax >= smaxthresh + 0.10f);
                  // Stessa soglia di qualita' di enable_local_rescue ma budget separato
                  // (drift_rescue_budget, vedi ft2_drift_rescue_budget) e MA senza isp>=2:
                  // misurato (6 settembre 2026) che il segnale bersaglio si trova quasi
                  // sempre al PRIMO passaggio, mai a isp>=2, quindi con quel vincolo
                  // questo ramo non scattava mai (vedi il commento piu' esteso vicino al
                  // ciclo che usa questa variabile).
                  bool const enable_drift_rescue =
                      ft2_drift_search_attivo ()
                      && drift_rescue_budget > 0
                      && nsync_qual >= 18
                      && smax >= smaxthresh + 0.10f;
                  if (!enable_local_rescue && !enable_drift_rescue)
                    {
                      if (decoded_best.stop_candidate)
                        {
                          break;
                        }
                      continue;
                    }
                  bool rescued = false;
                  if (enable_local_rescue)
                  {
                  if (!refineRetry) --local_rescue_budget;
                  for (size_t attempt = 0; attempt < (refineRetry ? 1u : std::size (freq_deltas)); ++attempt)
                    {
                      float const rescue_freq_delta = refineRetry ? (offsetRetry ? 0.0f : nfqso - f1)
                                                                 : freq_deltas[attempt];
                      if (abort_if_cancelled ())
                        {
                          return;
                        }
                      float const f1_try = f1 + rescue_freq_delta;
                      if (f1_try <= 10.0f || f1_try >= 4990.0f)
                        {
                          continue;
                        }

                      // Timing-only refinement has one attempt. The original
                      // normalized buffer is still intact on the first attempt.
                      if (attempt != 0 || f1_try != f1)
                        {
                          int rescue_newdata = 0;
                          ftx_ft2_downsample_c (dd.data (), &rescue_newdata, f1_try, cb.data ());
                          sum2 = 0.0f;
                          for (auto const& sample : cb) sum2 += std::norm (sample);
                          sum2 /= static_cast<float> (kFt2NSeg);
                          if (sum2 > 0.0f)
                            {
                              float const scale = 1.0f / std::sqrt (sum2);
                              for (auto& sample : cb) sample *= scale;
                            }
                        }

                      for (int ibest_delta : ibest_deltas)
                        {
                          if (refineRetry && ibest_delta == 0 && f1_try == f1) continue;
                          if (abort_if_cancelled ())
                            {
                              return;
                            }
                          int const ibest_try = (refineRetry ? ibest : ibest_best) + ibest_delta;
                          if (traceSync)
                            std::fprintf (stderr, "FT2SYNC retry %.3f %d\n", f1_try, ibest_try);
                          extract_ft2_window (cd, cb, ibest_try);

                          int badsync_try = 0;
                          bitmetrics.fill (0.0f);
                          ftx_ft2_bitmetrics_c (cd.data (), bitmetrics.data (), &badsync_try);
                          stage7_debug_compare_bitmetrics_with_reference (
                              cd, bitmetrics, isp, icand + 1, iseg, ibest_try, f1_try);
                          if (badsync_try != 0)
                            {
                              continue;
                            }

                          int const nsync_try = ft2_sync_quality (bitmetrics.data ());
                          int nsync_try_min = 13;
                          if (ndepth0 >= 3) nsync_try_min = 10;
                          if (nsync_try < nsync_try_min)
                            {
                              continue;
                            }

                          std::array<float, kFt2Codeword> llra_try {};
                          if (traceSync)
                            std::fprintf (stderr, "FT2SYNC input %.3f %d\n", f1_try, ibest_try);
                          std::array<float, kFt2Codeword> llrb_try {};
                          std::array<float, kFt2Codeword> llrc_try {};
                          std::array<float, kFt2Codeword> llrd_try {};
                          std::array<float, kFt2Codeword> llre_try {};
                          build_llr_sets (bitmetrics.data (), llra_try, llrb_try, llrc_try,
                                          llrd_try, llre_try);
                          // Keep three noncoherent metrics and two phase metrics.
                          bool const fitRetry = icand == coherent || offsetRetry || std::abs (ibest_delta) == 3;
                          auto retryScores = refineRetry && bicm && !rescued ? toneScores.data () : nullptr;
                          std::array<float, kFt2Codeword> fitted {};
                          if (refineRetry) build_coherent_llr (cd.data (), llrd_try, &llre_try,
                              fitRetry, fitRetry ? retryScores : nullptr, icand == coherent);
                          if (retryScores && !fitRetry)
                            build_coherent_llr (cd.data (), llrd_try, &fitted, true, retryScores);

                          float apmag_try = 0.0f;
                          for (size_t i = 0; i < llra_try.size (); ++i)
                            {
                              apmag_try = std::max (apmag_try, std::fabs (llra_try[i]));
                            }
                          apmag_try *= 1.1f;

                          std::array<float, kFt2Nn * 4> symbol_mags_try {};
                          if (ft2_ap_msg_attivo ())
                            {
                              ftx_ft2_symbol_mags_c (cd.data (), symbol_mags_try.data ());
                            }
                          DecodePassResult const decoded_try = run_decode_passes (
                              state, ap_setup, &context, llra_try, llrb_try, llrc_try, llrd_try, llre_try,
                              ndepth0, ncontest, qso_progress, doosd, false, nfqso, f1_try,
                              false, apmag_try,
                              ft2_ap_msg_attivo () ? symbol_mags_try.data () : nullptr,
                              retryScores && !fitRetry ? &fitted : nullptr,
                              ft2_max_hard_sync (nsync_try, smax), nullptr, retryScores);
                          if (!decoded_try.ok)
                            {
                              if (decoded_try.stop_candidate && !rescued)
                                {
                                  decoded_best = decoded_try;
                                }
                              continue;
                            }

                          bool const better_rescue =
                              !rescued
                              || decoded_try.nharderror < decoded_best.nharderror
                              || (decoded_try.nharderror == decoded_best.nharderror
                                  && decoded_try.dmin + 1.0e-4f < decoded_best.dmin)
                              || (decoded_try.nharderror == decoded_best.nharderror
                                  && std::fabs (decoded_try.dmin - decoded_best.dmin) <= 1.0e-4f
                                  && nsync_try > qual_best);
                          if (!better_rescue)
                            {
                              continue;
                            }

                          rescued = true;
                          decoded_best = decoded_try;
                          ibest_best = ibest_try;
                          qual_best = static_cast<float> (nsync_try);
                          f1_best = f1_try;
                          stage7_debug_logf (
                              "rescued cand=%d seg=%d f1 %.3f->%.3f ibest %d->%d with \"%s\"",
                              icand + 1, iseg, f1, f1_best, ibest, ibest_best,
                              decoded_best.message_fixed.constData ());
                        }
                    }
                  }

                  // Il rescue sopra corregge un errore COSTANTE di frequenza/tempo
                  // (sub-Hz, pochi campioni): non aiuta con la deriva VERA dentro lo
                  // slot, che serve un tasso (Hz/s), non un offset.
                  //
                  // Cancello PROPRIO, non enable_local_rescue: misurato (6 settembre
                  // 2026, sweep di deriva) che il segnale bersaglio si trova quasi
                  // sempre al PRIMO passaggio (isp=1), mai richiamato a isp>=2 -- col
                  // vincolo isp>=2 di enable_local_rescue questo ramo non scattava mai
                  // e il confronto acceso/spento risultava identico su tutta la tabella.
                  // Restano le stesse soglie di qualita' (nsync_qual, smax); budget
                  // proprio (drift_rescue_budget), separato da quello del rescue locale:
                  // un tentativo in piu' su un candidato gia' giudicato promettente, non
                  // un percorso senza controllo. ibest resta quello originale: il
                  // de-chirp e' solo di fase, non sposta la finestra. f1_best resta f1:
                  // se dosubtract sottrae un segnale che in realta' deriva, il residuo
                  // non si cancella del tutto -- limite noto, non e' lo scopo di questa
                  // modifica.
                  if (!decoded_best.ok && enable_drift_rescue && drift_rescue_budget > 0)
                    {
                      // drift_rescue_budget e' proprio: il controllo qui e' fresco, non
                      // il valore di enable_drift_rescue calcolato piu' sopra.
                      --drift_rescue_budget;
                      float const range = ft2_drift_search_range_hz_s ();
                      int const steps = ft2_drift_search_steps ();
                      for (int step = 1; step <= steps && !decoded_best.ok; ++step)
                        {
                          float const rate = range * static_cast<float> (step) / static_cast<float> (steps);
                          for (float sign : {1.0f, -1.0f})
                            {
                              if (abort_if_cancelled ())
                                {
                                  return;
                                }
                              std::array<Complex, kFt2NSeg> cd_drift = cd_primary;
                              apply_dechirp (cd_drift, sign * rate);

                              int badsync_drift = 0;
                              bitmetrics.fill (0.0f);
                              ftx_ft2_bitmetrics_c (cd_drift.data (), bitmetrics.data (), &badsync_drift);
                              int const nsync_drift_probe = ft2_sync_quality (bitmetrics.data ());
                              if (badsync_drift != 0)
                                {
                                  stage7_debug_logf (
                                      "drift-try cand=%d seg=%d rate=%.2f badsync",
                                      icand + 1, iseg, static_cast<double> (sign * rate));
                                  continue;
                                }
                              int const nsync_drift = nsync_drift_probe;
                              int nsync_drift_min = 13;
                              if (ndepth0 >= 3) nsync_drift_min = 10;
                              if (nsync_drift < nsync_drift_min)
                                {
                                  stage7_debug_logf (
                                      "drift-try cand=%d seg=%d rate=%.2f nsync=%d < %d",
                                      icand + 1, iseg, static_cast<double> (sign * rate),
                                      nsync_drift, nsync_drift_min);
                                  continue;
                                }

                              std::array<float, kFt2Codeword> llra_d {};
                              std::array<float, kFt2Codeword> llrb_d {};
                              std::array<float, kFt2Codeword> llrc_d {};
                              std::array<float, kFt2Codeword> llrd_d {};
                              std::array<float, kFt2Codeword> llre_d {};
                              build_llr_sets (bitmetrics.data (), llra_d, llrb_d, llrc_d, llrd_d, llre_d);

                              float apmag_d = 0.0f;
                              for (size_t i = 0; i < llra_d.size (); ++i)
                                {
                                  apmag_d = std::max (apmag_d, std::fabs (llra_d[i]));
                                }
                              apmag_d *= 1.1f;

                              std::array<float, kFt2Nn * 4> symbol_mags_d {};
                              if (ft2_ap_msg_attivo ())
                                {
                                  ftx_ft2_symbol_mags_c (cd_drift.data (), symbol_mags_d.data ());
                                }
                              DecodePassResult const decoded_drift = run_decode_passes (
                                  state, ap_setup, &context, llra_d, llrb_d, llrc_d, llrd_d, llre_d,
                                  ndepth0, ncontest, qso_progress, doosd, false, nfqso, f1,
                                  false, apmag_d,
                                  ft2_ap_msg_attivo () ? symbol_mags_d.data () : nullptr,
                                  nullptr, ft2_max_hard_sync (nsync_drift, smax));
                              if (!decoded_drift.ok)
                                {
                                  stage7_debug_logf (
                                      "drift-try cand=%d seg=%d rate=%.2f nsync=%d nharderror=%d dmin=%.3f fail",
                                      icand + 1, iseg, static_cast<double> (sign * rate), nsync_drift,
                                      decoded_drift.nharderror, static_cast<double> (decoded_drift.dmin));
                                  if (decoded_drift.stop_candidate)
                                    {
                                      decoded_best = decoded_drift;
                                    }
                                  continue;
                                }

                              rescued = true;
                              decoded_best = decoded_drift;
                              qual_best = static_cast<float> (nsync_drift);
                              stage7_debug_logf (
                                  "rescued-drift cand=%d seg=%d f1=%.3f rate=%.2fHz/s with \"%s\"",
                                  icand + 1, iseg, f1, static_cast<double> (sign * rate),
                                  decoded_best.message_fixed.constData ());
                              {
                                std::lock_guard<std::mutex> lock (g_ft2_drift_rescue_mutex);
                                g_ft2_drift_rescue_rate = sign * rate;
                                g_ft2_drift_rescue_msg = decoded_best.message_fixed.constData ();
                              }
                              g_ft2_drift_rescue_seq.fetch_add (1, std::memory_order_relaxed);
                              break;
                            }
                        }
                    }

                  // BUG (trovato 7 settembre 2026): un rescue riuscito (decoded_best.ok
                  // true) ha SEMPRE anche stop_candidate=true (impostato incondizionatamente
                  // in run_decode_passes appena un candidato supera la CRC, successo o no --
                  // vedi il commento li'). Controllare stop_candidate PRIMA di ok scartava
                  // quindi ogni singola decodifica recuperata dal rescue, locale o di deriva,
                  // prima ancora di arrivare a copy_decode_row: il log "rescued"/"rescued-drift"
                  // scattava, ma il risultato non veniva mai salvato. Nessun decode normale
                  // (decoded_best.ok gia' vero all'ingresso) attraversa questo blocco -- per
                  // quello il bug era invisibile. E' la causa per cui gli sweep acceso/spento
                  // di DECODIUM_FT2_DRIFT_SEARCH davano tabelle identiche: il rescue non
                  // aggiungeva mai nulla all'output, a prescindere dalla soglia.
                  if (decoded_best.ok)
                    {
                      nsync_qual = static_cast<int> (qual_best);
                    }
                  else
                    {
                      if (decoded_best.stop_candidate)
                        {
                          break;
                        }
                      continue;
                    }
                }

              if (decoded_best.primeLdpc)
                {
                  ibest_best += decoded_best.correction.samples;
                  f1_best += decoded_best.correction.hz;
                }
              ibest = ibest_best;
              float const qual = 1.0f - (static_cast<float> (decoded_best.nharderror) + decoded_best.dmin) / 60.0f;

              // Only verify single-frame hypotheses here. Averaged LLRs
              // cannot be validated against a single slot's spectra.
              // A strong station can produce a false second decode one tone
              // away in the regular search, before the cochannel retry.
              bool const adjacent = !accumulo && !decoded_best.joint && ndecodes == 1
                  && std::fabs (std::fabs (f1_best - freqs[0]) - 12000.f / kFt2Nsps) <= 5.f;
              // AP constraints change the distance distribution. This quality
              // threshold is calibrated only for unconstrained single slots.
              bool const lowQuality = decoded_best.iaptype == 0
                  && decoded_best.nharderror * 8 >= kFt2Codeword && qual <= .25f
                  && !accumulo && !decoded_best.joint;
              // Frequency refinement can move a marginal candidate beyond
              // the requested search interval. Do not subtract or cache it.
              if (decoded_best.nharderror >= 20 && nfb > nfa
                  && (f1_best < nfa || f1_best > nfb)) break;
              // An AP hypothesis can supply nearly the whole signoff even
              // on noise. A '?' in the UI is too late to protect AP history.
              bool const uncertainAp = decoded_best.iaptype > 0 && qual < .17f
                  && !accumulo && !decoded_best.joint;
              bool const marginal = !accumulo && !decoded_best.joint
                  && decoded_best.iaptype == 0 && decoded_best.nharderror >= 20 && qual < .40f;
              bool const verifyPrime = primeV3 && decoded_best.nharderror >= 20
                  && ((allowTuned && nfb - nfa <= 300) || (ndepth & 16));
              bool const verifyWeak = !cochannel
                  && (adjacent || lowQuality || uncertainAp || marginal || verifyPrime);
              if (cochannel || verifyWeak)
                {
                  if (abort_if_cancelled ()) return;
                  // Shared sync cannot confirm a second station. Check the
                  // re-encoded payload on the residual at the selected time.
                  std::array<int, kFt2Nn> payload {};
                  if (!message77_to_ft2_tones (decoded_best.bits, &payload)) break;
                  ftx_ft2_downsample_c (dd.data (), &newdata, f1_best, cb.data ());
                  extract_ft2_window (cd, cb, ibest);
                  std::array<Complex, kFt2Nn * 4> bins {};
                  float beta = 0.f;
                  ftx_ft2_symbol_spectra_c (cd.data (), bins.data (), &beta);
                  float const support = decodium::ft2::payload_coherence (bins, payload, verifyWeak);
                  if (traceSync)
                    std::fprintf (stderr, "FT2SYNC %s support %.4f hard %d\n",
                                  cochannel ? "cochannel" : "weak", support, decoded_best.nharderror);
                  // Preserve the residual and PrimeSync thresholds. For the
                  // regular search, require more evidence as unassisted
                  // corrections increase. AP distance uses a different scale.
                  float minimumSupport = .40f;
                  if (verifyWeak && lowQuality) minimumSupport = .50f;
                  else if (verifyWeak && !adjacent && !verifyPrime)
                    minimumSupport = uncertainAp ? .20f : .33f;
                  if (!(support >= minimumSupport)) break;
                }
              if (dosubtract && !cochannel && !decoded_best.phaseAttempt)
                {
                  std::array<int, kFt2Nn> tones {};
                  if (message77_to_ft2_tones (decoded_best.bits, &tones))
                    {
                      float const dt = static_cast<float> (ibest) * kFt2FreqDtScale;
                      if (try29 && std::abs (f1_best - nfqso) <= 42.f)
                        {
                          try29 = false;
                          alternate29.assign (dd.begin (), dd.end ());
                          carrier29 = f1_best;
                          anchor31 = ibest;
                          if (!prime29_ft2 (alternate29.data (), tones.data (), carrier29, dt))
                            alternate29.clear ();
                        }
                      if (!residual29) ftx_subtract_ft2_c (dd.data (), tones.data (), f1_best, dt);
                      if (std::fabs (f1_best - nfqso) <= 150.f) subtractedNearRx = true;
                      if (stage7_trace_pass_only (isp))
                        {
                          char tag[96];
                          stage7_debug_logf ("subtract msg=\"%s\" f1=%.3f dt=%.6f",
                                            decoded_best.message_fixed.constData (), f1_best, dt);
                          std::snprintf (tag, sizeof(tag), "pass=%d after subtract", isp);
                          stage7_debug_log_dd_state (tag, dd.data (), kFt2NMax);
                        }
                    }
                }

              if (std::find (seen_decodes.begin (), seen_decodes.end (), decoded_best.message_fixed)
                  != seen_decodes.end ())
                {
                  break;
                }

              seen_decodes.push_back (decoded_best.message_fixed);
              decodedPlaces.push_back ({f1_best, ibest, smax});
              ++nwork_decodes;
              float const excess = decodium::ftx::four_tone_report_excess (
                  savg, sbase, f1_best, snr);
              int const nsnr = ft2_candidate_report (excess);
              float const xdt = static_cast<float> (ibest) * kFt2FreqDtScale - 0.5f;
              // 1.0.294 — AP cache Fase 1 (Strategy B): se una call del messaggio è in
              // cache band-wide, rilassa il gate nharderror da 48 a 60 (recupera decode
              // borderline confermati). Strict-call già applicato in ft2MessageCallHashes.
              bool const cacheConfirmed = ft2_decode_cache_confirmed (decoded_best.message_fixed);
              int const harderrLimit = decoded_best.iaptype == 8 ? kFt2Codeword
                                       : (cacheConfirmed ? 60 : 48);
              if (decoded_best.nharderror > harderrLimit)
                {
                  stage7_debug_logf ("pass=%d cand=%d provisional decode=\"%s\" nharderror=%d dmin=%.3f confirmed=%d",
                                     isp, icand + 1, decoded_best.message_fixed.constData (),
                                     decoded_best.nharderror, decoded_best.dmin, cacheConfirmed ? 1 : 0);
                  break;
                }

              // nap=7 marca i decode RESCUED dalla cache (nharderror 49..60) per audit;
              // gli altri mantengono il loro iaptype.
              int const napForRow = (cacheConfirmed && decoded_best.nharderror > 48)
                                    ? 7 : decoded_best.iaptype;
              if (ndecodes < kFt2MaxLines)
                {
                  if (residual29 || primeRecovered || decoded_best.primeLdpc) prime_short::record (ndecodes);
                  copy_decode_row (ndecodes, smax, nsnr, xdt, f1_best, napForRow, qual,
                                   decoded_best.bits, decoded_best.message_fixed, syncs, snrs, dts, freqs,
                                   naps, quals, bits77, decodeds);
                  ft2_ap_msg_registra (f1_best, napForRow, decoded_best.bits);
                  ft2_storico_registra (f1_best, decoded_best.message_fixed);
                  if (expect_window)
                    {
                      ++g_ft2_expect_righe;
                      if (cand_expect[static_cast<size_t> (icand)] == 2) ++g_ft2_expect_forzate;
                      g_ft2_expect_ultimo = decoded_best.message_fixed.trimmed ().constData ();
                    }
                }
              ++ndecodes;
              break;
            }

          stage7_debug_compare_search_with_reference (
              dd_before_candidate, f0, isp, icand + 1, ndepth0, search_trace);
        }
    }

  // The passes near RX leave their own deadline and the last one its own audio.
  compatibility_deadline = deadline;
  if (swapped29) std::copy (alternate29.begin (), alternate29.end (), dd.begin ());
  if (fading && !undecodedPlaces.empty ()
      && !decode_fading_places (dd, std::move (undecodedPlaces), decodedPlaces,
                                fading_supposed (state, ap_setup, ncontest, qso_progress, nfqso), context, abort_if_cancelled,
                                [&] (FadingPlace const& place, float start, float esn0, int nap,
                                     std::array<signed char, kFt2Bits> const& bits, QByteArray const& message) {
           if (ndecodes >= kFt2MaxLines
               || std::find (seen_decodes.begin (), seen_decodes.end (), message) != seen_decodes.end ()) return;
           seen_decodes.push_back (message);
           copy_decode_row (ndecodes, place.sync, ft2_report_db (esn0 * (12000.0 / kFt2Nsps / 2500.0)),
                            start * kFt2FreqDtScale - 0.5f, place.hz, nap, 1.0f, bits, message,
                            syncs, snrs, dts, freqs, naps, quals, bits77, decodeds);
           ft2_ap_msg_registra (place.hz, nap, bits);
           ft2_storico_registra (place.hz, message);
           ++nwork_decodes;
           ++ndecodes; }))
    return;

  // Accumulo fra slot: per ogni stazione in tabella vista anche in questa
  // chiamata e non decodificata da sola, si decodifica la SOMMA degli ultimi
  // slot. Un candidato in piu' per stazione: entra nel budget della CRC come
  // tutti gli altri, nessun bit viene imposto.
  //
  // v.tentato_call limita il tentativo a UNA volta per SLOT VERO. Senza,
  // dato che l'identita' di slot (ft2_accumulo_slot_id) resta la stessa per
  // le ~37 chiamate da 100 ms di un solo slot fisico in aria, e una voce
  // attiva rinfresca v.last_call a ogni chiamata finche' il suo candidato
  // continua a passare i cancelli, questo blocco riproverebbe la STESSA
  // somma decine di volte per slot: candidati sprecati nel budget della
  // CRC per lo stesso tentativo, non per ripetizioni vere.
  if (accumulo)
    {
      for (auto& v : state.accumulo)
        {
          if (!v.valid || v.nslot < 2 || v.last_call != state.accumulo_call
              || v.decoded_call == state.accumulo_call
              || v.tentato_call == state.accumulo_call)
            {
              continue;
            }
          v.tentato_call = state.accumulo_call;
          bool gia_decodificata = false;
          for (int i = 0; i < ndecodes; ++i)
            {
              if (std::fabs (freqs[i] - v.f) <= ft2_accumulo_hz ())
                {
                  gia_decodificata = true;
                  break;
                }
            }
          // Una decodifica consuma l'energia accumulata: la voce resta armata
          // (frequenza e dt) ma riparte da zero slot. Le ripetizioni
          // successive le verifica il tipo 8, slot per slot, con +3 dB.
          //
          // NON toccare smax_best qui. Bug trovato coi log (DECODIUM_FT2_
          // STAGE7_DEBUG=1, "accumulo: APRE voce"): azzerarlo insieme
          // all'anello faceva perdere alla voce la sua "prova" di essere una
          // stazione vera. Il punteggio di sfratto e' (nslot>=2?100:0) +
          // smax_best: appena questo scende a 0, la voce diventa il bersaglio
          // piu' facile della tabella, e viene sostituita da un candidato di
          // rumore qualunque (smax 1,3-1,9) nella chiamata SUCCESSIVA -- su
          // un banco reale (forte poi 5 deboli), la voce del forte (smax
          // 3,2) e' sopravvissuta due chiamate, poi e' stata rimpiazzata da
          // rumore quattro volte nella stessa chiamata subito dopo la prima
          // conferma via somma. smax_best resta il picco storico: e' una
          // targa "qui c'e' stata una stazione vera", non l'energia
          // dell'ultimo anello, e non ha motivo di sparire quando l'anello
          // si svuota.
          auto svuota = [] (Stage7State::AccumuloVoce& voce) {
            voce.nslot = 0;
            voce.next = 0;
            voce.alignmentBlocked = false;
            voce.jointBlocked = false;
          };
          if (gia_decodificata)
            {
              v.decoded_call = state.accumulo_call;
              svuota (v);
              continue;
            }
          if (abort_if_cancelled ())
            {
              return;
            }

          int const n = std::min (v.nslot, ft2_accumulo_max_slot ());
          std::vector<Complex> cs_all (static_cast<size_t> (n) * kFt2Nn * 4);
          std::vector<float> betas (static_cast<size_t> (n));
          float smax_best = 0.0f;
          for (int s = 0; s < n; ++s)
            {
              int const idx = (v.next - 1 - s + 2 * Stage7State::kAccumuloSlot)
                              % Stage7State::kAccumuloSlot;
              auto const& sl = v.slot[static_cast<size_t> (idx)];
              std::copy (sl.cs.begin (), sl.cs.end (),
                         cs_all.begin () + static_cast<std::ptrdiff_t> (s) * kFt2Nn * 4);
              betas[static_cast<size_t> (s)] = sl.beta;
              smax_best = std::max (smax_best, sl.smax);
            }
          std::array<float, kFt2Rows * 3> bm {};
          ftx_ft2_bitmetrics_accum_c (cs_all.data (), betas.data (), n, bm.data ());
          int const nsync_acc = ft2_sync_quality (bm.data ());
          // Il cancello su nsync_acc protegge il budget della CRC dall'OSD
          // cieco (norder>=1) sulle voci di rumore, che sono la maggioranza
          // in tabella: SENZA di lui ogni voce, anche pura confusione,
          // proverebbe l'ordine pieno ogni chiamata. Ma la verifica diretta
          // del tipo 8 (dentro run_decode_passes, sotto "atteso") non e' una
          // statistica di sincronismo: e' un confronto di CONTENUTO contro un
          // messaggio gia' noto, con la sua soglia nd indipendente, e non
          // deve pagare il prezzo di un cancello pensato per un altro
          // meccanismo. Percio' si chiama SEMPRE run_decode_passes (la
          // verifica del tipo 8 costa un prodotto scalare, non un OSD), e si
          // usa nsync_acc SOLO per decidere se concedere anche l'OSD cieco.
          bool const osd_su_somma = doosd && nsync_acc >= ft2_accumulo_nsync_min ();
          if (!osd_su_somma)
            {
              stage7_debug_logf ("accumulo: f=%.1f nslot=%d nsync=%d < %d, solo tipo8",
                                 v.f, n, nsync_acc, ft2_accumulo_nsync_min ());
            }

          std::array<float, kFt2Codeword> llra {};
          std::array<float, kFt2Codeword> llrb {};
          std::array<float, kFt2Codeword> llrc {};
          std::array<float, kFt2Codeword> llrd {};
          std::array<float, kFt2Codeword> llre {};
          build_llr_sets (bm.data (), llra, llrb, llrc, llrd, llre);
          float apmag = 0.0f;
          for (size_t i = 0; i < llra.size (); ++i)
            {
              apmag = std::max (apmag, std::fabs (llra[i]));
            }
          apmag *= 1.1f;

          g_ft2_accumulo_tentativi.fetch_add (1);
          std::array<float, kFt2Codeword> phase {}, previousPhase {};
          std::array<float, kFt2Codeword> weighted {}, previousWeighted {};
          static bool const phaseEnabled = [] {
            auto flag = std::getenv ("DECODIUM_FT2_ACCUMULO_PHASE");
            return !flag || flag[0] != '0';
          } ();
          bool const usePhase = osd_su_somma && phaseEnabled;
          std::array<float, kFt2Codeword> aligned {}, previousAligned {};
          std::array<float, kFt2Codeword> joint {}, priorJoint {};
          std::array<float, 412> jointScores {}, priorScores {};
          static bool const alignEnabled = [] {
            auto flag = std::getenv ("DECODIUM_FT2_ACCUMULO_ALIGN");
            return !flag || flag[0] != '0';
          } ();
          bool const useAlignment = usePhase && alignEnabled && !v.alignmentBlocked;
          static bool const jointEnabled = [] {
            auto flag = std::getenv ("DECODIUM_FT2_ACCUMULO_JOINT");
            return !flag || flag[0] != '0';
          } ();
          bool const useJoint = useAlignment && jointEnabled && !v.jointBlocked;
          if (useAlignment)
            ftx_ft2_joint_scores_c (cs_all.data (), betas.data (), n, aligned.data (), previousAligned.data (),
                                   useJoint ? joint.data () : nullptr, useJoint ? priorJoint.data () : nullptr,
                                   useJoint ? jointScores.data () : nullptr, useJoint ? priorScores.data () : nullptr);
          if (usePhase)
            ftx_ft2_phase_weights_c (cs_all.data (), betas.data (), n, phase.data (), previousPhase.data (),
                                     weighted.data (), previousWeighted.data ());
          DecodePassResult const decoded = run_decode_passes (
              state, ap_setup, &context, llra, llrb, llrc, llrd, llre, ndepth0, ncontest,
              qso_progress, osd_su_somma, false, nfqso, v.f, true, apmag, nullptr,
              usePhase ? &phase : nullptr, 0, nullptr, nullptr, usePhase ? &weighted : nullptr,
              useAlignment ? &aligned : nullptr, useJoint ? &joint : nullptr, useJoint ? jointScores.data () : nullptr);
          stage7_debug_logf ("accumulo: f=%.1f nslot=%d -> %s", v.f, n,
                             decoded.ok ? "DECODIFICATA" : "niente");
          // Test di necessita': se la somma SENZA lo slot corrente decodifica
          // gia', lo slot corrente non ha contribuito e la riga sarebbe l'eco
          // di un burst precedente (misurato sul profilo "vuoti" di lab/ft2q:
          // lo slot di solo rumore "decodificava" grazie ai due precedenti).
          // In quel caso non si emette niente e la voce si svuota.
          if (decoded.ok && n >= 2)
            {
              // A rejected extra hypothesis must not erase the ordinary
              // accumulator. Retire that hypothesis until the ring resets.
              auto reject = [&] {
                if (decoded.joint) v.jointBlocked = true;
                else if (decoded.aligned) v.alignmentBlocked = true;
                else
                  {
                    v.decoded_call = state.accumulo_call;
                    svuota (v);
                  }
              };
              if (!ft2_current_slot_supports (cs_all.data (), decoded.bits))
                {
                  stage7_debug_logf ("accumulo: f=%.1f insufficient current-slot evidence", v.f);
                  reject ();
                  continue;
                }
              std::array<float, kFt2Rows * 3> bm_prima {};
              ftx_ft2_bitmetrics_accum_c (cs_all.data () + static_cast<std::ptrdiff_t> (kFt2Nn) * 4,
                                          betas.data () + 1, n - 1, bm_prima.data ());
              std::array<float, kFt2Codeword> pa {}, pb {}, pc {}, pd {}, pe {};
              build_llr_sets (bm_prima.data (), pa, pb, pc, pd, pe);
              float apmag_prima = 0.0f;
              for (size_t i = 0; i < pa.size (); ++i)
                {
                  apmag_prima = std::max (apmag_prima, std::fabs (pa[i]));
                }
              DecodePassResult const prima = run_decode_passes (
                  state, ap_setup, &context, pa, pb, pc, pd, pe, ndepth0, ncontest,
                  qso_progress, doosd, false, nfqso, v.f, true, apmag_prima * 1.1f, nullptr,
                  usePhase ? &previousPhase : nullptr, 0, nullptr, nullptr, usePhase ? &previousWeighted : nullptr,
                  decoded.aligned ? &previousAligned : nullptr, decoded.joint ? &priorJoint : nullptr,
                  decoded.joint ? priorScores.data () : nullptr);
              if (prima.ok)
                {
                  stage7_debug_logf ("accumulo: f=%.1f eco di slot precedenti, non emessa", v.f);
                  reject ();
                  continue;
                }
            }
          if (decoded.ok && ndecodes < kFt2MaxLines)
            {
              float const qual =
                  1.0f - (static_cast<float> (decoded.nharderror) + decoded.dmin) / 60.0f;
              copy_decode_row (ndecodes, smax_best, ft2_recovered_report (cs_all.data (), decoded.bits),
                               v.dt - 0.5f, v.f, decoded.iaptype, qual,
                               decoded.bits, decoded.message_fixed,
                               syncs, snrs, dts, freqs, naps, quals, bits77, decodeds);
              ft2_ap_msg_registra (v.f, decoded.iaptype, decoded.bits);
              ft2_storico_registra (v.f, decoded.message_fixed);
              ++ndecodes;
              v.decoded_call = state.accumulo_call;
              svuota (v);
              g_ft2_accumulo_successi.fetch_add (1);
            }
        }
    }

  if ((ndepth & 16) != 0 && got_candidate)
    {
      if (abort_if_cancelled ())
        {
          return;
        }
      float const candidate_dt = static_cast<float> (best_ibest_avg) * kFt2FreqDtScale;
      if (state.navg == 0 || std::fabs (best_f1_avg - state.f_avg) > 10.0f)
        {
          state.bm_avg = best_bm;
          state.navg = 1;
          state.f_avg = best_f1_avg;
          state.dt_avg = candidate_dt;
        }
      else
        {
          state.navg += 1;
          int const ntc = std::min (state.navg, 6);
          float const u = 1.0f / static_cast<float> (ntc);
          for (size_t i = 0; i < state.bm_avg.size (); ++i)
            {
              state.bm_avg[i] = u * best_bm[i] + (1.0f - u) * state.bm_avg[i];
            }
          state.f_avg = u * best_f1_avg + (1.0f - u) * state.f_avg;
          state.dt_avg = u * candidate_dt + (1.0f - u) * state.dt_avg;
        }

      if (nwork_decodes == 0 && state.navg >= 2)
        {
          std::array<float, kFt2Codeword> llra {};
          std::array<float, kFt2Codeword> llrb {};
          std::array<float, kFt2Codeword> llrc {};
          std::array<float, kFt2Codeword> llrd {};
          std::array<float, kFt2Codeword> llre {};
          build_llr_sets (state.bm_avg.data (), llra, llrb, llrc, llrd, llre);

          float apmag = 0.0f;
          for (size_t i = 0; i < llra.size (); ++i)
            {
              apmag = std::max (apmag, std::fabs (llra[i]));
            }
          apmag *= 1.1f;

          if (abort_if_cancelled ())
            {
              return;
            }

          DecodePassResult const decoded = run_decode_passes (
              state, ap_setup, &context, llra, llrb, llrc, llrd, llre, ndepth0, ncontest,
              qso_progress, doosd, false, nfqso, state.f_avg, true, apmag);
          stage7_debug_compare_with_reference (
              llra, llrb, llrc, llrd, llre, decoded, ndepth0, ncontest, qso_progress,
              false, nfqso, state.f_avg, true, doosd, apmag, mycall, hiscall);
          // Without the signal in the slot just heard, the average only repeats the slots before.
          if (decoded.ok && ndecodes < kFt2MaxLines
              && ft2_current_slot_supports (best_spectra_avg.data (), decoded.bits))
            {
              float const qual =
                  1.0f - (static_cast<float> (decoded.nharderror) + decoded.dmin) / 60.0f;
              state.last_avg_decode_valid = true;
              state.last_avg_navg = state.navg;
              state.last_avg_freq = state.f_avg;
              state.last_avg_dt = state.dt_avg - 0.5f;
              state.last_avg_decoded.fill (' ');
              fill_fixed_chars (state.last_avg_decoded.data (), kFt2DecodedChars,
                                decoded.message_fixed);
              copy_decode_row (ndecodes, best_sync_avg, ft2_recovered_report (best_spectra_avg.data (), decoded.bits),
                               state.dt_avg - 0.5f, state.f_avg, decoded.iaptype, qual,
                               decoded.bits, decoded.message_fixed,
                               syncs, snrs, dts, freqs, naps, quals, bits77, decodeds);
              ft2_ap_msg_registra (state.f_avg, decoded.iaptype, decoded.bits);
              ft2_storico_registra (state.f_avg, decoded.message_fixed);
              ++ndecodes;
              reset_average_state (state);
            }
          else if (decoded.ok)
            {
              reset_average_state (state);
            }
        }
    }

  *nout = std::min (ndecodes, kFt2MaxLines);
}

}

extern "C" void ftx_ft2_stage7_set_cancel_c (int cancel)
{
  stage7_cancel_requested ().store (cancel != 0, std::memory_order_relaxed);
}

// 1.0.294 — AP cache Fase 1: il worker setta lo snapshot degli hash28 (call viste in
// banda) PRIMA del decode e lo azzera dopo. thread_local → per-thread, niente lock.
extern "C" void ftx_ft2_set_async_expected_c (float f, int lo, int hi)
{
  g_ft2ExpectF = f;
  g_ft2ExpectLo = lo;
  g_ft2ExpectHi = hi;
}

// When the end of the next windows was received, in ms: what the memory of the past transmissions
// measures its age with. Told before each decode.
extern "C" void ftx_ft2_set_time_c (long long ms)
{
  g_ft2_ora_detta = true;
  decodium::apstorico::imposta_ora (ms, decodium::apstorico::kModoFt2);
}

// The last sample of the next window in the received audio, or -1: what was tried in the windows
// before, which hold the same transmissions, is not tried again. Told before each decode.
extern "C" void ftx_ft2_set_window_end_c (long long sample)
{
  g_ft2WindowEnd = sample;
}

// The window about to be decoded is what is left of one already decoded (see
// Detector/FtxResidualSearch.hpp): its spectra must not enter the sums over slots.
extern "C" void ftx_ft2_set_second_search_c (int on)
{
  g_ft2SecondSearch = on != 0;
}

// F5 in aria: esito dell'ultima decodifica del thread chiamante (poi azzerato).
extern "C" int ftx_ft2_async_expected_esito_c (int* forzate, char* msg_out, int msg_cap)
{
  int const righe = g_ft2_expect_righe;
  if (forzate) *forzate = g_ft2_expect_forzate;
  if (msg_out && msg_cap > 0)
    {
      std::snprintf (msg_out, static_cast<size_t> (msg_cap), "%s", g_ft2_expect_ultimo.c_str ());
    }
  g_ft2_expect_righe = 0;
  g_ft2_expect_forzate = 0;
  g_ft2_expect_ultimo.clear ();
  return righe;
}

extern "C" int ftx_ft2_async_expected_candidati_c ()
{
  return g_ft2_expect_candidati.load (std::memory_order_relaxed);
}

// FT2 asincrono F4: toglie da dd un segnale gia' decodificato altrove
// (Detector/Ft2AsyncSottrazione.hpp). dt e' quello di sottrazione del decoder:
// ibest * kFt2FreqDtScale, cioe' il DT della riga + 0,5 s.
extern "C" void ftx_ft2_sottrai_bits77_c (float* dd, signed char const* bits77, float f0, float dt)
{
  if (!dd || !bits77)
    {
      return;
    }
  std::array<signed char, kFt2Bits> bits {};
  std::copy (bits77, bits77 + kFt2Bits, bits.begin ());
  std::array<int, kFt2Nn> tones {};
  if (message77_to_ft2_tones (bits, &tones))
    {
      ftx_subtract_ft2_c (dd, tones.data (), f0, dt);
    }
}

extern "C" void ftx_ft2_set_async_ib_range_c (int lo, int hi)
{
  g_ft2AsyncIbLo = lo;
  g_ft2AsyncIbHi = hi;
}

extern "C" void ftx_ft2_set_ap_hash_cache_c (quint32 const* hashes, int count)
{
  g_ft2ApHashCache.clear ();
  if (hashes && count > 0)
    g_ft2ApHashCache.assign (hashes, hashes + count);
}

extern "C" void ftx_ft2_async_decode_stage7_c (short const* iwave, int* nqsoprogress, int* nfqso,
                                                int* nfa, int* nfb, int* ndepth, int* ncontest,
                                                char const* mycall, char const* hiscall,
                                                int* snrs, float* dts, float* freqs, int* naps,
                                                float* quals, signed char* bits77, char* decodeds,
                                                int* nout)
{
  QString const my = mycall ? qt_trimmed_string (mycall, 12) : QString {};
  QString const his = hiscall ? qt_trimmed_string (hiscall, 12) : QString {};
  decode_ft2_stage7 (iwave,
                     nqsoprogress ? *nqsoprogress : 0,
                     nfqso ? *nfqso : 0,
                     nfa ? *nfa : 0,
                     nfb ? *nfb : 0,
                     ndepth ? *ndepth : 3,
                     ncontest ? *ncontest : 0,
                     my, his, nullptr,
                     snrs, dts, freqs, naps, quals, bits77, decodeds, nout);
}

extern "C" void ftx_ft2_decode_candidate_stage7_c (float const* llra, float const* llrb,
                                                    float const* llrc, float const* llrd,
                                                    float const* llre, int ndepth0,
                                                    int ncontest, int qso_progress,
                                                    int lapcqonly, int nfqso, float f1,
                                                    float apmag, int averaged, int doosd,
                                                    char const* mycall, char const* hiscall,
                                                    int* ok_out, int* stop_candidate_out,
                                                    int* selected_pass_out, int* iaptype_out,
                                                    int* nharderror_out, float* dmin_out,
                                                    int* maxosd_out, signed char* message77_out,
                                                    char* decoded_out)
{
  if (ok_out) *ok_out = 0;
  if (stop_candidate_out) *stop_candidate_out = 0;
  if (selected_pass_out) *selected_pass_out = 0;
  if (iaptype_out) *iaptype_out = 0;
  if (nharderror_out) *nharderror_out = -1;
  if (dmin_out) *dmin_out = 0.0f;
  if (maxosd_out) *maxosd_out = 0;
  if (message77_out) std::fill_n (message77_out, kFt2Bits, static_cast<signed char> (0));
  if (decoded_out) std::fill_n (decoded_out, kFt2DecodedChars, ' ');
  if (!llra || !llrb || !llrc || !llrd || !llre)
    {
      return;
    }

  std::array<float, kFt2Codeword> a {};
  std::array<float, kFt2Codeword> b {};
  std::array<float, kFt2Codeword> c {};
  std::array<float, kFt2Codeword> d {};
  std::array<float, kFt2Codeword> e {};
  std::copy_n (llra, kFt2Codeword, a.begin ());
  std::copy_n (llrb, kFt2Codeword, b.begin ());
  std::copy_n (llrc, kFt2Codeword, c.begin ());
  std::copy_n (llrd, kFt2Codeword, d.begin ());
  std::copy_n (llre, kFt2Codeword, e.begin ());

  Stage7State& state = stage7_state ();
  ensure_tweaks (state);
  QString const my = mycall ? qt_trimmed_string (mycall, 12) : QString {};
  QString const his = hiscall ? qt_trimmed_string (hiscall, 12) : QString {};
  decodium::txmsg::Decode77Context context = make_decode77_context (my, his);
  ApSetup const ap_setup = build_ap_setup (state, my, his, &context);
  DecodePassResult const result = run_decode_passes (
      state, ap_setup, &context, a, b, c, d, e, ndepth0, ncontest, qso_progress,
      doosd != 0, lapcqonly != 0, nfqso, f1, averaged != 0, apmag);

  if (ok_out) *ok_out = result.ok ? 1 : 0;
  if (stop_candidate_out) *stop_candidate_out = result.stop_candidate ? 1 : 0;
  if (selected_pass_out) *selected_pass_out = result.selected_pass;
  if (iaptype_out) *iaptype_out = result.iaptype;
  if (nharderror_out) *nharderror_out = result.nharderror;
  if (dmin_out) *dmin_out = result.dmin;
  if (maxosd_out) *maxosd_out = result.maxosd;
  if (message77_out)
    {
      std::copy (result.bits.begin (), result.bits.end (), message77_out);
    }
  if (decoded_out)
    {
      fill_fixed_chars (decoded_out, kFt2DecodedChars, result.message_fixed);
    }
}

extern "C" void ftx_ft2_stage7_clravg_c ()
{
  Stage7State& state = stage7_state ();
  reset_average_state (state);
  clear_last_average_emit_state (state);
}

// Contatori dell'accumulo fra slot (banchi e DECODEMETRIC).
extern "C" int ftx_ft2_storico_tentativi_c () { return g_ft2_storico_tentativi.load (); }
extern "C" int ftx_ft2_storico_candidati_c () { return g_ft2_storico_candidati.load (); }
extern "C" int ftx_ft2_storico_voci_c () { return g_ft2_storico_voci.load (); }

extern "C" int ftx_ft2_accumulo_tentativi_c ()
{
  return g_ft2_accumulo_tentativi.load ();
}

extern "C" int ftx_ft2_accumulo_successi_c ()
{
  return g_ft2_accumulo_successi.load ();
}

extern "C" int ftx_ft2_cpp_dsp_rollout_stage_c ()
{
  return 7;
}

// Contatori del tipo 8, per il DECODEMETRIC e per i banchi: distinguere
// "non viene eseguito" da "viene eseguito e non aiuta" richiede un contatore.
extern "C" int ftx_ft2_ap_msg_tentativi_c ()
{
  return g_ft2_msg_tentativi.load ();
}

extern "C" int ftx_ft2_ap_msg_successi_c ()
{
  return g_ft2_msg_successi.load ();
}

extern "C" int ftx_ft2_ap_msg_memoria_c ()
{
  return decodium::apstorico::quanti_messaggi ();
}

extern "C" int ftx_ft2_ap_msg_candidati_c ()
{
  return g_ft2_msg_candidati.load ();
}

extern "C" int ftx_ft2_ap_soft_tentativi_c ()
{
  return g_ft2_soft_tentativi.load ();
}

// Poll per il worker (FT2DecodeWorker.cpp): il chiamante passa l'ultima seq
// vista (0 alla prima chiamata) e riceve indietro quella corrente. Se sono
// diverse c'e' un evento nuovo, e msg_out/rate_out sono gia' riempiti col
// messaggio e il tasso di deriva Hz/s dell'ultimo recupero riuscito.
extern "C" unsigned long long ftx_ft2_drift_rescue_poll_c (unsigned long long last_seq,
                                                            char* msg_out, int msg_cap,
                                                            float* rate_out)
{
  unsigned long long const seq = g_ft2_drift_rescue_seq.load (std::memory_order_relaxed);
  if (seq == last_seq)
    {
      return seq;
    }
  std::lock_guard<std::mutex> lock (g_ft2_drift_rescue_mutex);
  if (rate_out)
    {
      *rate_out = g_ft2_drift_rescue_rate;
    }
  if (msg_out && msg_cap > 0)
    {
      std::size_t const n = std::min (static_cast<std::size_t> (msg_cap - 1),
                                       g_ft2_drift_rescue_msg.size ());
      std::memcpy (msg_out, g_ft2_drift_rescue_msg.data (), n);
      msg_out[n] = '\0';
    }
  return seq;
}

extern "C" int ftx_ft2_ap_soft_successi_c ()
{
  return g_ft2_soft_successi.load ();
}

extern "C" void ftx_ft2_cpp_dsp_rollout_stage_reset_c ()
{
}

// Vettore di scrambling FT2 (raw_rvec in ensure_symbol_tables): fisso e reso
// pubblico solo per il banco di raccolta dati del gate appreso
// (tests/ft2_gate_dump.cpp), che deve derivare la parola di codice VERA di un
// messaggio noto esattamente come fa questo file, senza duplicare la costante
// a mano in un secondo posto dove potrebbe andare fuori sincrono.
extern "C" void ftx_ft2_rvec_c (signed char* out77)
{
  static int const raw_rvec[kFt2Bits] = {
    0,1,0,0,1,0,1,0,0,1,0,1,1,1,1,0,1,0,0,0,1,0,0,1,1,0,1,1,0,
    1,0,0,1,0,1,1,0,0,0,0,1,0,0,0,1,0,1,0,0,1,1,1,1,0,0,1,0,1,
    0,1,0,1,0,1,1,0,1,1,1,1,1,0,0,0,1,0,1
  };
  if (!out77) return;
  for (int i = 0; i < kFt2Bits; ++i) out77[i] = static_cast<signed char> (raw_rvec[i]);
}

extern "C" void ftx_ft2_cpp_dsp_rollout_stage_override_c (int)
{
}

extern "C" void ftx_ft2_emit_results_c (int* nutc, int* ncontest, int* nagain,
                                        char const* mycall, char const* mygrid,
                                        char const* temp_dir, float const* syncs,
                                        int const* snrs, float const* dts,
                                        float const* freqs, int const* naps,
                                        float const* quals, char const* decodeds,
                                        int* nout, int* decoded_count)
{
  if (!nutc || !ncontest || !nagain || !mycall || !mygrid || !temp_dir
      || !syncs || !snrs || !dts || !freqs || !naps || !quals || !decodeds || !nout)
    {
      if (decoded_count)
        {
          *decoded_count = 0;
        }
      return;
    }

  int const count = std::max (0, std::min (*nout, kFt2MaxLines));
  if (decoded_count)
    {
      *decoded_count = count;
    }

  std::string const temp_dir_path = trim_block (temp_dir, 500);
  std::string const decoded_path = temp_dir_path.empty ()
      ? "decoded.txt"
      : temp_dir_path + "/decoded.txt";
  std::string const avemsg_path = temp_dir_path.empty ()
      ? "avemsg.txt"
      : temp_dir_path + "/avemsg.txt";

  std::ofstream decoded_file {
      decoded_path,
      std::ios::out | (*nagain != 0 ? std::ios::app : std::ios::trunc)
  };
  std::ofstream avg_file {avemsg_path, std::ios::out | std::ios::trunc};

  std::string const mycall_trimmed = trim_block (mycall, 12);
  std::string const mygrid_trimmed = trim_block (mygrid, 6);
  bool const fox_mode = *ncontest == 6;
  Ft2EmitState& emit_state = ft2_emit_state ();
  std::string const hounds_path = temp_dir_path.empty ()
      ? "houndcallers.txt"
      : temp_dir_path + "/houndcallers.txt";

  if (fox_mode && !std::ifstream {hounds_path}.good ())
    {
      emit_state.reset ();
    }

  int current_n30 = 0;
  if (fox_mode)
    {
      current_n30 = update_ft2_n30_state (emit_state, *nutc);
    }

  for (int index = 0; index < count; ++index)
    {
      std::string decoded {decodeds + index * kFt2DecodedChars,
                           static_cast<size_t> (kFt2DecodedChars)};
      std::cout << format_ft2_stdout_line (*nutc, snrs[index], dts[index], freqs[index],
                                           decoded, naps[index], quals[index])
                << '\n';

      if (decoded_file.is_open ())
        {
          decoded_file << format_ft2_decoded_file_line (*nutc, syncs[index], snrs[index],
                                                        dts[index], freqs[index], decoded,
                                                        naps[index], quals[index])
                       << '\n';
        }

      if (fox_mode)
        {
          Ft2FoxEntry entry;
          if (should_collect_ft2_fox_entry (decoded, mycall_trimmed,
                                            static_cast<int> (std::lround (freqs[index])),
                                            entry))
            {
              entry.snr = snrs[index];
              entry.n30 = current_n30;
              emit_state.fox_entries.push_back (entry);
              if (static_cast<int> (emit_state.fox_entries.size ()) > kFt2FoxMax)
                {
                  emit_state.fox_entries.erase (emit_state.fox_entries.begin ());
                }
            }
        }
    }

  Stage7State& state = stage7_state ();
  if (avg_file.is_open ())
    {
      if (state.last_avg_decode_valid)
        {
          avg_file << "FT2 avg:  navg=" << std::setw (3) << state.last_avg_navg
                   << "  f=" << std::setw (5) << static_cast<int> (std::lround (state.last_avg_freq))
                   << "  dt=" << std::fixed << std::setprecision (2) << std::setw (6) << state.last_avg_dt
                   << "  " << trim_block (state.last_avg_decoded.data (), kFt2DecodedChars)
                   << '\n';
        }
      else if (state.navg > 0)
        {
          avg_file << "FT2 avg:  navg=" << std::setw (3) << state.navg
                   << "  f=" << std::setw (5) << static_cast<int> (std::lround (state.f_avg))
                   << " Hz  dt=" << std::fixed << std::setprecision (2) << std::setw (6) << state.dt_avg
                   << " s" << '\n';
        }
      avg_file.flush ();
    }
  clear_last_average_emit_state (state);

  std::cout.flush ();
  if (decoded_file.is_open ())
    {
      decoded_file.flush ();
    }
  if (fox_mode)
    {
      write_ft2_houndcallers_file (hounds_path, emit_state, mygrid_trimmed, current_n30);
    }
}

extern "C" void ftx_ft2_decode_and_emit_params_c (short const* iwave,
                                                  params_block_t const* params,
                                                  char const* temp_dir,
                                                  int* decoded_count)
{
  if (!iwave || !params || !temp_dir)
    {
      if (decoded_count)
        {
          *decoded_count = 0;
        }
      return;
    }

  if (params->nclearave)
    {
      ftx_ft2_stage7_clravg_c ();
    }

  int ncontest = params->nexp_decode & 7;
  std::array<float, kFt2MaxLines> syncs {};
  std::array<int, kFt2MaxLines> snrs {};
  std::array<float, kFt2MaxLines> dts {};
  std::array<float, kFt2MaxLines> freqs {};
  std::array<int, kFt2MaxLines> naps {};
  std::array<float, kFt2MaxLines> quals {};
  std::array<signed char, kFt2Bits * kFt2MaxLines> bits77 {};
  std::array<char, kFt2DecodedChars * kFt2MaxLines> decodeds {};
  int nout = 0;

  QString const my = qt_trimmed_string (reinterpret_cast<char const*> (params->mycall), 12);
  QString const his = qt_trimmed_string (reinterpret_cast<char const*> (params->hiscall), 12);
  decode_ft2_stage7 (iwave, params->nQSOProgress, params->nfqso, params->nfa, params->nfb,
                     params->ndepth, ncontest, my, his, syncs.data (), snrs.data (),
                     dts.data (), freqs.data (), naps.data (), quals.data (),
                     bits77.data (), decodeds.data (), &nout);

  int nutc = params->nutc;
  int nagain = params->nagain ? 1 : 0;
  ftx_ft2_emit_results_c (&nutc, &ncontest, &nagain,
                          reinterpret_cast<char const*> (params->mycall),
                          reinterpret_cast<char const*> (params->mygrid),
                          temp_dir, syncs.data (), snrs.data (), dts.data (), freqs.data (),
                          naps.data (), quals.data (), decodeds.data (), &nout, decoded_count);
}

extern "C" void ft2_triggered_decode_ (short iwave[], int* nqsoprogress, int* nfqso, int* nfa,
                                        int* nfb, int* ndepth, int* ncontest, char mycall[],
                                        char hiscall[], char outlines[], int* nout,
                                        size_t, size_t, size_t)
{
  std::array<int, kFt2MaxLines> snrs {};
  std::array<float, kFt2MaxLines> dts {};
  std::array<float, kFt2MaxLines> freqs {};
  std::array<int, kFt2MaxLines> naps {};
  std::array<float, kFt2MaxLines> quals {};
  std::array<signed char, kFt2Bits * kFt2MaxLines> bits77 {};
  std::array<char, kFt2DecodedChars * kFt2MaxLines> decodeds {};
  int local_nout = 0;

  ftx_ft2_async_decode_stage7_c (iwave, nqsoprogress, nfqso, nfa, nfb, ndepth, ncontest,
                                 mycall, hiscall, snrs.data (), dts.data (),
                                 freqs.data (), naps.data (), quals.data (),
                                 bits77.data (), decodeds.data (), &local_nout);

  if (outlines)
    {
      std::fill_n (outlines, kFt2MaxLines * kFt2OutlineChars, ' ');
      for (int i = 0; i < std::min (local_nout, kFt2MaxLines); ++i)
        {
          QByteArray const decoded_fixed {
            decodeds.data () + i * kFt2DecodedChars,
            kFt2DecodedChars
          };
          fill_outline_row (outlines + i * kFt2OutlineChars,
                            snrs[static_cast<size_t> (i)],
                            dts[static_cast<size_t> (i)],
                            freqs[static_cast<size_t> (i)],
                            decoded_fixed,
                            naps[static_cast<size_t> (i)]);
        }
    }

  if (nout)
    {
      *nout = std::min (local_nout, kFt2MaxLines);
    }
}

extern "C" void ft2_async_decode_ (short iwave[], int* nqsoprogress, int* nfqso, int* nfa,
                                    int* nfb, int* ndepth, int* ncontest, char mycall[],
                                    char hiscall[], int snrs[], float dts[], float freqs[],
                                    int naps[], float quals[], signed char bits77[],
                                    char decodeds[], int* nout, size_t, size_t, size_t)
{
  ftx_ft2_async_decode_stage7_c (iwave, nqsoprogress, nfqso, nfa, nfb, ndepth, ncontest,
                                 mycall, hiscall, snrs, dts, freqs, naps, quals,
                                 bits77, decodeds, nout);
}
