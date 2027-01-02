# Decodium 4.0 — 1.0.1054

## English (UK)

### Changes since 1.0.1052

- **Live FT8 PrimeSync:** added the PrimeSync on/off control and live recovery reporting. Individual recovered decodes are written to daily UTC JSONL files with their message, audio frequency, SNR, DT and quality. A recovery is a decoder result and does not by itself confirm a QSO.
- **Safer PrimeSync retries:** a retry is now planned from the complete decode request. It requires a full, fresh FT8 capture and sufficient depth; the OSD follow-up may collect candidates, while a second subpass, CPU-pressure-limited request, contest/again decode, SuperFox request or delayed audio cannot. The 530 ms reservation is made only when the retry can run. Retry candidates retain the Costas-match count from their original decode attempt.
- **SuperFox receive fallback:** when the QPC SuperFox decoder cannot lock or returns no lines, the same Hound cycle continues through the normal FT8 decoder instead of being discarded.
- **Repeated receive-audio diagnosis on macOS:** added a non-disruptive warning for a legacy FT8 input that keeps replaying the same broadband audio block. It tolerates callback boundaries, small gain changes and dither, and rejects silence, steady tones, CW-like periodic audio and clipped carriers. It reports once per incident and never restarts capture; detection is inactive during transmit/tune, remote or TCI capture, and shutdown.
- **CW workspace on smaller displays:** the CW window now sizes to the available screen, scrolls its controls when needed and keeps Stop reachable. Decoder switches and VFO controls wrap onto separate rows at narrow widths; transcript headings elide cleanly and the traffic panes retain usable minimum space.
- **Integrated CW waterfall layout:** the waterfall reports the actual height of its wrapping controls so the integrated CW view reserves enough room. An inactive waterfall loader no longer leaves a blank layout row.
- **macOS release runner resilience:** Homebrew update and install commands now have explicit time bounds and retry handling, so a stalled dependency step cannot occupy a runner indefinitely. The Sequoia Apple Silicon build keeps its macOS 15 deployment target while using the current macOS 26 Apple Silicon runner image.

### Regression coverage

Added focused coverage for PrimeSync eligibility, repeated-PCM detection, CW small-window scrolling/Stop access and integrated waterfall spacing. No general test-runner workflow was started locally for this release; the requested platform release workflows provide their own packaging gates.

## Italiano

### Modifiche dalla 1.0.1052

- **PrimeSync FT8 in tempo reale:** aggiunti il controllo per attivare/disattivare PrimeSync e la registrazione dei recuperi live. I decode recuperati vengono salvati in file JSONL giornalieri UTC con messaggio, frequenza audio, SNR, DT e qualità. Un recupero è un risultato del decoder e non conferma da solo un QSO.
- **Retry PrimeSync più sicuri:** la pianificazione considera l’intera richiesta di decodifica. Il retry richiede una cattura FT8 completa e recente e profondità sufficiente; il passaggio OSD può raccogliere candidati, mentre un secondo subpass, una richiesta limitata dalla pressione CPU, contest/again, SuperFox o audio ritardato vengono esclusi. La riserva di 530 ms viene applicata solo quando il retry può partire. I candidati conservano il numero di match Costas del tentativo di decodifica originale.
- **Fallback di ricezione SuperFox:** se il decoder QPC SuperFox non aggancia il segnale o non restituisce righe, lo stesso ciclo Hound prosegue con il normale decoder FT8 invece di essere scartato.
- **Diagnostica audio ripetuto su macOS:** aggiunto un avviso non invasivo quando un ingresso FT8 legacy riproduce continuamente lo stesso blocco audio a banda larga. Il controllo gestisce confini diversi tra callback, piccole variazioni di guadagno e dithering, ed esclude silenzio, toni stabili, audio periodico simile al CW e portanti saturate. Segnala una volta per evento e non riavvia mai la cattura; resta inattivo durante TX/TUNE, cattura remota o TCI e chiusura dell’app.
- **Workspace CW su schermi piccoli:** la finestra CW si adatta allo spazio disponibile, rende scorrevoli i controlli quando necessario e mantiene raggiungibile Stop. A larghezza ridotta gli interruttori del decoder e i controlli VFO passano su righe separate; le intestazioni dei transcript vengono abbreviate e i pannelli traffico mantengono uno spazio minimo utilizzabile.
- **Layout waterfall integrato nel CW:** il waterfall comunica l’altezza effettiva dei controlli che vanno a capo, così la vista CW integrata riserva spazio sufficiente. Un loader inattivo non lascia più una riga vuota nel layout.
- **Maggiore resilienza dei runner macOS:** i comandi Homebrew di aggiornamento e installazione hanno limiti di durata e gestione dei retry, così un passaggio dipendenze bloccato non occupa il runner senza fine. La build Apple Silicon per Sequoia mantiene il target minimo macOS 15, ma usa l’immagine Apple Silicon macOS 26 corrente.

### Copertura di regressione

Aggiunta copertura mirata per i criteri PrimeSync, il rilevamento PCM ripetuto, lo scorrimento/Stop nella finestra CW compatta e gli spazi del waterfall integrato. Per questa release non è stato avviato localmente un workflow generale di test; i workflow di packaging richiesti eseguono i rispettivi controlli di rilascio.
