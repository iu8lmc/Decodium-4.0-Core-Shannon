# PrimeSync V19 — prova A/B controllata (22 dicembre 2026)

Repo `iu8lmc/Decodium-4.0-Core-Shannon`, ramo `ft8-primesync-v19`, commit `54c2e14`.
Nessun commit/push; nessuna modifica permanente al repo. Patch locali solo in
`~/workspace/decodium/ab-work/patched/` (dichiarate sotto).

## Risultato in breve

1. **Il ramo, così com'è pushato, non compila**: `Detector/FtxFt8Stage4.cpp:9348`
   usa `originalMatches`, mai dichiarata (verificato con `g++ -fsyntax-only` sul
   file originale). È probabilmente anche una delle cause delle CI rosse.
2. Con la patch locale minima (sotto), **PrimeSync acceso vs spento non ha
   aggiunto nessuna decodifica** in 110 file sintetici: `prime_added=0` in
   tutte le 110 run con PrimeSync acceso. Le differenze off/on osservate
   (37 vs 35 hit) sono nondeterminismo da deadline/CPU, non PrimeSync.
3. Perché non aggiunge nulla, tre cause misurate:
   - **Filtro matches 6–14**: il candidato vero scartato per CRC a −21 dB aveva
     `matches=17` (nsync Costas su 21) e viene escluso; entrano in coda quasi
     solo candidati di rumore (nei 6 file di solo rumore: 8 candidati in coda).
   - **Deadline**: `recover()` si ferma se `ftx_ft8_stage4_cancelled_c()` è vero,
     cioè se la decodifica principale ha consumato il budget. Su questa VM
     (CPU limitata a ~1,5 core) la principale brucia sempre la deadline di 4 s,
     quindi il retry non parte mai. In produzione dipende da quanto resta di
     `maxDecodeMs` quando la principale finisce.
   - **Budget retry 500 ms**: su questa VM un solo tentativo in processo
     isolato costa ~1,3 s; con budget 500 ms andrebbe in timeout.
4. **Il meccanismo però funziona** quando viene alimentato: test esplorativo
   con filtro allargato a 6–21, deadline azzerata prima del retry e budget
   5 s: a −21 dB PrimeSync ha recuperato **2 decodifiche su 8** che la
   principale aveva perso (t4, t7), 0 a −22/−23 dB. Nessun falso positivo
   in nessun test (0 messaggi diversi da quello piantato, anche su solo rumore).

## Metodo

- Build leggera, niente GUI: harness C++ proprio che replica
  `FT8DecodeWorker` (stage4 + `prime8::recover`, processo isolato
  `--ft8-prime-retry`), compilando solo i sorgenti Detector/Modulator/lib
  necessari. Qt 6.7.3 base via aqtinstall, FFTW 3.3.10 single dai sorgenti,
  header Boost 1.86 (apt bloccato dal proxy: 403 su archive.ubuntu.com).
  `tests/ft8_stage_compare` non bastava: chiama stage4 diretto, senza il
  wrapper PrimeSync del worker.
- Profilo "deep" del `decode_bench` del repo: depth 4, AP on, OSD (3,4),
  LDPC max iter 30, banda 1250–1750 Hz, deadline principale 4000 ms.
  Unica differenza A/B: `DECODIUM_FT8_PRIMESYNC_V19=1`.
- Audio sintetico con verità di terra: messaggio `CQ IU8LMC JN70` a 1500 Hz
  generato con `tests/ft8_make_test_wav.cpp` del repo (encoder/modulatore di
  produzione), AWGN calibrato SNR in banda di riferimento 2500 Hz
  (convenzione ft8sim), seed fissi. 110 file: AWGN −18…−24 dB ×8 prove;
  drift lineare ±0,3 Hz/s a −19…−22 dB ×6; solo rumore ×6.
  Falsi positivi = qualsiasi decodifica ≠ messaggio piantato.

### Patch locali dichiarate (solo in ab-work/patched/)

- `FtxFt8Stage4.cpp`: definita `originalMatches` = nsync Costas (0–21) del
  candidato, esportato da `decode_main_candidate_cpp` via thread_local.
  Senza questa patch il codice non compila; l'interpretazione matches=nsync
  è coerente col filtro 6–14 in `Ft8PrimeRetry.hpp`, ma è una nostra
  ricostruzione, non verificata con l'autore.
- Solo nel test esplorativo finale: filtro coda 6–21 invece di 6–14,
  deadline azzerata prima di `recover()`, budget retry 5000 ms.
- Stub vuoti per simboli di altri modi (FT2/FST4/Q65 emit) non esercitati.

## Risultati A/B (codice come pushato + patch compilazione)

Hit = messaggio piantato decodificato. Tempo = wall medio per file (VM lenta,
valore relativo).

| Tipo | SNR dB | Prove | Off | PrimeSync on | Guadagnate* | Perse* | False off/on | Coda retry (on) | Tempo off/on s |
|---|---|---|---|---|---|---|---|---|---|
| AWGN | −18 | 8 | 8 | 8 | 0 | 0 | 0/0 | 0 | 5,6 / 4,7 |
| AWGN | −19 | 8 | 7 | 6 | — | — | 0/0 | 0 | 5,5 / 5,0 |
| AWGN | −20 | 8 | 5 | 5 | — | — | 0/0 | 0 | 5,4 / 5,7 |
| AWGN | −21 | 8 | 3 | 4 | — | — | 0/0 | 0 | 5,4 / 6,7 |
| AWGN | −22 | 8 | 0 | 0 | 0 | 0 | 0/0 | 0 | 5,1 / 5,4 |
| AWGN | −23 | 8 | 0 | 0 | 0 | 0 | 0/0 | 0 | 6,5 / 6,2 |
| AWGN | −24 | 8 | 0 | 0 | 0 | 0 | 0/0 | 0 | 6,2 / 5,8 |
| Drift +0,3 Hz/s | −19 | 6 | 6 | 4 | — | — | 0/0 | 0 | 6,1 / 4,9 |
| Drift +0,3 Hz/s | −20 | 6 | 0 | 0 | 0 | 0 | 0/0 | 0 | 5,8 / 6,1 |
| Drift −0,3 Hz/s | −19 | 6 | 5 | 6 | — | — | 0/0 | 0 | 5,4 / 5,7 |
| Drift −0,3 Hz/s | −20 | 6 | 3 | 2 | — | — | 0/0 | 0 | 5,2 / 5,7 |
| Drift ±0,3 Hz/s | −21/−22 | 24 | 0 | 0 | 0 | 0 | 0/0 | 0 | ~6 / ~5,5 |
| Solo rumore | — | 6 | 0 | 0 | 0 | 0 | 0/0 | 8 candidati | 5,1 / 4,8 |

\* Guadagnate/perse appaiate complessive: +3 / −5 su 110 file, ma
`prime_added=0` ovunque: sono fluttuazioni della decodifica principale
(deadline + thread su CPU limitata), non effetto PrimeSync. Soglia AWGN
osservata ~−20,5 dB, coerente col riferimento WSJT-X del decode_bench.

Nota drift: a −20 dB con drift +0,3 Hz/s la principale perde tutto (0/6).

## Test esplorativo (filtro 6–21, budget 5 s, deadline azzerata)

Solo AWGN, PrimeSync acceso, 8 prove per SNR:

| SNR dB | Principale | + PrimeSync | Aggiunte da PrimeSync |
|---|---|---|---|
| −20 | 8/8 | 8/8 | 0 |
| −21 | 4/8 | 6/8 | **2** |
| −22 | 0/8 | 0/8 | 0 |
| −23 | 0/8 | 0/8 | 0 |

Costo: +~1,0–1,8 s per file con candidati in coda su questa VM
(processo isolato + retry LDPC/OSD).

## Conclusione onesta

- Come pushato: non compila; con la patch di compilazione, PrimeSync non
  guadagna nulla perché il candidato vero viene filtrato fuori (matches>14)
  e/o il retry non parte per deadline/budget.
- Il cuore (punteggio sync coerente + retry LDPC/OSD) ha recuperato 2/8 a
  −21 dB quando alimentato: segnale promettente ma campione piccolo.
- Nessun falso positivo osservato (110 file + esplorativo), ma con coda
  quasi vuota il rischio falso positivo non è ancora misurato davvero.
- Prossimi passi consigliati: definire `originalMatches` nel repo (nsync?),
  allargare/ripensare il filtro (es. 6–21 o priorità a matches alti),
  riservare budget al retry prima della deadline principale, poi ripetere
  A/B su catture reali in banda affollata (bench_real del repo).

## Limiti

VM con CPU limitata (~1,5 core): tempi assoluti non rappresentativi del PC
di Martino; deadline 4 s scelta per contenere i tempi può penalizzare la
principale rispetto alla produzione. Singolo segnale sintetico in banda
stretta: non misura banda affollata né fading reale. Campioni piccoli
(6–8 prove/punto): differenze di 1 hit non sono significative.

Artefatti: `~/workspace/decodium/ab-work/` (harness.cpp, build.sh,
gen_dataset.py, run_ab.py, results.json, data/, patched/).
