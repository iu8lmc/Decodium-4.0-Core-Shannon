// FtxApStorico.cpp — vedi FtxApStorico.hpp per il perche' e per i numeri.
#include "Detector/FtxApStorico.hpp"
#include "Detector/FtxSlotClock.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

namespace decodium::apstorico
{
namespace
{

std::array<std::atomic<long long>, 2> g_ora {};

struct Voce
{
  long long ms;
  int modo;
  float freq;
  char call[kLunghezzaCall];
};

// L'elenco e' condiviso fra i thread di decodifica -- FT8 lavora in parallelo
// su piu' candidati -- quindi serve un lucchetto. E' preso per pochissimo: la
// lista e' corta (poche centinaia di voci) e le operazioni sono lineari su
// quella.
std::mutex g_mutex;
std::vector<Voce> g_voci;

// Quanto passa da una trasmissione di una stazione alla sua successiva. In FT8
// chi trasmette negli slot pari non lo fa nei dispari; in FT2 ognuno parte
// quando vuole.
constexpr long long kTurnoFt8 = 30000, kTurnoFt2 = 7500;
constexpr int kTurni = 5;
constexpr long long turno (int modo) { return modo == kModoFt2 ? kTurnoFt2 : kTurnoFt8; }

// Sentita in questo turno, cioe' letta adesso o in una passata precedente.
bool di_adesso (Voce const& v, long long ms)
{
  return std::llabs (ftx::since (v.ms, ms)) < turno (v.modo) / 2;
}

bool puo_ritrasmettere (Voce const& v, long long ms)
{
  long long const eta = ftx::since (v.ms, ms), t = turno (v.modo);
  return eta >= t / 2 && eta <= kTurni * t + t / 8 && (v.modo == kModoFt2 || ftx::same_side (eta, t));
}

// Chi chiama e' fuori dal nostro controllo: il nominativo arriva da un campo a
// lunghezza fissa e puo' non essere terminato.
bool copia_call (char* dst, char const* src)
{
  if (!src)
    {
      return false;
    }
  int n = 0;
  while (n < kLunghezzaCall - 1 && src[n] != '\0' && src[n] != ' ')
    {
      dst[n] = src[n];
      ++n;
    }
  dst[n] = '\0';
  // Sotto i tre caratteri non e' un nominativo, e non vale la pena tenerlo.
  return n >= 3;
}

}  // namespace

long long ora (int modo)
{
  return g_ora[static_cast<size_t> (modo)];
}

void registra (float freq_hz, char const* nominativo, int modo)
{
  char call[kLunghezzaCall] {};
  if (!copia_call (call, nominativo))
    {
      return;
    }

  std::lock_guard<std::mutex> guardia {g_mutex};
  Voce& v = g_voci.emplace_back ();
  v.ms = ora (modo);
  v.modo = modo;
  v.freq = freq_hz;
  std::memcpy (v.call, call, kLunghezzaCall);
}

int vicini (float freq_hz, float hz, int max, char (*out)[kLunghezzaCall], int modo)
{
  if (!out || max <= 0)
    {
      return 0;
    }
  long long const adesso = ora (modo);
  auto const qui = [&] (Voce const& v) { return v.modo == modo && std::fabs (v.freq - freq_hz) <= hz; };

  std::lock_guard<std::mutex> guardia {g_mutex};
  // Dal piu' recente al piu' vecchio, saltando i doppioni. Si scorre
  // all'indietro perche' l'ordine di inserimento e' cronologico.
  int n = 0;
  for (auto it = g_voci.rbegin (); it != g_voci.rend () && n < max; ++it)
    {
      if (!qui (*it) || !puo_ritrasmettere (*it, adesso)) continue;
      auto const stesso = [&] (char const* call) { return std::strcmp (call, it->call) == 0; };
      bool gia = false;
      for (int k = 0; k < n && !gia; ++k) gia = stesso (out[k]);
      for (auto letto = g_voci.rbegin (); letto != it && !gia; ++letto)
        gia = qui (*letto) && di_adesso (*letto, adesso) && stesso (letto->call);
      if (gia) continue;
      // Si copia l'array intero, terminatore compreso, invece di strncpy
      // con kLunghezzaCall - 1: il contenuto e' sempre una stringa valida
      // perche' copia_call la termina, e i due array hanno la stessa
      // dimensione. Con strncpy GCC non puo' dimostrarlo e rifiuta il file
      // sotto -Werror (stringop-truncation), pur essendo il codice corretto.
      std::memcpy (out[n], it->call, kLunghezzaCall);
      ++n;
    }
  return n;
}

namespace
{

// Un nominativo standard ha almeno una cifra e almeno tre caratteri, e non e'
// uno dei qualificatori che compaiono nel secondo campo di una chiamata
// diretta. Il controllo e' volutamente largo: chi costruisce i bit rifiuta
// comunque tutto cio' che non e' codificabile, e qui un falso positivo costa
// solo un'ipotesi inutile.
bool sembra_call (char const* t)
{
  if (!t) return false;
  int n = 0;
  bool cifra = false;
  for (; t[n] && t[n] != ' '; ++n)
    {
      if (t[n] >= '0' && t[n] <= '9') cifra = true;
    }
  return n >= 3 && n <= 13 && cifra;
}

}  // namespace

void registra_da_messaggio (float freq_hz, char const* messaggio, int modo)
{
  if (!messaggio) return;

  // I campi si copiano perche' il messaggio arriva da un buffer a lunghezza
  // fissa riempito di spazi, non da una stringa terminata.
  char campi[3][kLunghezzaCall] {};
  int nc = 0;
  int i = 0;
  while (messaggio[i] && nc < 3)
    {
      while (messaggio[i] == ' ') ++i;
      if (!messaggio[i]) break;
      int k = 0;
      while (messaggio[i] && messaggio[i] != ' ' && k < kLunghezzaCall - 1)
        {
          campi[nc][k++] = messaggio[i++];
        }
      campi[nc][k] = '\0';
      while (messaggio[i] && messaggio[i] != ' ') ++i;   // campo troppo lungo
      ++nc;
    }
  if (nc < 2) return;

  // Il secondo campo, o il terzo se il secondo e' un qualificatore.
  char const* mittente = sembra_call (campi[1]) ? campi[1]
                       : (nc > 2 && sembra_call (campi[2]) ? campi[2] : nullptr);
  if (!mittente) return;
  registra (freq_hz, mittente, modo);
}

// Le frequenze dove qualcuno e' stato sentito di recente, dalla piu' recente,
// senza doppioni entro `hz`.
int frequenze_mittenti (float hz, float* out, int max_out, int modo)
{
  if (!out || max_out <= 0)
    {
      return 0;
    }
  long long const adesso = ora (modo);
  std::lock_guard<std::mutex> guardia {g_mutex};
  int n = 0;
  for (auto it = g_voci.rbegin (); it != g_voci.rend () && n < max_out; ++it)
    {
      if (it->modo != modo || !puo_ritrasmettere (*it, adesso)) continue;
      bool doppione = false;
      for (int k = 0; k < n && !doppione; ++k) doppione = std::fabs (out[k] - it->freq) <= hz;
      if (!doppione) out[n++] = it->freq;
    }
  return n;
}

// ---------------------------------------------------------------------------
// I messaggi interi. Vedi l'intestazione per il perche' e per i numeri.
namespace
{

constexpr int kBit = 77;

struct Messaggio
{
  int modo {kModoFt8};
  long long ms;
  float freq;
  signed char bits[kBit];
};

std::mutex g_mutex_msg;
std::vector<Messaggio> g_messaggi;

long long eta (Messaggio const& m)
{
  return ftx::since (m.ms, ora (m.modo));
}

}  // namespace

void registra_messaggio (float freq_hz, signed char const* bits77, int modo)
{
  if (!bits77)
    {
      return;
    }
  std::lock_guard<std::mutex> guardia {g_mutex_msg};
  Messaggio& m = g_messaggi.emplace_back ();
  m.modo = modo;
  m.ms = ora (modo);
  m.freq = freq_hz;
  std::memcpy (m.bits, bits77, kBit);
}

int trova_messaggio (float freq_hz, float hz, long long min_ms, long long max_ms,
                     signed char* out77, int modo)
{
  if (!out77)
    {
      return 0;
    }
  std::lock_guard<std::mutex> guardia {g_mutex_msg};
  // Dal piu' recente: se una stazione ha ripetuto piu' volte, l'ultima e' la
  // piu' probabile.
  for (auto it = g_messaggi.rbegin (); it != g_messaggi.rend (); ++it)
    {
      if (it->modo != modo)
        {
          continue;
        }
      long long const passati = eta (*it);
      if (passati < min_ms || passati > max_ms)
        {
          continue;
        }
      if (std::fabs (it->freq - freq_hz) > hz)
        {
          continue;
        }
      std::memcpy (out77, it->bits, kBit);
      return 1;
    }
  return 0;
}

int quanti_messaggi ()
{
  std::lock_guard<std::mutex> guardia {g_mutex_msg};
  return static_cast<int> (g_messaggi.size ());
}

int frequenze_messaggi (long long min_ms, long long max_ms, float* out, int max_out,
                        int modo)
{
  if (!out || max_out <= 0)
    {
      return 0;
    }
  int n = 0;
  std::lock_guard<std::mutex> guardia {g_mutex_msg};
  for (auto it = g_messaggi.rbegin (); it != g_messaggi.rend () && n < max_out; ++it)
    {
      if (it->modo != modo)
        {
          continue;
        }
      long long const passati = eta (*it);
      if (passati < min_ms || passati > max_ms)
        {
          continue;
        }
      bool doppione = false;
      for (int k = 0; k < n && !doppione; ++k)
        {
          doppione = std::fabs (out[k] - it->freq) <= 1.0f;
        }
      if (!doppione)
        {
          out[n++] = it->freq;
        }
    }
  return n;
}

// Cio' che e' troppo vecchio per servire ancora si butta quando l'ora cambia.
void imposta_ora (long long ms, int modo)
{
  if (g_ora[static_cast<size_t> (modo)].exchange (ms) == ms) return;
  auto const pulisci = [&] (auto& elenco, std::mutex& mutex) {
    std::lock_guard<std::mutex> guardia {mutex};
    elenco.erase (std::remove_if (elenco.begin (), elenco.end (), [&] (auto const& voce) {
      return voce.modo == modo && std::llabs (ftx::since (voce.ms, ms)) > (kTurni + 1) * turno (modo); }), elenco.end ()); };
  pulisci (g_voci, g_mutex);
  pulisci (g_messaggi, g_mutex_msg);
}

void azzera ()
{
  {
    std::lock_guard<std::mutex> guardia {g_mutex};
    g_voci.clear ();
  }
  std::lock_guard<std::mutex> guardia {g_mutex_msg};
  g_messaggi.clear ();
}

int quante ()
{
  std::lock_guard<std::mutex> guardia {g_mutex};
  return static_cast<int> (g_voci.size ());
}

}  // namespace decodium::apstorico
