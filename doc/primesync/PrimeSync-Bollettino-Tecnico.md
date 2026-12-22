# Bollettino tecnico — PrimeSync V19 in Decodium

**Martino Merola IU8LMC · Decodium 4.0 Core Shannon · ramo `ft8-primesync-v19` · 22 dicembre 2026**

> Costas trova il segnale. PrimeSync riprova quelli che Costas aveva quasi trovato.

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

PrimeSync **non modifica la sequenza Costas** né il percorso di decodifica normale. È opt-in (`DECODIUM_FT8_PRIMESYNC_V19=1`), attivo solo in FT8 con profondità $\ge 4$ e fuori dalle modalità speciali.

1. **Raccolta.** Durante la decodifica normale vengono raccolti i candidati scartati per CRC errato con numero di riscontri Costas $m$ nella finestra

$$
6 \le m \le 14 .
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
| Candidati | tutti | solo scartati CRC con $6 \le m \le 14$ |
| Attivazione | sempre | opt-in, FT8, profondità $\ge 4$ |
| Costo | — | ≤ 48 tentativi, ≤ ~500 ms, processo isolato |
| Rischio | perdere segnali al limite | falsi positivi (da misurare) |

## 5. Verifica

Prova A/B sugli stessi audio, unica differenza PrimeSync on/off: decodifiche guadagnate, perse e false, per SNR e con/senza deriva di fase. Il guadagno atteso è sui segnali al limite con deriva/fading, non sui segnali forti. Risultati A/B: in corso (22 dicembre 2026), saranno aggiunti a questo bollettino.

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

PrimeSync **does not change the Costas sequence** or the normal decode path. It is opt-in (`DECODIUM_FT8_PRIMESYNC_V19=1`), FT8 only, depth $\ge 4$, outside special modes.

1. **Collection.** During normal decoding, candidates rejected for bad CRC with Costas match count $m$ in the window $6 \le m \le 14$ are collected.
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
| Candidates | all | CRC-rejected only, $6 \le m \le 14$ |
| Activation | always | opt-in, FT8, depth $\ge 4$ |
| Cost | — | ≤ 48 attempts, ≤ ~500 ms, isolated process |
| Risk | losing borderline signals | false positives (to be measured) |

## 5. Verification

A/B test on identical audio, PrimeSync on/off as the only difference: gained, lost and false decodes, by SNR and with/without phase drift. Expected gain is on borderline signals with drift/fading, not on strong signals. A/B results: in progress (22 December 2026), to be appended to this bulletin.

## 6. Code references

- `Detector/FtxSync.cpp` — `sync8_metric`, `ft8_v19_score`, `log_i0`
- `Detector/Ft8PrimeRetry.hpp` / `.inc` — candidate queue, budget, isolated process
- `Detector/FT8DecodeWorker.cpp` — activation conditions
- `Detector/FtxFt8Stage4.cpp` — rejected-candidate collection
