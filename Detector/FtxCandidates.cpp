#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <fftw3.h>

#include "Detector/FftCompat.hpp"

extern "C" void ftx_baseline_fit_c (float const* spectrum, int size, int ia, int ib,
                                    float offset_db, int linear_output, float* baseline);

namespace
{

constexpr float kSampleRate = 12000.0f;
constexpr float kScale = 1.0f / 300.0f;
constexpr float kPi = 3.14159265358979323846f;

struct Candidate
{
  float frequency;
  float strength;
};

struct ModeConfig
{
  int nmax;
  int nfft1;
  int nh1;
  int nhsym;
  int nstep;
  int nsps;
  float max_frequency_hz;
  float baseline_offset_db;
  bool sort_groups;
  // La correzione del fondo e' misurata su FT2 (banco del 16/9); FT4 usa la
  // stessa ricerca ma non e' stato misurato, quindi li' resta opt-in.
  bool fondo_differenza_di_default;
};

// ---------------------------------------------------------------------------
// LA STIMA DEL FONDO NELLA RICERCA DEI CANDIDATI: una correzione accesa e una
// variante opt-in.
//
// Il banco del 16/9 (lab/misure/20260916_banco_ft2_verita.md) ha mostrato che
// su una registrazione vera l'aggancio si ferma al 77% anche a +6 dB, e che i
// frame persi ai bordi del passabanda hanno il picco SPOSTATO di 38-55 Hz.
// La causa e' la quartica del fondo (ftx_baseline_fit_c) che non sa seguire la
// spalla del filtro del ricevitore: sul rapporto savsm/sbase l'interpolazione
// parabolica finisce fuori posto.
//
//   DECODIUM_FONDO=differenza   ACCESO DI DEFAULT IN FT2 dal 16/9/2026 (in FT4
//                               la stessa ricerca c'e' ma non e' stata
//                               misurata, quindi li' resta opt-in): il massimo e
//                               l'interpolazione si cercano su savsm - sbase
//                               invece che sul rapporto, dove la pendenza del
//                               fondo pesa molto meno (la soglia syncmin resta
//                               sul rapporto, cosi' non cambia significato);
//   DECODIUM_FONDO=mediana      il fondo e' una mediana scorrevole in dB
//                               (+-DECODIUM_FONDO_CELLE celle, default 19,
//                               cioe' +-200 Hz) invece della quartica;
//   DECODIUM_FONDO=entrambi     le due insieme;
//   DECODIUM_FONDO=0            torna al comportamento di prima, bit-identico.
//
// PERCHE' LA DIFFERENZA E NON LA MEDIANA. Sugli stessi 800 slot valgono quasi
// uguale -- aggancio 56,1% -> 67,0% con la differenza, 66,9% con la mediana,
// 70,2% con entrambe; decodifiche +18,3%, +15,7%, +21,6% -- ma il costo no: la
// mediana porta i candidati per slot da 38 a 85 e raddoppia il tempo di
// decodifica, la differenza li lascia a 42. In FT2 la stabilita' viene prima
// della resa (la 1.0.626 e' morta su un PC a 8 core proprio per carico in
// piu'), quindi di default si accende solo quella che non costa niente.
enum class ModoFondo { secondo_il_modo, originale, mediana, differenza, entrambi };

ModoFondo modo_fondo ()
{
  static ModoFondo const v = [] {
    char const* e = std::getenv ("DECODIUM_FONDO");
    std::string const t = e ? e : "";
    if (t == "mediana") return ModoFondo::mediana;
    if (t == "differenza") return ModoFondo::differenza;
    if (t == "entrambi") return ModoFondo::entrambi;
    if (t == "0" || t == "originale" || t == "no") return ModoFondo::originale;
    return ModoFondo::secondo_il_modo;
  }();
  return v;
}

inline bool fondo_mediana ()
{
  return modo_fondo () == ModoFondo::mediana || modo_fondo () == ModoFondo::entrambi;
}

inline bool fondo_differenza (ModeConfig const& config)
{
  if (modo_fondo () == ModoFondo::secondo_il_modo)
    {
      return config.fondo_differenza_di_default;
    }
  return modo_fondo () == ModoFondo::differenza || modo_fondo () == ModoFondo::entrambi;
}

int fondo_celle ()
{
  static int const v = [] {
    char const* e = std::getenv ("DECODIUM_FONDO_CELLE");
    int const n = e ? std::atoi (e) : 19;
    return std::max (3, std::min (n, 200));
  }();
  return v;
}

// Mediana scorrevole in dB sullo spettro medio, piu' lo stesso scostamento che
// la quartica applica. Robusta a un segnale stretto quanto il decimo
// percentile, ma senza forma imposta: segue la spalla del filtro.
void fondo_a_mediana (float const* savg, int nh1, int ia, int ib, float offset_db,
                      float* sbase)
{
  int const m = fondo_celle ();
  std::vector<float> db (static_cast<size_t> (nh1), 0.0f);
  for (int i = 0; i < nh1; ++i)
    {
      db[static_cast<size_t> (i)] =
          10.0f * std::log10 (std::max (savg[i], 1e-30f));
    }
  std::vector<float> finestra;
  finestra.reserve (static_cast<size_t> (2 * m + 1));
  for (int i = ia - 1; i <= ib - 1; ++i)
    {
      if (i < 0 || i >= nh1) continue;
      int const lo = std::max (0, i - m);
      int const hi = std::min (nh1 - 1, i + m);
      finestra.assign (db.begin () + lo, db.begin () + hi + 1);
      size_t const meta = finestra.size () / 2;
      std::nth_element (finestra.begin (), finestra.begin () + meta, finestra.end ());
      float const mediana = finestra[meta];
      sbase[i] = std::pow (10.0f, (mediana + offset_db) / 10.0f);
    }
}

struct FftBuffers
{
  explicit FftBuffers (int nfft)
    : in (static_cast<float*> (fftwf_malloc (sizeof (float) * static_cast<size_t> (nfft)))),
      out (static_cast<fftwf_complex*> (fftwf_malloc (sizeof (fftwf_complex) * static_cast<size_t> (nfft / 2 + 1)))),
      plan (nullptr)
  {
    if (in && out)
      {
        plan = decodium::fft_compat::plan_dft_r2c_1d (nfft, in, out, FFTW_ESTIMATE);
      }
  }

  ~FftBuffers ()
  {
    if (plan)
      {
        decodium::fft_compat::destroy_plan (plan);
      }
    if (out)
      {
        fftwf_free (out);
      }
    if (in)
      {
        fftwf_free (in);
      }
  }

  bool valid () const
  {
    return in && out && plan;
  }

  float* in;
  fftwf_complex* out;
  fftwf_plan plan;
};

std::vector<float> make_nuttall_window (int size)
{
  std::vector<float> window (static_cast<size_t> (size), 0.0f);
  constexpr float a0 = 0.3635819f;
  constexpr float a1 = -0.4891775f;
  constexpr float a2 = 0.1365995f;
  constexpr float a3 = -0.0106411f;

  for (int i = 0; i < size; ++i)
    {
      float const x = 2.0f * kPi * static_cast<float> (i) / static_cast<float> (size);
      window[static_cast<size_t> (i)] = a0
        + a1 * std::cos (x)
        + a2 * std::cos (2.0f * x)
        + a3 * std::cos (3.0f * x);
    }

  return window;
}

void sort_group_desc (float* candidate, int begin_index, int end_index)
{
  if (end_index - begin_index <= 1)
    {
      return;
    }

  std::vector<Candidate> group;
  group.reserve (static_cast<size_t> (end_index - begin_index));
  for (int i = begin_index; i < end_index; ++i)
    {
      group.push_back ({candidate[i * 2], candidate[i * 2 + 1]});
    }

  std::sort (group.begin (), group.end (), [](Candidate const& left, Candidate const& right) {
    return left.strength > right.strength;
  });

  for (int i = begin_index; i < end_index; ++i)
    {
      Candidate const& entry = group[static_cast<size_t> (i - begin_index)];
      candidate[i * 2] = entry.frequency;
      candidate[i * 2 + 1] = entry.strength;
    }
	}

std::vector<float> parse_candidate_trace_freqs ()
{
  std::vector<float> freqs;
  char const* const raw = std::getenv ("DECODIUM_FT_CANDIDATE_TRACE_FREQS");
  if (!raw || !*raw)
    {
      return freqs;
    }
  std::istringstream entries {raw};
  std::string entry;
  while (std::getline (entries, entry, ','))
    {
      float const freq = static_cast<float> (std::atof (entry.c_str ()));
      if (freq > 0.0f)
        {
          freqs.push_back (freq);
        }
    }
  return freqs;
}

std::vector<float> const& candidate_trace_freqs ()
{
  static std::vector<float> const freqs = parse_candidate_trace_freqs ();
  return freqs;
}

void trace_candidate_bins (ModeConfig const& config, float df, float f_offset,
                           float syncmin, float const* savg, float const* sbase,
                           std::vector<float> const& savsm)
{
  if (candidate_trace_freqs ().empty ())
    {
      return;
    }
  for (float const target : candidate_trace_freqs ())
    {
      int const center_bin = static_cast<int> (std::lround ((target - f_offset) / df));
      for (int bin = center_bin - 5; bin <= center_bin + 5; ++bin)
        {
          if (bin < 2 || bin >= config.nh1 - 1)
            {
              continue;
            }
          float const left = savsm[static_cast<size_t> (bin - 2)];
          float const center = savsm[static_cast<size_t> (bin - 1)];
          float const right = savsm[static_cast<size_t> (bin)];
          float const den = left - 2.0f * center + right;
          float del = 0.0f;
          if (den != 0.0f)
            {
              del = 0.5f * (left - right) / den;
            }
          float const fpeak = (static_cast<float> (bin) + del) * df + f_offset;
          bool const local_peak = center >= left && center >= right;
          std::cerr << "[FTXCANDTRACE] target=" << target
                    << " nfft=" << config.nfft1
                    << " bin=" << bin
                    << " fbin=" << (static_cast<float> (bin) * df + f_offset)
                    << " fpeak=" << fpeak
                    << " savg=" << savg[bin - 1]
                    << " sbase=" << sbase[bin - 1]
                    << " left=" << left
                    << " center=" << center
                    << " right=" << right
                    << " syncmin=" << syncmin
                    << " local_peak=" << (local_peak ? 1 : 0)
                    << " would_pass=" << ((local_peak && center >= syncmin) ? 1 : 0)
                    << '\n';
        }
    }
}

void run_get_candidates (ModeConfig const& config, float const* dd,
                         float fa, float fb, float syncmin, float nfqso,
                         int maxcand, float* savg, float* candidate, int* ncand,
                         float* sbase)
{
  if (!dd || !savg || !candidate || !ncand || !sbase || maxcand <= 0)
    {
      return;
    }

  std::fill (savg, savg + config.nh1, 0.0f);
  std::fill (sbase, sbase + config.nh1, 0.0f);
  std::fill (candidate, candidate + 2 * maxcand, 0.0f);
  *ncand = 0;

  FftBuffers fft (config.nfft1);
  if (!fft.valid ())
    {
      return;
    }

  std::vector<float> const window = make_nuttall_window (config.nfft1);

  for (int j = 0; j < config.nhsym; ++j)
    {
      int const ia = j * config.nstep;
      int const ib = ia + config.nfft1;
      if (ib > config.nmax)
        {
          break;
        }

      for (int i = 0; i < config.nfft1; ++i)
        {
          fft.in[i] = kScale * dd[ia + i] * window[static_cast<size_t> (i)];
        }

      fftwf_execute (fft.plan);
      for (int i = 0; i < config.nh1; ++i)
        {
          float const re = fft.out[i + 1][0];
          float const im = fft.out[i + 1][1];
          savg[i] += re * re + im * im;
        }
    }

  for (int i = 0; i < config.nh1; ++i)
    {
      savg[i] /= static_cast<float> (config.nhsym);
    }

  std::vector<float> savsm (static_cast<size_t> (config.nh1), 0.0f);
  for (int i = 7; i <= config.nh1 - 8; ++i)
    {
      float sum = 0.0f;
      for (int j = i - 7; j <= i + 7; ++j)
        {
          sum += savg[j];
        }
      savsm[static_cast<size_t> (i)] = sum / 15.0f;
    }

  float const df = kSampleRate / static_cast<float> (config.nfft1);
  float const f_offset = -1.5f * kSampleRate / static_cast<float> (config.nsps);
  int const min_bin = static_cast<int> (std::lround (200.0f / df));
  int nfa = static_cast<int> (fa / df);
  int nfb = static_cast<int> (fb / df);
  nfa = std::max (nfa, min_bin);
  nfb = std::min (nfb, static_cast<int> (std::lround (config.max_frequency_hz / df)));

  // Il rumore di fondo si stima su un intervallo LARGO, non su quello che
  // l'utente ha scelto per la ricerca.
  //
  // ftx_baseline_fit_c divide l'intervallo in dieci segmenti, tiene il decimo
  // percentile di ciascuno e adatta una quartica a quei punti. Con df ~10,4 Hz
  // per cella, un intervallo di 200 Hz sono 19 celle: i segmenti scendono a una
  // o due celle, il percentile non scarta piu' niente e la quartica insegue il
  // SEGNALE invece del fondo. A quel punto il segnale non sporge piu' sopra la
  // propria stima di fondo e non diventa mai un candidato.
  //
  // Misurato prima della correzione, segnale forte a -10 dB, 10 semi
  // (lab/tools/costo_banda.sh): intervalli da 100, 200, 300, 400 e 500 Hz
  // perdono il segnale in modo erratico (0/10, 1/10, 0/10, 5/10, 0/10); da 700
  // Hz in su e' sempre 10/10. nfa e nfb sono l'intervallo di decodifica che
  // l'utente imposta dall'interfaccia, quindi restringerlo faceva sparire
  // stazioni forti senza alcun avviso.
  //
  // La ricerca dei candidati resta esattamente in [nfa, nfb]: si allarga solo
  // la finestra su cui si STIMA il fondo, che e' una proprieta' del ricevitore
  // e non della finestra scelta. Se l'intervallo e' gia' abbastanza largo non
  // cambia nulla, quindi il caso normale resta bit-identico.
  int const top_bin = static_cast<int> (std::lround (config.max_frequency_hz / df));
  int const min_baseline_bins = static_cast<int> (std::lround (700.0f / df));
  int nfa_base = std::max (min_bin, nfa - 8);
  int nfb_base = std::min (top_bin, nfb + 8);
  if (nfb_base - nfa_base < min_baseline_bins)
    {
      int const centro = (nfa_base + nfb_base) / 2;
      int const meta = min_baseline_bins / 2;
      int const top = top_bin;
      nfa_base = std::max (min_bin, centro - meta);
      nfb_base = std::min (top, centro + meta);
      // se il bordo dello spettro ha tagliato da un lato, si recupera dall'altro
      if (nfb_base - nfa_base < min_baseline_bins)
        {
          if (nfa_base == min_bin) nfb_base = std::min (top, nfa_base + min_baseline_bins);
          else                     nfa_base = std::max (min_bin, nfb_base - min_baseline_bins);
        }
    }

  if (fondo_mediana ())
    {
      fondo_a_mediana (savg, config.nh1, nfa_base, nfb_base, config.baseline_offset_db, sbase);
    }
  else
    {
      ftx_baseline_fit_c (savg, config.nh1, nfa_base, nfb_base, config.baseline_offset_db, 1, sbase);
    }

  // Il picco si cerca su savsm, che e' lisciato su 15 celle (+-7). Un picco
  // lisciato e' largo una quindicina di celle piu' la larghezza del segnale: se
  // la finestra dell'utente e' larga quanto lui, dentro non esiste nessun
  // MASSIMO LOCALE da trovare, e il segnale non diventa mai candidato.
  //
  // E' un meccanismo DISTINTO da quello del fondo, e nella misura si vedeva
  // bene: corretto il fondo, una finestra da 500 Hz centrata sul segnale lo
  // trovava sempre, una da 400 Hz quasi mai. Stessa stima del fondo, finestra
  // di ricerca diversa.
  //
  // Si allarga di 8 celle per lato la zona in cui si CERCA il massimo, e si
  // continua ad accettare solo i picchi che cadono in [fa, fb]. Per un
  // intervallo normale non cambia nulla: un massimo con la cella centrale fuori
  // da [nfa, nfb] ha fpeak fuori da [fa, fb] a meno di mezza cella, e il
  // controllo esplicito piu' sotto lo scarta.
  int const margine = 8;
  int const nfa_s = std::max (min_bin, nfa - margine);
  int const nfb_s = std::min (top_bin, nfb + margine);

  // Con DECODIUM_FONDO=differenza il massimo si cerca sulla DIFFERENZA, dove
  // la pendenza del fondo pesa molto meno; la soglia resta sul rapporto.
  std::vector<float> differenza;
  if (fondo_differenza (config))
    {
      differenza.assign (savsm.begin (), savsm.end ());
      for (int i = nfa_s - 1; i <= nfb_s - 1; ++i)
        {
          differenza[static_cast<size_t> (i)] -= sbase[i];
        }
    }
  for (int i = nfa_s - 1; i <= nfb_s - 1; ++i)
    {
      if (sbase[i] <= 0.0f)
        {
          return;
        }
      savsm[static_cast<size_t> (i)] /= sbase[i];
    }

  trace_candidate_bins (config, df, f_offset, syncmin, savg, sbase, savsm);

  std::vector<Candidate> raw_candidates;
  raw_candidates.reserve (static_cast<size_t> (maxcand));

  for (int i = nfa_s + 1; i <= nfb_s - 1; ++i)
    {
      std::vector<float> const& metrica = fondo_differenza (config) ? differenza : savsm;
      float const left = metrica[static_cast<size_t> (i - 2)];
      float const center = metrica[static_cast<size_t> (i - 1)];
      float const right = metrica[static_cast<size_t> (i)];
      if (center < left || center < right
          || savsm[static_cast<size_t> (i - 1)] < syncmin)
        {
          continue;
        }

      float const den = left - 2.0f * center + right;
      float del = 0.0f;
      if (den != 0.0f)
        {
          del = 0.5f * (left - right) / den;
        }

      float const fpeak = (static_cast<float> (i) + del) * df + f_offset;
      if (fpeak < 200.0f || fpeak > config.max_frequency_hz)
        {
          continue;
        }
      // Il picco puo' essere stato trovato nel margine: si riporta dentro
      // l'intervallo chiesto, l'unico che il chiamante ha diritto di vedere.
      if (fpeak < fa || fpeak > fb)
        {
          continue;
        }

      float const speak = fondo_differenza (config)
          ? savsm[static_cast<size_t> (i - 1)]
          : center - 0.25f * (left - right) * del;
      raw_candidates.push_back ({fpeak, speak});
      if (static_cast<int> (raw_candidates.size ()) == maxcand)
        {
          break;
        }
    }

  *ncand = static_cast<int> (raw_candidates.size ());
  if (*ncand == 0)
    {
      return;
    }

  int nq = 0;
  for (Candidate const& item : raw_candidates)
    {
      if (std::fabs (item.frequency - nfqso) <= 20.0f)
        {
          ++nq;
        }
    }

  int near_index = 0;
  int far_index = nq;
  for (Candidate const& item : raw_candidates)
    {
      int target = far_index;
      if (std::fabs (item.frequency - nfqso) <= 20.0f)
        {
          target = near_index;
          ++near_index;
        }
      else
        {
          ++far_index;
        }
      candidate[target * 2] = item.frequency;
      candidate[target * 2 + 1] = item.strength;
    }

  if (config.sort_groups)
    {
      sort_group_desc (candidate, 0, nq);
      sort_group_desc (candidate, nq, *ncand);
    }
}

}

extern "C" void ftx_getcandidates2_c (float const* dd, float fa, float fb, float syncmin,
                                      float nfqso, int maxcand, float* savg,
                                      float* candidate, int* ncand, float* sbase)
{
  static ModeConfig const config {
    45000, 1152, 576, 152, 288, 288, 5500.0f, 0.50f, true, true
  };
  run_get_candidates (config, dd, fa, fb, syncmin, nfqso, maxcand, savg, candidate, ncand, sbase);
}

extern "C" void ftx_getcandidates4_c (float const* dd, float fa, float fb, float syncmin,
                                      float nfqso, int maxcand, float* savg,
                                      float* candidate, int* ncand, float* sbase)
{
  static ModeConfig const config {
    72576, 2304, 1152, 122, 576, 576, 4910.0f, 0.65f, false, false
  };
  run_get_candidates (config, dd, fa, fb, syncmin, nfqso, maxcand, savg, candidate, ncand, sbase);
}


// ---------------------------------------------------------------------------
// FT2: candidati dal SINCRONISMO invece che dal picco dello spettro medio.
//
// getcandidates2 cerca il massimo dello spettro medio dello slot, lisciato su 15
// celle: in una banda con segnali forti vicini il gruppo dei quattro toni di una
// stazione debole viene sommerso dalla spalla di quelle forti, e il "picco" cade
// su un'altra stazione (sulle registrazioni vere il candidato piu' vicino alla
// frequenza giusta era oltre il raggio di sincronismo nel 60-70 % dei casi anche a
// -3 dB). Qui si fa come il sync2d di FT8: spettrogramma di frame lunghi un simbolo
// (288 campioni, passo 72 = quattro frame per simbolo, FFT 1152 = celle da 10,4 Hz),
// e per ogni frequenza base e per ogni inizio si sommano i 16 simboli di sincronismo
// noti (quattro parole da quattro simboli, a 0/33/66/99 simboli dall'inizio), ciascuno
// come potenza del tono giusto sul totale dei quattro toni di quel simbolo: un
// interferente forte e costante alza tutti e quattro i toni e non vince solo perche'
// e' forte. Per ogni frequenza vale il miglior inizio; i massimi locali sono i candidati.
//
// dd: nmax campioni a 12 kHz. Restituisce il numero di candidati scritti (freq = frequenza
// del tono 0, come f0 di getcandidates2; score = somma dei 16 rapporti, ~4 su solo rumore).
//
// La stessa ricerca serve FT4 (stessa struttura di trama e stesse parole di sincronismo): cambiano
// solo la durata del simbolo (576 campioni), il passo (144) e la FFT (2304), sempre quattro frame
// per simbolo e quattro celle fra un tono e l'altro.
static int sync_candidates_impl (float const* dd, int nmax, int const kNsps, int const kHop,
                                 int const kNfft, float fa, float fb, int maxn,
                                 float* freq_out, float* score_out, int* start_out)
{
  constexpr int kSyncSymbols = 4 * 4;
  constexpr int kFrameSymbols = 103;
  float const kDf = kSampleRate / static_cast<float> (kNfft);
  float const tone_spacing = kSampleRate / static_cast<float> (kNsps);
  static int const kWords[4][4] = {{0, 1, 3, 2}, {1, 0, 2, 3}, {2, 3, 1, 0}, {3, 2, 0, 1}};
  static int const kWordStart[4] = {0, 33, 66, 99};

  int const nfr = (nmax - kNsps) / kHop + 1;
  int const nstart = nfr - 4 * (kFrameSymbols - 1) - 1;        // ultimo inizio che entra
  if (nstart < 1 || maxn <= 0)
    {
      return 0;
    }
  int const nbins = std::min (kNfft / 2, static_cast<int> ((fb + 3.0f * tone_spacing) / kDf) + 8);
  int const blo = std::max (2, static_cast<int> (fa / kDf));
  int const bhi = std::min (nbins - 14, static_cast<int> (fb / kDf));
  if (bhi <= blo)
    {
      return 0;
    }

  FftBuffers fft (kNfft);
  if (!fft.valid ())
    {
      return 0;
    }
  std::vector<float> window (static_cast<size_t> (kNsps));
  for (int i = 0; i < kNsps; ++i)
    {
      window[static_cast<size_t> (i)] = 0.5f - 0.5f * std::cos (2.0f * kPi * static_cast<float> (i) / static_cast<float> (kNsps - 1));
    }

  // Potenza per frame e cella, e l'inverso del totale dei quattro toni per ogni cella base.
  int const inv_first = blo - 1;
  int const inv_count = bhi - blo + 3;
  // Four tones occupy offsets 0, 4, 8 and 12 from each searched bin.
  int const power_count = inv_count + 12;
  std::vector<float> power (static_cast<size_t> (nfr) * static_cast<size_t> (power_count), 0.0f);
  std::vector<float> inv_den (static_cast<size_t> (nfr) * static_cast<size_t> (inv_count), 0.0f);
  for (int fr = 0; fr < nfr; ++fr)
    {
      float const* src = dd + static_cast<size_t> (fr) * kHop;
      for (int i = 0; i < kNsps; ++i)
        {
          fft.in[i] = src[i] * window[static_cast<size_t> (i)];
        }
      std::fill (fft.in + kNsps, fft.in + kNfft, 0.0f);
      fftwf_execute (fft.plan);
      float* row = power.data () + static_cast<size_t> (fr) * static_cast<size_t> (power_count);
      for (int k = 0; k < power_count; ++k)
        {
          int const bin = inv_first + k;
          row[k] = fft.out[bin][0] * fft.out[bin][0] + fft.out[bin][1] * fft.out[bin][1];
        }
      float* inv = inv_den.data () + static_cast<size_t> (fr) * static_cast<size_t> (inv_count);
      for (int b = inv_first; b <= bhi + 1; ++b)
        {
          int const k = b - inv_first;
          float const d = row[k] + row[k + 4] + row[k + 8] + row[k + 12];
          inv[b - inv_first] = d > 1e-20f ? 1.0f / d : 0.0f;
        }
    }

  std::vector<float> best (static_cast<size_t> (nbins), -1.0f);
  std::vector<float> acc (static_cast<size_t> (nbins), 0.0f);
  for (int t0 = 0; t0 <= nstart; ++t0)
    {
      std::fill (acc.begin () + blo - 1, acc.begin () + bhi + 2, 0.0f);
      for (int w = 0; w < 4; ++w)
        {
          for (int s = 0; s < 4; ++s)
            {
              size_t const fr = static_cast<size_t> (t0 + 4 * (kWordStart[w] + s));
              float const* row = power.data () + fr * static_cast<size_t> (power_count) + 4 * kWords[w][s];
              float const* inv = inv_den.data () + fr * static_cast<size_t> (inv_count);
              for (int b = blo - 1; b <= bhi + 1; ++b)
                {
                  acc[static_cast<size_t> (b)] += row[b - inv_first] * inv[b - inv_first];
                }
            }
        }
      for (int b = blo - 1; b <= bhi + 1; ++b)
        {
          if (acc[static_cast<size_t> (b)] > best[static_cast<size_t> (b)])
            {
              best[static_cast<size_t> (b)] = acc[static_cast<size_t> (b)];
            }
        }
    }

  // massimi locali, migliori per primi, con esclusione di +-3 celle
  std::vector<int> idx;
  for (int b = blo; b <= bhi; ++b)
    {
      float const c = best[static_cast<size_t> (b)];
      if (c >= best[static_cast<size_t> (b - 1)] && c > best[static_cast<size_t> (b + 1)])
        {
          idx.push_back (b);
        }
    }
  std::sort (idx.begin (), idx.end (), [&best] (int a, int b) {
    return best[static_cast<size_t> (a)] > best[static_cast<size_t> (b)];
  });
  std::vector<int> chosen;
  for (int b : idx)
    {
      bool near_chosen = false;
      for (int j : chosen)
        {
          if (std::abs (j - b) <= 3)
            {
              near_chosen = true;
              break;
            }
        }
      if (near_chosen)
        {
          continue;
        }
      chosen.push_back (b);
      if (static_cast<int> (chosen.size ()) == maxn)
        {
          break;
        }
    }
  int n = 0;
  for (int b : chosen)
    {
      float const l = best[static_cast<size_t> (b - 1)];
      float const c = best[static_cast<size_t> (b)];
      float const r = best[static_cast<size_t> (b + 1)];
      float const den = l - 2.0f * c + r;
      float const del = den != 0.0f ? 0.5f * (l - r) / den : 0.0f;
      freq_out[n] = (static_cast<float> (b) + std::max (-0.5f, std::min (0.5f, del))) * kDf;
      score_out[n] = c;
      if (start_out)      // the sample where the frame begins
        {
          float highest = -1.0f;
          for (int t0 = 0; t0 <= nstart; ++t0)
            {
              float sum = 0.0f;
              for (int w = 0; w < 4; ++w)
                {
                  for (int s = 0; s < 4; ++s)
                    {
                      size_t const fr = static_cast<size_t> (t0 + 4 * (kWordStart[w] + s));
                      size_t const at = static_cast<size_t> (b - inv_first);
                      sum += power[fr * static_cast<size_t> (power_count) + static_cast<size_t> (4 * kWords[w][s]) + at]
                             * inv_den[fr * static_cast<size_t> (inv_count) + at];
                    }
                }
              if (sum > highest)
                {
                  highest = sum;
                  start_out[n] = t0 * kHop;
                }
            }
        }
      ++n;
    }
  (void) kSyncSymbols;
  return n;
}

extern "C" int ftx_ft2_sync_candidates_c (float const* dd, int nmax, float fa, float fb,
                                          int maxn, float* freq_out, float* score_out)
{
  return sync_candidates_impl (dd, nmax, 288, 72, 1152, fa, fb, maxn, freq_out, score_out, nullptr);
}

extern "C" int ftx_ft4_sync_candidates_c (float const* dd, int nmax, float fa, float fb,
                                          int maxn, float* freq_out, float* score_out, int* start_out)
{
  return sync_candidates_impl (dd, nmax, 576, 144, 2304, fa, fb, maxn, freq_out, score_out, start_out);
}
