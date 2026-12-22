# PrimeSync e l'ipotesi di Riemann — nota di ricerca

**Martino Merola IU8LMC · Decodium · 22 dicembre 2026**
**Stato: ipotesi da verificare, NON parte di PrimeSync V19 attuale.**

## Il punto onesto

Nel codice attuale di PrimeSync V19 (ramo `ft8-primesync-v19`) non ci sono numeri primi né la funzione zeta di Riemann: il punteggio V19 usa 17 pendenze di fase uniformi, Bessel I0 e miscela di ipotesi. Il nome PrimeSync richiama l'idea, ma la matematica dei primi non è ancora dentro. Questa nota definisce come inserirla in modo verificabile, senza affermare legami non dimostrati tra ipotesi di Riemann e decodifica FT8.

## Dove i primi potrebbero servire davvero

### Variante A — Griglia di pendenze da zeri di zeta
Oggi le pendenze candidate sono uniformi: $s=(k-8)/8$, $k=0,\dots,16$. Gli zeri non banali della zeta, normalizzati, hanno spaziature con statistica GUE (repulsione tra livelli): non si addensano mai troppo. Ipotesi: una griglia di pendenze con spaziature tipo-zeri-zeta esplora le derive di fase con meno ridondanza della griglia uniforme a parità di punti. **Verifica:** stessa prova A/B, unica differenza griglia uniforme vs griglia zeta; guadagno = decodifiche in più a falsi positivi pari. Se non guadagna, l'ipotesi cade.

### Variante B — Ordinamento primo dei candidati
I candidati da riprovare (max 48) sono ordinati per riscontri. Un passo primo modulo il numero di candidati (permutazione a passo primo) visita la coda senza ripetizioni e rompe gli addensamenti in frequenza/tempo dei duplicati quasi identici. **Verifica:** a budget ridotto (es. 12 tentativi), quanti recuperi veri entro i primi N tentativi, ordinamento attuale vs passo primo.

### Variante C — Sequenza tipo-Costas da primi (per FT2)
Per un modo nuovo (FT2) si può progettare una sequenza di sincronismo con passi primi modulo la lunghezza: un passo primo $p$ modulo $n$ genera una permutazione completa senza ripetizioni prima di $n$ passi, proprietà affine a quella Costas (niente allineamenti ripetuti). **Verifica:** autocorrelazione tempo-frequenza della sequenza proposta vs Costas classica: picco secondario massimo, lobi laterali. Solo se l'autocorrelazione è a puntina è ingegneria; altrimenti è poesia.

## Regola

Ogni variante entra in Decodium solo se vince la sua prova A/B contro la versione attuale, a falsi positivi controllati. Riemann ispira l'ipotesi; le misure decidono.

---

# PrimeSync and the Riemann hypothesis — research note (English)

**Martino Merola IU8LMC · Decodium · 22 December 2026**
**Status: hypothesis to be tested, NOT part of current PrimeSync V19.**

## The honest point

Current PrimeSync V19 code (branch `ft8-primesync-v19`) contains no prime numbers and no Riemann zeta function: the V19 score uses 17 uniform phase slopes, Bessel I0 and a hypothesis mixture. The PrimeSync name evokes the idea, but prime mathematics is not in yet. This note defines how to insert it verifiably, without claiming unproven links between the Riemann hypothesis and FT8 decoding.

## Where primes could genuinely help

### Variant A — Slope grid from zeta zeros
Today candidate slopes are uniform: $s=(k-8)/8$, $k=0,\dots,16$. Normalised non-trivial zeta zeros have GUE spacing statistics (level repulsion): they never cluster too much. Hypothesis: a slope grid with zeta-zero-like spacings explores phase drifts with less redundancy than the uniform grid at equal point count. **Test:** same A/B, only difference uniform vs zeta grid; gain = extra decodes at equal false positives. If it does not gain, the hypothesis falls.

### Variant B — Prime-step candidate ordering
Retry candidates (max 48) are ranked by matches. A prime step modulo the candidate count visits the queue without repetition and breaks frequency/time clustering of near-duplicates. **Test:** at reduced budget (e.g. 12 attempts), true recoveries within the first N attempts, current ordering vs prime step.

### Variant C — Prime-based Costas-like sequence (for FT2)
For a new mode (FT2), a sync sequence with prime steps modulo its length: a prime step $p$ modulo $n$ generates a full permutation with no repeats before $n$ steps, akin to the Costas property (no repeated alignments). **Test:** time-frequency autocorrelation of the proposed sequence vs classic Costas: maximum secondary peak, sidelobes. Only if the autocorrelation is a thumbtack is it engineering; otherwise it is poetry.

## Rule

Each variant enters Decodium only if it wins its A/B test against the current version, at controlled false positives. Riemann inspires the hypothesis; measurements decide.
