# PrimeSync vs Costas — Decodium

**Martino Merola IU8LMC · Decodium 4.0 Core Shannon · ramo `ft8-primesync-v19`**

## In una frase

Costas trova il segnale. PrimeSync riprova quelli che Costas aveva quasi trovato.

## Costas: la melodia di sincronismo FT8

In FT8 ogni trasmissione contiene tre blocchi di sincronismo, all'inizio, in mezzo e alla fine. Ogni blocco è una sequenza di 7 toni: **3, 1, 4, 0, 6, 5, 2**. È un array di Costas: spostata nel tempo o in frequenza, la sequenza non si allinea mai con se stessa, quindi il ricevitore la cerca nel waterfall e trova insieme tempo e frequenza esatti. Il punteggio classico somma le potenze dei tre blocchi.

## PrimeSync V19: il secondo tentativo

PrimeSync **non cambia la sequenza Costas**. È un secondo tentativo selettivo, attivo per impostazione predefinita nelle decodifiche FT8 complete idonee (profondità ≥ 4, senza pressione risorse). La variabile `DECODIUM_FT8_PRIMESYNC_V19` non è necessaria.

1. Durante la decodifica normale raccoglie i candidati scartati perché il CRC non torna, ma con **6–14 riscontri Costas**: segnali che c'erano quasi.
2. Li ordina per riscontri e punteggio e ne riprova al massimo **48**, entro un budget di circa **500 ms**, in un processo isolato.
3. Nel secondo tentativo il punteggio di sincronismo è **coerente**: invece di sommare solo le potenze, modella la deriva di fase tra i simboli e tra i tre blocchi Costas (ipotesi: fase allineata, pendenza comune, gruppi indipendenti; tre ampiezze possibili). Premia i candidati dove i tre blocchi raccontano la stessa storia di fase, anche con fading o frequenza che si muove.
4. Decodifica LDPC spinta (50 iterazioni, OSD) e aggiunge solo messaggi nuovi, senza duplicati.

## La differenza

| | Costas classico | PrimeSync V19 |
|---|---|---|
| Sequenza toni | 3-1-4-0-6-5-2 | la stessa |
| Ruolo | trovare tempo e frequenza | recuperare candidati scartati |
| Punteggio | somma delle potenze dei 3 blocchi | modello coerente di fase tra blocchi |
| Quando agisce | sempre, per tutti | automatico nelle decodifiche idonee, sui candidati quasi decodificati |
| Rischio | perdere segnali al limite | falsi positivi: da misurare A/B |

## Come si verifica

Prova A/B sugli stessi audio: PrimeSync spento vs acceso, contando decodifiche guadagnate, perse e false. Il guadagno atteso è sui segnali al limite, con deriva di fase o fading, non sui segnali forti.

---

# PrimeSync vs Costas — Decodium (English)

**Martino Merola IU8LMC · Decodium 4.0 Core Shannon · branch `ft8-primesync-v19`**

## In one sentence

Costas finds the signal. PrimeSync retries the ones Costas almost found.

## Costas: the FT8 sync melody

Every FT8 transmission carries three sync blocks, at the start, middle and end. Each block is a 7-tone sequence: **3, 1, 4, 0, 6, 5, 2**. It is a Costas array: shifted in time or frequency it never aligns with itself, so the receiver searches the waterfall for it and finds exact time and frequency together. The classic score sums the power of the three blocks.

## PrimeSync V19: the second attempt

PrimeSync **does not change the Costas sequence**. It is a selective second attempt, enabled by default for eligible full-slot FT8 decodes (depth ≥ 4, without resource pressure). `DECODIUM_FT8_PRIMESYNC_V19` is not required.

1. During normal decoding it collects candidates rejected because the CRC failed, but with **6–14 Costas matches**: signals that were almost there.
2. It ranks them by matches and score and retries at most **48**, within a budget of about **500 ms**, in an isolated process.
3. In the retry, the sync score is **coherent**: instead of only summing power, it models phase drift across symbols and across the three Costas blocks (hypotheses: aligned phase, common slope, independent groups; three possible amplitudes). It rewards candidates where the three blocks tell the same phase story, even under fading or frequency drift.
4. Stronger LDPC decoding (50 iterations, OSD), adding only new messages, no duplicates.

## The difference

| | Classic Costas | PrimeSync V19 |
|---|---|---|
| Tone sequence | 3-1-4-0-6-5-2 | the same |
| Role | find time and frequency | recover rejected candidates |
| Score | sum of the 3 blocks' power | coherent phase model across blocks |
| When it acts | always, for everyone | automatic on eligible decodes, for near-miss candidates |
| Risk | losing borderline signals | false positives: measure with A/B |

## How to verify

A/B test on the same audio: PrimeSync off vs on, counting gained, lost and false decodes. The expected gain is on borderline signals with phase drift or fading, not on strong signals.
