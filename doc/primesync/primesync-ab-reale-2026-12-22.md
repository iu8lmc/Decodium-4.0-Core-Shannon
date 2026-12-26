# PrimeSync V19 — prova A/B su registrazioni FT8 reali (22 dicembre 2026)

Richiesta di Martino IU8LMC: provare PrimeSync su audio veri con QRM reale,
non solo sintetico. Nessun push su GitHub. Nessuna interferenza con
`~/workspace/decodium/fix-work/` (correzioni in preparazione da altro agente).

## Registrazioni trovate

### Repository di Martino (iu8lmc)

Controllati gli elenchi file di `Decodium-4.0-Core-Shannon` (ramo
`ft8-primesync-v19`), `Decodium-3.0-Shannon`, `Decodium`, `decodium-sdr`,
`Decodium3-Android`:

- **Nessuna registrazione FT8/FT2 off-air** nei repo. Solo due fixture FT8
  sintetiche in `Decodium-4.0-Core-Shannon/tests/bridge_refactor_fixtures/`
  (`ft8-k1abc-1500.wav`, `ft8-9h1sr-1300.wav`, 15 s) e fixture SSTV EasyPAL
  `.flac` (altro modo).
- **FT2**: nessuna registrazione `.wav` FT2 nei repo; gli script di test
  rimandano a fixture generate in build locale (`busy-ft2-20261115.wav` ecc.),
  non versionate. PrimeSync è FT8: per FT2 serve un porting dedicato
  (slot 3,8 s, sincronismo e decoder diversi); **non** è stato finto un test
  FT2 col decoder FT8.

### Registrazioni reali pubbliche usate

| Fonte | File | Formato | Contenuto |
|---|---|---|---|
| Sample ufficiali WSJT-X (SourceForge, `samples/FT8/`) | `210703_133430.wav`, `181201_180245.wav`, `170709_135615.wav` | 15 s, 12 kHz mono 16 bit | Slot reali banda affollata; il 170709 (2017) non decodifica in nessuna condizione (probabile protocollo FT8 pre-2019) |
| `kgoba/ft8_lib` `test/wav/20m_busy/` | `test_01.wav` … `test_38.wav` (38) | 15 s, 12 kHz mono | 20 m molto affollati, QRM reale; riferimento noto ~50 decode/slot con decoder leggero |
| `kgoba/ft8_lib` `test/wav/` | `191111_110115…110700.wav` (9) | 15 s, 12 kHz mono | Slot reali consecutivi 2019 |
| `kgoba/ft8_lib` `test/wav/` | `websdr_test1…13.wav` (13) | 15 s, 12 kHz mono | Catture WebSDR reali. Esclusi `websdr_test14…20` (6,4 kHz, formato non compatibile con l'harness) |

Totale: **63 slot reali**, scaricati come soli file audio pubblici in
`~/workspace/decodium/real-work/`; nessun codice eseguito da repo esterni.

## Metodo

Stesso harness della prova sintetica (`ab-work/harness.cpp`, replica del
worker: stage4 deep depth 4 + AP + OSD(3,4)), banda piena **200–3000 Hz**,
deadline principale **20 s** uguale per tutte le condizioni (su questa VM la
principale deep in banda piena consuma sempre tutta la deadline; in produzione
sul PC di Martino i tempi saranno diversi). Tre condizioni sugli stessi file:

1. **off** — PrimeSync spento (`harness_v19` senza variabile).
2. **v19** — V19 attuale con patch locale di compilazione (`originalMatches`
   = nsync Costas), filtro candidati **6–14**, budget retry come produzione
   (500 ms, e retry bloccato se la principale ha consumato la deadline).
3. **wide** — variante esplorativa dichiarata: filtro **6–21**, deadline
   azzerata prima del retry, budget retry **8 s**.

189 run (63 file × 3), 4 in parallelo con condizioni interlacciate.
`prime_added` conta solo le decodifiche aggiunte dal retry PrimeSync
(marcate `prime=1`), distinto dalle fluttuazioni della principale.

## Risultati (tutto insieme)

| Gruppo | File | Decode off | Decode v19 | Decode wide | Coda retry v19 | Coda retry wide | prime_added v19/wide |
|---|---|---|---|---|---|---|---|
| Sample WSJT-X | 3 | 7 | 7 | 12 | 2 | 7 | 0 / 0 |
| 20m_busy | 38 | 242 | 237 | 246 | 10 | 10 | 0 / 0 |
| 191111 | 9 | 39 | 37 | 30 | 3 | 4 | 0 / 0 |
| WebSDR | 13 | 76 | 74 | 66 | 2 | 3 | 0 / 0 |
| **Totale** | **63** | **364** | **355** | **354** | **17** (16 file) | **24** (18 file) | **0 / 0** |

- **`prime_added = 0` in tutte le 126 run con PrimeSync acceso**, anche nella
  variante allargata con budget 8 s e deadline azzerata. In QRM reale il
  risultato è lo stesso del sintetico: nessun guadagno misurato.
- Le differenze di totale off/v19/wide (guadagnate/perse appaiate: off→v19
  +3/−12, off→wide +12/−22 messaggi) sono **nondeterminismo della
  decodifica principale** tagliata dalla deadline su CPU limitata/contesa,
  non effetto PrimeSync: le aggiunte marcate PrimeSync sono zero.
- Tempo mediano per file: off 20,8 s, v19 21,1 s, wide 21,3 s (dominato
  dalla deadline di 20 s; il retry allargato aggiunge poco perché la coda è
  quasi sempre vuota o cortissima).
- SNR delle decodifiche: minimo −19 dB, mediana +2 dB in entrambe le
  condizioni off/wide: la principale, tagliata a 20 s su questa VM, non
  arriva ai segnali più deboli dove PrimeSync dovrebbe lavorare (il sample
  ufficiale 210703 dà 3–7 decode qui contro 14 del riferimento jt9 e 16
  ottenuti una volta con deadline 60 s in sequenziale).

## Perché la coda resta vuota anche in banda vera

Distribuzione dei `matches` (nsync Costas 0–21) dei candidati scartati per
CRC visti dalla raccolta, variante wide, 171 eventi su 63 file:

| matches | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 11 | 15 | 18 | 19 | 20 | 21 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| eventi | 11 | 24 | 48 | 37 | 26 | 9 | 5 | 1 | 1 | 1 | 2 | 1 | 1 | 4 |

- La stragrande maggioranza degli scartati CRC in banda affollata ha
  **matches ≤ 5** (146/171): sono candidati di rumore/interferenza, sotto
  anche il filtro allargato (≥6). Solo 25 eventi entrano nel filtro 6–21 e
  17 nel 6–14, spalmati su 63 slot: in media **0,3 candidati/file** in coda.
- I pochi candidati con matches alti (18–21, 8 eventi) sono quelli che il
  filtro 6–14 esclude e l'allargato include, ma neppure loro, riprovati con
  budget 8 s, hanno prodotto una decodifica nuova in questi slot.
- Sottoinsieme con deadline lunga (60 s principale + 15 s retry, sequenziale,
  4 file: sample 210703, busy test_01/test_06, websdr_test6): principale
  9/12/12/12 decode, coda 0/2/1/0, **prime_added ancora 0**.

## Conclusione onesta

In QRM reale, con questo harness e questi tempi, **non cambia nulla rispetto
al sintetico**: PrimeSync V19, e anche la variante allargata, non ha aggiunto
nessuna decodifica su 63 slot veri in banda affollata. Non è una prova che il
cuore (sync coerente + retry) non possa funzionare — nel sintetico alimentato
a mano ha recuperato 2/8 a −21 dB — ma in banda vera la raccolta quasi non
viene alimentata: gli scartati CRC sono quasi tutti candidati deboli
(matches ≤5), e la principale tagliata dalla deadline non scava abbastanza
in profondità da generare quasi-decodificati veri da riprovare.

Per una misura decisiva servono, in ordine:
1. Le correzioni già in preparazione (definizione `originalMatches`, filtro
   a priorità, budget riservato) — necessarie ma, da questi dati, non
   sufficienti da sole.
2. Ripensare la raccolta: in banda affollata il segnale da salvare sta tra i
   matches bassi o non arriva neppure a candidato CRC; valutare soglia più
   bassa con priorità stretta (sync score, vicinanza a frequenze con attività)
   o raccolta da passate di sottrazione.
3. Misura su macchina veloce con deadline di produzione e, meglio, catture
   registrate da Martino con Decodium (`Record RX` + `slice_recording.py` del
   repo): lì banda, antenna e QRM sono i suoi, e la principale completa il
   lavoro come in stazione.

## Limiti

- Verità di terra ignota sugli audio reali: un eventuale messaggio nuovo
  sarebbe "plausibile da validare" (callsign/coerenza), non un guadagno
  dimostrato. Qui non ce n'è stato nessuno da validare.
- VM lenta e contesa, deadline 20 s: la principale è troncata rispetto alla
  produzione e i totali fluttuano tra run (nondeterminismo misurato); il
  confronto valido è `prime_added`, che è zero in modo stabile.
- Campione: 63 slot di tre sorgenti; il sample 2017 è di protocollo vecchio.
- Patch locali dichiarate come nella prova sintetica; repo di Martino intatto.

Artefatti: `~/workspace/decodium/real-work/` (`run_real.py`,
`results_real.json`, `results_real_extra.json`, log, audio scaricati,
`harness_v19`, `harness_wide`, `build-v19/`).
