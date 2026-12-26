# PrimeSync Riemann — il codice

**Martino Merola IU8LMC · Decodium 4.0 Core Shannon · ramo `ft8-primesync-v19` · 22 dicembre 2026**
**Stato: variante opt-in sperimentale, NON attiva di default, NON ancora pubblicata.**

## Cosa cambia

Una sola cosa: la griglia delle 17 pendenze di fase candidate dentro `ft8_v19_score` (`Detector/FtxSync.cpp`).

- **Default (invariato):** pendenze uniformi $s=(k-8)/8$, $k=0,\dots,16$, da $-1$ a $1$. Con la variante spenta il punteggio è **bit-per-bit identico** a prima: stessi valori, stesse formule.
- **Variante Riemann:** le 8 pendenze positive sono le somme cumulative delle prime 8 spaziature tra zeri non banali consecutivi della funzione zeta di Riemann ($\gamma = 14{,}134725;\ 21{,}022040;\ 25{,}010858;\ 30{,}424876;\ 32{,}935062;\ 37{,}586178;\ 40{,}918719;\ 43{,}327073;\ 48{,}005151$), normalizzate a massimo $1$, specchiate in negativo, con $0$ al centro:

$$
\pm\{0{,}2033;\ 0{,}3211;\ 0{,}4810;\ 0{,}5551;\ 0{,}6924;\ 0{,}7908;\ 0{,}8619;\ 1{,}0\},\quad 0
$$

  I pesi a priori seguono le larghezze delle celle della griglia (quadratura trapezoidale), come già fanno i pesi uniformi. Ampiezze, miscela di ipotesi (allineata/comune/indipendente/Markov), budget, candidati e decodifica LDPC **non cambiano**.

L'idea: le spaziature degli zeri di zeta mostrano repulsione tra livelli (statistica GUE): i punti non si addensano e non lasciano buchi grandi, ma la spaziatura è irregolare. Se questa irregolarità aiuti a stimare la deriva di fase a parità di punti è una domanda empirica, non una promessa.

## Come si attiva

```bash
DECODIUM_FT8_PRIMESYNC_V19=1 DECODIUM_FT8_PRIMESYNC_RIEMANN=1 ./decodium
```

Senza `DECODIUM_FT8_PRIMESYNC_RIEMANN=1` non cambia nulla. La variabile è letta una sola volta (cache statica), quindi costo zero a regime.

## Come si verifica

1. **Test interno già fatto (Monte Carlo sul punteggio):** replica Python esatta di `ft8_v19_score`, correlazioni sintetiche $3\times7$ con deriva di fase nota, fase ignota per blocco e rumore gaussiano complesso, 40.000 prove per classe, griglia uniforme vs Riemann sugli stessi dati:

   | Scenario | AUC uniforme | AUC Riemann | Rilevazione @FPR 1% unif. | Rilev. Riemann |
   |---|---|---|---|---|
   | Deriva U[-1,1], A=0,35 | 0,7118 | 0,7121 | 0,084 | 0,085 |
   | Deriva U[-1,1], A=0,50 | 0,8587 | 0,8591 | 0,291 | 0,292 |
   | Deriva U[-1,1], A=0,71 | 0,9748 | 0,9749 | 0,736 | 0,737 |
   | Deriva piccola N(0;0,25), A=0,50 | 0,8803 | 0,8812 | 0,331 | 0,335 |
   | Deriva grande \|s\|∈[0,5;1], A=0,50 | 0,8410 | 0,8405 | 0,253 | 0,252 |
   | Deriva zero, A=0,50 | 0,8919 | 0,8924 | 0,365 | 0,369 |

   **Lettura onesta:** differenza quasi nulla (≤0,001 AUC), leggermente a favore Riemann tranne derive grandi. È un test del solo punteggio, non decodifica FT8 completa: non dimostra guadagno in stazione.
2. **Verifica vera:** stessa prova A/B FT8 di PrimeSync, tre condizioni (spento / V19 uniforme / V19+Riemann) sugli stessi audio: decodifiche guadagnate, perse e false a falsi positivi pari. La variante resta solo se vince lì.
3. **Compilazione:** patch applicata su copia pulita del ramo e `g++ -std=c++17 -fsyntax-only` superato.

## File

- `PrimeSync-Riemann.patch` — patch pronta da applicare sul ramo `ft8-primesync-v19` (tocca solo `Detector/FtxSync.cpp`).
- `PrimeSync-Riemann-ipotesi.md` — nota di ricerca con le tre varianti (A griglia zeta, B passo primo, C sequenza FT2).

---

# PrimeSync Riemann — the code (English)

**Martino Merola IU8LMC · Decodium 4.0 Core Shannon · branch `ft8-primesync-v19` · 22 December 2026**
**Status: experimental opt-in variant, NOT on by default, NOT yet published.**

## What changes

One thing only: the grid of 17 candidate phase slopes inside `ft8_v19_score` (`Detector/FtxSync.cpp`).

- **Default (unchanged):** uniform slopes $s=(k-8)/8$, $k=0,\dots,16$, from $-1$ to $1$. With the variant off the score is **bit-for-bit identical** to before.
- **Riemann variant:** the 8 positive slopes are the cumulative sums of the first 8 spacings between consecutive non-trivial Riemann zeta zeros ($\gamma = 14.134725, 21.022040, 25.010858, 30.424876, 32.935062, 37.586178, 40.918719, 43.327073, 48.005151$), normalised to maximum $1$, mirrored to negative slopes, with $0$ in the middle:

$$
\pm\{0.2033, 0.3211, 0.4810, 0.5551, 0.6924, 0.7908, 0.8619, 1.0\},\quad 0
$$

  Prior weights follow the grid cell widths (trapezoidal quadrature), as the uniform weights already do. Amplitudes, hypothesis mixture (aligned/common/independent/Markov), budget, candidates and LDPC decoding **do not change**.

The idea: zeta-zero spacings show level repulsion (GUE statistics): points neither cluster nor leave large holes, but spacing is irregular. Whether that irregularity helps phase-drift estimation at equal grid size is an empirical question, not a promise.

## How to enable

```bash
DECODIUM_FT8_PRIMESYNC_V19=1 DECODIUM_FT8_PRIMESYNC_RIEMANN=1 ./decodium
```

Without `DECODIUM_FT8_PRIMESYNC_RIEMANN=1` nothing changes. The variable is read once (static cache), so steady-state cost is zero.

## How to verify

1. **Internal test already done (Monte Carlo on the score):** exact Python replica of `ft8_v19_score`, synthetic $3\times7$ correlations with known phase drift, unknown per-block phase and complex Gaussian noise, 40,000 trials per class, uniform vs Riemann grid on identical data:

   | Scenario | AUC uniform | AUC Riemann | Detection @1% FPR unif. | Detection Riemann |
   |---|---|---|---|---|
   | Drift U[-1,1], A=0.35 | 0.7118 | 0.7121 | 0.084 | 0.085 |
   | Drift U[-1,1], A=0.50 | 0.8587 | 0.8591 | 0.291 | 0.292 |
   | Drift U[-1,1], A=0.71 | 0.9748 | 0.9749 | 0.736 | 0.737 |
   | Small drift N(0,0.25), A=0.50 | 0.8803 | 0.8812 | 0.331 | 0.335 |
   | Large drift \|s\|∈[0.5,1], A=0.50 | 0.8410 | 0.8405 | 0.253 | 0.252 |
   | Zero drift, A=0.50 | 0.8919 | 0.8924 | 0.365 | 0.369 |

   **Honest reading:** difference is nearly nil (≤0.001 AUC), slightly favouring Riemann except for large drifts. This tests the score only, not full FT8 decoding: it does not prove on-air gain.
2. **Real verification:** the same FT8 A/B test as PrimeSync, three conditions (off / V19 uniform / V19+Riemann) on identical audio: gained, lost and false decodes at equal false positives. The variant stays only if it wins there.
3. **Build:** patch applied on a clean copy of the branch and `g++ -std=c++17 -fsyntax-only` passed.

## Files

- `PrimeSync-Riemann.patch` — ready to apply on branch `ft8-primesync-v19` (touches only `Detector/FtxSync.cpp`).
- `PrimeSync-Riemann-ipotesi.md` — research note with the three variants (A zeta grid, B prime step, C FT2 sequence).
