# Bollettino tecnico — PrimeSync V19 in Decodium

**Martino Merola IU8LMC · Decodium 4.0 Core Shannon · ramo `ft8-primesync-v19` · 22 dicembre 2026**

> Costas trova il segnale. PrimeSync riprova quelli che Costas aveva quasi trovato.

> **Nota contestuale (22 dicembre 2026).** Il 20 novembre 2026 Levent Alpöge (Anthropic) ha annunciato una dimostrazione dell'ipotesi di Riemann trovata lavorando con Claude, in Lean (~17 milioni di righe); il 21 novembre 2026 Lean FRO e Mathlib Initiative ne hanno dichiarato la correttezza con piena fiducia, ricompilazione indipendente anche al MIT; il metodo coprirebbe anche l'ipotesi generalizzata per funzioni L di Dirichlet. Fonti: [Scientific American](https://www.scientificamerican.com/article/the-ai-riemann-hypothesis-proof-is-almost-certainly-true-independent-mathematicians-attest/), [Techboom](https://techboom.net/ipotesi-riemann-claude/). Un mese dopo, la variante Riemann di PrimeSync porta gli zeri di zeta nel sincronismo FT8 in forma verificabile: contesto e tempismo, nessun legame dimostrato con la dimostrazione.
>
> **Context note (22 December 2026).** On 20 November 2026 Levent Alpöge (Anthropic) announced a proof of the Riemann hypothesis found working with Claude, in Lean (~17 million lines); on 21 November 2026 the Lean FRO and Mathlib Initiative stated full confidence in its correctness, with independent recompilation also at MIT; the method would also cover the generalized hypothesis for Dirichlet L-functions. Sources: [Scientific American](https://www.scientificamerican.com/article/the-ai-riemann-hypothesis-proof-is-almost-certainly-true-independent-mathematicians-attest/), [Techboom](https://techboom.net/ipotesi-riemann-claude/). One month later, PrimeSync's Riemann variant brings the zeta zeros into FT8 synchronisation in verifiable form: context and timing, no demonstrated link with the proof.

## 1. Il sincronismo Costas classico (FT8)

Ogni trasmissione FT8 contiene tre blocchi di sincronismo (inizio, centro, fine). Ogni blocco è la sequenza di 7 toni

$$
c = (3,\,1,\,4,\,0,\,6,\,5,\,2),
$$

un array di Costas: per ogni spostamento non nullo $(\Delta t, \Delta f)$ la sequenza non si allinea con se stessa, quindi tempo e frequenza si stimano insieme cercando il massimo della correlazione.

Per il simbolo $i \in \{0,\dots,6\}$ e il blocco $g \in \{0,1,2\}$ il correlatore complesso è

$$
z_{g,i} = \sum_{j=0}^{31} x[\,i_0 + 36\cdot 32\, g + 32 i + j\,]\; \overline{p_i[j]},
$$

dove $x$ è il segnale complesso decimato, $p_i$ il modello del tono $c_i$ e $i_0$ l'offset candidato. Il punteggio classico è incoerente (solo potenze):

$$
S_{\text{classico}} = \sum_{g=0}^{2}\sum_{i=0}^{6} |z_{g,i}|^2 .
$$

Limite: la fase è buttata via. Con deriva di frequenza, fading o fase che ruota tra i blocchi, un segnale vero può restare sotto soglia o produrre un candidato che poi fallisce il CRC.

## 2. PrimeSync V19: secondo tentativo selettivo

PrimeSync **non modifica la sequenza Costas** né il percorso di decodifica normale. È attivo per impostazione predefinita nelle decodifiche FT8 complete idonee, con profondità $\ge 4$, senza pressione risorse e fuori dalle modalità speciali. Non richiede variabili d'ambiente.

1. **Raccolta.** Durante la decodifica normale vengono raccolti i candidati scartati per CRC errato con numero di riscontri Costas $m$ nella finestra

$$
6 \le m \le 21 .
$$

2. **Selezione.** I candidati sono ordinati per $m$ decrescente e punteggio; deduplica entro 2 Hz / 0,16 s; esclusi quelli entro 3 Hz da frequenze già decodificate; al massimo **48 tentativi**.
3. **Budget e isolamento.** Tempo massimo $\min(500\,\text{ms},\, T_{\text{residuo}})$; esecuzione in processo figlio isolato (`--ft8-prime-retry`), con timeout e terminazione se sfora.
4. **Decodifica.** LDPC fino a 50 iterazioni, OSD (3,4); accettazione solo se tipo valido, frequenza finale entro 6,25 Hz dal candidato, SNR finito; aggiunti solo messaggi nuovi.

## 3. Il punteggio coerente V19

Nel secondo tentativo il punteggio classico è sostituito da una log-verosimiglianza che usa le correlazioni complesse $z_{g,i}$.

### 3.1 Proiezione con deriva di fase

Per ogni blocco $g$ e per 17 pendenze di fase candidate

$$
s \in \left\{-1, -\tfrac{7}{8}, \dots, 0, \dots, \tfrac{7}{8}, 1\right\},
\qquad s = \frac{k-8}{8},\ k=0,\dots,16,
$$

si calcola la proiezione coerente dei 7 simboli

$$
P_g(s) = \sum_{i=0}^{6} z_{g,i}\, e^{-j i s}.
$$

Con fase ignota uniforme, la verosimiglianza marginale di un blocco con ampiezza $A$ è proporzionale alla funzione di Bessel modificata $I_0$:

$$
\ell_g(s; A) = \log I_0\!\big(2A\,|P_g(s)|\big).
$$

Le ampiezze considerate sono tre, con priori $(0{,}25;\ 0{,}50;\ 0{,}25)$:

$$
A \in \{\,0{,}3548,\ 0{,}5012,\ 0{,}7079\,\}
\quad\text{(cioè } -9,\ -6,\ -3\ \text{dB in potenza).}
$$

### 3.2 Ipotesi sulla pendenza

Quattro ipotesi, combinate con `log-sum-exp`:

- **Allineata** (pendenza nulla in tutti i blocchi):
  $\;L_{\text{al}} = \sum_g \ell_g(0)$.
- **Comune** (stessa pendenza ignota nei tre blocchi, con prior che favorisce gli estremi):
  $\;L_{\text{com}} = \operatorname{LSE}_s \big[\sum_g \ell_g(s) + \log w_c(s)\big]$.
- **Indipendente** (pendenza libera per blocco):
  $\;L_{\text{ind}} = \sum_g \operatorname{LSE}_s \big[\ell_g(s) + \log w(s)\big]$.
- **Markov** (persistenza della pendenza tra blocchi adiacenti, $\rho = 0{,}5$):
  miscela di "entrambe le coppie coerenti", "una coppia coerente" e "indipendente" con pesi $\rho^2$, $\rho(1-\rho)$, $(1-\rho)^2$.

### 3.3 Miscela finale

$$
L(A) = \operatorname{LSE}\Big(
\log 0{,}31 + L_{\text{al}},\;
\log 0{,}48 + L_{\text{com}},\;
\log 0{,}18 + L_{\text{ind}},\;
\log 0{,}03 + L_{\text{mk}}
\Big),
$$

$$
\log \mathcal{L} = \operatorname{LSE}_{A}\Big(\log \pi_A - 21 A^2 + L(A)\Big),
$$

dove $-21A^2$ è la penalità energetica (21 = 3 blocchi × 7 simboli). Il punteggio restituito è $\operatorname{softplus}(\log\mathcal{L})$, che conserva l'ordinamento V19 restando positivo e finito per l'API di sincronismo esistente.

In parole: il punteggio classico chiede "quanta potenza c'è nei toni Costas?"; V19 chiede "i tre blocchi raccontano la stessa storia di fase, con una deriva plausibile e un'ampiezza plausibile?".

## 4. Cosa cambia, cosa non cambia

| | Costas classico | PrimeSync V19 |
|---|---|---|
| Sequenza toni | 3-1-4-0-6-5-2 | la stessa |
| Punteggio | $\sum |z|^2$ incoerente | log-verosimiglianza coerente di fase |
| Candidati | tutti | solo scartati CRC con $6 \le m \le 21$ |
| Attivazione | sempre | opt-in, FT8, profondità $\ge 4$ |
| Costo | — | ≤ 48 tentativi, ≤ ~500 ms, processo isolato |
| Rischio | perdere segnali al limite | falsi positivi (da misurare) |

## 5. Verifica

Prova A/B controllata (22 dicembre 2026), stessi audio sintetici con verità di terra (`CQ IU8LMC JN70`, 1500 Hz, AWGN calibrato, 110 file, SNR −18…−24 dB, deriva ±0,3 Hz/s, solo rumore), unica differenza PrimeSync on/off:

- **Come pushato il ramo non compilava**: `originalMatches` mai dichiarata in `FtxFt8Stage4.cpp`. Corretto definendola come nsync Costas (0–21) del candidato.
- Con la sola patch di compilazione, `prime_added=0` in tutte le 110 run: il filtro 6–14 escludeva il candidato vero a −21 dB (`matches=17`) e la deadline principale consumava il budget del retry.
- Test esplorativo (filtro 6–21, deadline azzerata, budget 5 s): a −21 dB PrimeSync ha recuperato **2 decodifiche su 8** perse dalla principale; 0 a −22/−23 dB. **Nessun falso positivo** in nessun test.
- Correzioni applicate: filtro 6–21 con priorità a matches alti; riserva di 530 ms dentro `maxDecodeMs` per il retry (tempo totale invariato); deadline principale azzerata prima di `recover()`.
- Riesecuzione sottoinsieme −20/−21 dB con le correzioni e budget di produzione (500 ms) su VM lenta (~1,5 core): i candidati veri ora entrano in coda e il retry parte, ma un tentativo costa 0,59–1,36 s sulla VM, quindi `prime_added=0` per timeout; con budget diagnostico 5 s gli stessi file −21 dB danno **2 recuperi** (t4, t7). Sul PC di stazione il costo per tentativo va rimisurato: se supera ~500 ms, il budget va alzato.
- Limiti: singolo segnale sintetico, banda stretta, campioni piccoli (8 prove/punto), tempi VM non rappresentativi. Prossimo passo: A/B su catture reali in banda affollata.

## 6. Riferimenti nel codice

- `Detector/FtxSync.cpp` — `sync8_metric`, `ft8_v19_score`, `log_i0`
- `Detector/Ft8PrimeRetry.hpp` / `.inc` — coda candidati, budget, processo isolato
- `Detector/FT8DecodeWorker.cpp` — condizioni di attivazione
- `Detector/FtxFt8Stage4.cpp` — raccolta dei candidati scartati

---

# Technical bulletin — PrimeSync V19 in Decodium (English)

**Martino Merola IU8LMC · Decodium 4.0 Core Shannon · branch `ft8-primesync-v19` · 22 December 2026**

> Costas finds the signal. PrimeSync retries the ones Costas almost found.

## 1. Classic Costas sync (FT8)

Every FT8 transmission carries three sync blocks (start, middle, end). Each block is the 7-tone sequence

$$
c = (3,\,1,\,4,\,0,\,6,\,5,\,2),
$$

a Costas array: for any non-zero shift $(\Delta t, \Delta f)$ it never aligns with itself, so time and frequency are estimated jointly by maximising correlation.

For symbol $i \in \{0,\dots,6\}$ and block $g \in \{0,1,2\}$ the complex correlator is

$$
z_{g,i} = \sum_{j=0}^{31} x[\,i_0 + 36\cdot 32\, g + 32 i + j\,]\; \overline{p_i[j]},
$$

with $x$ the decimated complex signal, $p_i$ the tone-$c_i$ template and $i_0$ the candidate offset. The classic score is incoherent (power only):

$$
S_{\text{classic}} = \sum_{g=0}^{2}\sum_{i=0}^{6} |z_{g,i}|^2 .
$$

Limitation: phase is discarded. Under frequency drift, fading, or phase rotation across blocks, a real signal can stay below threshold or yield a candidate that then fails CRC.

## 2. PrimeSync V19: selective second attempt

PrimeSync **does not change the Costas sequence** or the normal decode path. It is enabled by default for eligible full-slot FT8 decodes, depth $\ge 4$, without resource pressure, and outside special modes. No environment variable is required.

1. **Collection.** During normal decoding, candidates rejected for bad CRC with Costas match count $m$ in the window $6 \le m \le 21$ are collected.
2. **Selection.** Ranked by $m$ and score; deduplicated within 2 Hz / 0.16 s; excluded within 3 Hz of already decoded frequencies; at most **48 attempts**.
3. **Budget and isolation.** Time cap $\min(500\,\text{ms},\, T_{\text{remaining}})$; isolated child process (`--ft8-prime-retry`) with timeout.
4. **Decoding.** LDPC up to 50 iterations, OSD (3,4); accepted only with valid type, final frequency within 6.25 Hz of the candidate, finite SNR; only new messages added.

## 3. The V19 coherent score

In the retry, the classic score is replaced by a log-likelihood using the complex correlations $z_{g,i}$.

### 3.1 Phase-drift projection

For each block $g$ and 17 candidate phase slopes $s = (k-8)/8$, $k=0,\dots,16$:

$$
P_g(s) = \sum_{i=0}^{6} z_{g,i}\, e^{-j i s}.
$$

With uniform unknown phase, the marginal likelihood of a block with amplitude $A$ is proportional to the modified Bessel function $I_0$:

$$
\ell_g(s; A) = \log I_0\!\big(2A\,|P_g(s)|\big),
\qquad
A \in \{0.3548,\ 0.5012,\ 0.7079\}
$$

with priors $(0.25, 0.50, 0.25)$ (i.e. $-9, -6, -3$ dB in power).

### 3.2 Slope hypotheses

Combined with `log-sum-exp`: **aligned** (zero slope everywhere), **common** (one unknown slope for all blocks), **independent** (free slope per block), and **Markov** (slope persistence across adjacent blocks, $\rho = 0.5$).

### 3.3 Final mixture

$$
L(A) = \operatorname{LSE}\big(
\log 0.31 + L_{\text{al}},\;
\log 0.48 + L_{\text{com}},\;
\log 0.18 + L_{\text{ind}},\;
\log 0.03 + L_{\text{mk}}
\big),
$$

$$
\log \mathcal{L} = \operatorname{LSE}_{A}\big(\log \pi_A - 21 A^2 + L(A)\big),
$$

where $-21A^2$ is the energy penalty (21 = 3 blocks × 7 symbols). The returned score is $\operatorname{softplus}(\log\mathcal{L})$, preserving V19 ranking while staying positive and finite for the existing sync API.

In words: the classic score asks "how much power is in the Costas tones?"; V19 asks "do the three blocks tell the same phase story, with a plausible drift and a plausible amplitude?".

## 4. What changes, what does not

| | Classic Costas | PrimeSync V19 |
|---|---|---|
| Tone sequence | 3-1-4-0-6-5-2 | the same |
| Score | incoherent $\sum |z|^2$ | coherent phase log-likelihood |
| Candidates | all | CRC-rejected only, $6 \le m \le 21$ |
| Activation | always | opt-in, FT8, depth $\ge 4$ |
| Cost | — | ≤ 48 attempts, ≤ ~500 ms, isolated process |
| Risk | losing borderline signals | false positives (to be measured) |

## 5. Verification

Controlled A/B test (22 December 2026), identical synthetic audio with ground truth (`CQ IU8LMC JN70`, 1500 Hz, calibrated AWGN, 110 files, SNR −18…−24 dB, ±0.3 Hz/s drift, noise only), PrimeSync on/off as the only difference:

- **As pushed, the branch did not compile**: `originalMatches` was never declared in `FtxFt8Stage4.cpp`. Fixed by defining it as the candidate's Costas nsync (0–21).
- With only the compile fix, `prime_added=0` in all 110 runs: the 6–14 filter excluded the true candidate at −21 dB (`matches=17`) and the main deadline consumed the retry budget.
- Exploratory test (6–21 filter, deadline cleared, 5 s budget): at −21 dB PrimeSync recovered **2 of 8** decodes the main path had lost; 0 at −22/−23 dB. **No false positives** in any test.
- Fixes applied: 6–21 filter with priority to high matches; 530 ms reserved inside `maxDecodeMs` for the retry (total time unchanged); main deadline cleared before `recover()`.
- Subset re-run at −20/−21 dB with fixes and production budget (500 ms) on a slow VM (~1.5 cores): true candidates now enter the queue and the retry starts, but one attempt costs 0.59–1.36 s on the VM, so `prime_added=0` by timeout; with a diagnostic 5 s budget the same −21 dB files give **2 recoveries** (t4, t7). Per-attempt cost must be re-measured on the station PC: if it exceeds ~500 ms, the budget must be raised.
- Limits: single synthetic signal, narrow band, small samples (8 trials/point), VM timings not representative. Next step: A/B on real crowded-band captures.

## 6. Code references

- `Detector/FtxSync.cpp` — `sync8_metric`, `ft8_v19_score`, `log_i0`
- `Detector/Ft8PrimeRetry.hpp` / `.inc` — candidate queue, budget, isolated process
- `Detector/FT8DecodeWorker.cpp` — activation conditions
- `Detector/FtxFt8Stage4.cpp` — rejected-candidate collection
