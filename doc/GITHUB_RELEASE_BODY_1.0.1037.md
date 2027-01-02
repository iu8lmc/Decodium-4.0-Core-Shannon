# Decodium 4 FT2 1.0.1037

## English (UK)

Version 1.0.1037 carries the 1.0.1036 codebase forward with changes to FT8 transmission timing, audio and decode history, UI responsiveness, and spectrum/map rendering. The work focuses on avoiding repeated work and stale state while preserving the existing decode and transmit paths.

### FT8 transmit timing, preparation and PTT safety

- With a compatible Hamlib CAT PTT backend, an operator can double-click a received FT8 decode after a slot has begun and request transmission in that same slot. The late-start path aligns the generated audio to the current slot position; it does not replay the opening symbols. It validates the selected message, mode and remaining frame time, and rejects a request that cannot finish safely. Normal scheduled/automatic starts keep their ordinary timing policy, and a later valid slot remains available after a rejection.
- The selected macOS audio output can be opened silently in advance and reused for transmission. Preparation performs no PCM writes; the actual first write remains behind the final slot/deadline checks. Precomputation follows the current TX selection so an older delayed preparation cannot replace a newer message.
- Hamlib PTT and transmit-frequency requests carry an explicit validity window and remain serialised through the CAT worker. A worker-side watchdog releases PTT using the latest rig state if the planned slot end arrives while the UI is delayed. Stale or rejected TX requests are cancelled, the sequence is stopped cleanly, and the receive path stays available.
- Heavy legacy decoder/UI reconciliation and audio logging are moved away from the first audio write where possible. AutoCQ avoids rebuilding state when the regular reconciliation timer is already active. New timing logs separate UI delay, CAT queue/worker time, sound-device start and PTT transitions.

### Mode changes and QSO state

- Every application-mode change clears the previous QSO and sequence state: partner and caller queues, TX messages, custom CQ/TX6 text, manual hold, multi-answer state, automatic-CQ locks, deferred logging and late-TX requests. The destination mode starts with its own standard CQ, so a call selected in FT8 cannot leak into a later FT2/FT4 or other mode.
- FT2 streaming/ring state and multi-answer carry-over are reset with the mode. Confirmed legacy digital transmissions are recorded through the QSO history path.
- Rejected or out-of-window transmissions no longer leave a stale sequencer request or a misleading TX row behind.

### Lower UI overhead and more responsive controls

- AutoCQ and multi-answer/pile-up controls avoid unnecessary full state refreshes on button clicks. Profile setting writes are serialised on a worker thread, keeping disk-backed settings work off the UI event loop while preserving the selected profile and write order.
- Unchanged legacy decoder activity no longer triggers a complete decoder/UI setup on every TX or AutoCQ action. Receive-gain updates are applied without blocking the interface.
- Decode-row highlight colours are calculated once per row and reused by its cells. Low-CPU mode disables the short width animation used by the TX timing indicator.
- The two decode views continue to share one filtered model, avoiding a second asynchronous copy while keeping the views in sync.

### Bounded history and smaller audio copies

- Historical decode de-duplication now uses an exact session-local compact key set. Recent keys stay in small memory blocks; older keys are kept in an indexed temporary file. Copy-on-write snapshots remain safe for worker reads, failed archive writes retain the keys in memory, and lookups still compare the complete key rather than relying on a lossy fingerprint.
- Decode snapshot refreshes build membership keys only when the requested view needs them, avoid copying the cleared-key set for band-only refreshes, and avoid recomputing predicates that are not enabled.
- Direct streaming audio history is capped for visual consumers while producer signals continue to receive their full stream. The streaming limit is enabled only for the relevant keyboard/audio modes and SSTV workspace.
- The legacy shared audio buffer tracks the furthest written sample. Reset clears only the potentially stale tail instead of repeatedly zeroing the entire large buffer; writes from the legacy DSP and TCI paths update that extent under a buffer guard.
- JT65 snapshots are limited to the samples the decoder reads (52 seconds); JT4 retains its later search window (up to 60 seconds); narrow JT9 uses its FFT input window. JT65 can consume an owned audio vector without making another full copy, and repeated narrow-JT9 requests reuse immutable PCM/spectrum input. Wide JT9 keeps its existing full-window behaviour.
- DSP helper buffers rely on value-initialised complex samples instead of an additional redundant clear.

### Waterfall, scene graph and map work

- The waterfall advances only when a new legacy PCM block is available, avoiding repeated rows made from unchanged audio during a stall. GPU raw-row rendering no longer keeps redundant CPU backing images resident; CPU images are created when fallback rendering is needed.
- Spectrum scene-graph updates walk their child nodes sequentially instead of repeatedly rescanning from the root. The Mac GPU fallback/recovery and waterfall freshness paths have dedicated A/B labs.
- The local map atlas is loaded only when a map image is actually requested. The map database adds an index for case-normalised callsign/status queries.

### Regression and A/B coverage added or expanded

- C++ coverage: `test_compact_decode_key_set`, `test_direct_streaming_waterfall_ab`, `test_jt65_cabi_audio`, `test_jt9_narrow_audio_window`, `test_jt9_wide_audio_ab`, `test_legacy_shared_audio_reset`, and `test_legacyjt_audio_window_ab`. Existing coverage was extended for audio-sink TX gating, FT8 auto-TX gating, map layers, PTT transition policy, transceiver split state, and bridge decode-flow/UI-snapshot/legacy-augment harnesses.
- TX and control labs: operator late-slot FT8, CAT worker timing, sound-output silent preparation, AutoCQ timing, pile-up batching, ordered FT2 replay, and late FT8 PCM alignment.
- Memory/audio labs: compact-key pair and decode-snapshot copy benchmarks, legacy audio-tail/reset, direct streaming-history limits, JT65/JT9 narrow/wide windows, and SSTV streaming limits.
- Graphics/UI labs: QML decode-colour reactivity, waterfall freshness and stall recovery, panadapter Mac fallback and scene-graph nodes. Existing decode-flow, mirror-key, model-init, UI-schedule/snapshot, legacy-augment/delta/dialog-sync, TX-precompute, audio-sink tap and mode-cleanup A/B labs were updated. The pile-up “before” fixtures and FT2 ordered-replay lab notes are included for repeatable comparisons.

These are software changes and test harnesses; this release description does not claim new on-air validation with a physical radio. The 1.0.1036 tray, periodic update notices and DX news remain included.

## Italiano

La versione 1.0.1037 porta avanti il codebase della 1.0.1036 con modifiche alla temporizzazione TX FT8, alla gestione di audio e storico dei decode, alla reattività dell'interfaccia e al rendering di spettro e mappa. Il lavoro riduce le operazioni ripetute e gli stati obsoleti, mantenendo i percorsi esistenti di decodifica e trasmissione.

### Temporizzazione TX FT8, preparazione e sicurezza PTT

- Con un backend PTT CAT Hamlib compatibile, un doppio clic su un decode FT8 ricevuto può richiedere la trasmissione nello slot già iniziato. Il percorso di avvio tardivo allinea l'audio alla posizione corrente nello slot e non ripete i simboli iniziali. Verifica messaggio selezionato, modo e tempo residuo del frame; rifiuta la richiesta se non può concludersi in sicurezza. Gli avvii automatici e programmati conservano la loro normale politica temporale e, dopo un rifiuto, resta disponibile lo slot valido successivo.
- L'uscita audio macOS selezionata può essere aperta in silenzio in anticipo e riutilizzata per la trasmissione. La preparazione non scrive campioni PCM; la prima scrittura effettiva resta subordinata ai controlli finali di slot e scadenza. La precomputazione segue la selezione TX corrente, così una preparazione ritardata precedente non può sostituire un messaggio più recente.
- Le richieste Hamlib di PTT e frequenza TX hanno una finestra di validità esplicita e restano serializzate nel worker CAT. Un watchdog sul worker rilascia il PTT usando lo stato radio più recente se la fine dello slot arriva mentre l'interfaccia è in ritardo. Le richieste TX obsolete o rifiutate vengono annullate, il sequenziatore viene fermato e la ricezione resta disponibile.
- Quando possibile, la sincronizzazione pesante del decoder legacy/UI e la diagnostica dell'audio vengono spostate fuori dal percorso della prima scrittura audio. AutoCQ evita di ricostruire lo stato se il timer periodico di sincronizzazione è già attivo. I nuovi log temporali distinguono ritardo dell'interfaccia, coda/worker CAT, avvio del dispositivo audio e transizioni PTT.

### Cambio modo e stato QSO

- Ogni cambio di modo applicativo azzera lo stato del QSO e della sequenza precedenti: partner e coda dei chiamanti, messaggi TX, testo CQ/TX6 personalizzato, hold manuale, multi-answer, blocchi AutoCQ, registrazione differita e richieste TX tardive. Il modo di destinazione riparte dal proprio CQ standard, quindi un nominativo selezionato in FT8 non può riapparire in FT2/FT4 o in un altro modo.
- Lo stato di streaming/ring FT2 e i dati carry-over del multi-answer vengono azzerati al cambio modo. Le trasmissioni digitali legacy confermate vengono registrate nello storico QSO.
- Le trasmissioni rifiutate o fuori finestra non lasciano più una richiesta obsoleta nel sequenziatore né una riga TX fuorviante.

### Minore lavoro per l'interfaccia e controlli più reattivi

- AutoCQ e i controlli multi-answer/pile-up evitano aggiornamenti completi dello stato non necessari al clic. Le scritture delle impostazioni dei profili sono serializzate in un worker: il lavoro su disco non blocca il ciclo eventi dell'interfaccia e restano rispettati profilo selezionato e ordine delle scritture.
- Un'attività del decoder legacy invariata non provoca più la ricostruzione completa di decoder e interfaccia ad ogni comando TX o AutoCQ. Gli aggiornamenti del guadagno RX non bloccano l'interfaccia.
- I colori di evidenziazione delle righe di decode vengono calcolati una volta per riga e riutilizzati nelle celle. In modalità Low CPU viene disattivata la breve animazione della larghezza dell'indicatore di temporizzazione TX.
- Le due viste dei decode continuano a condividere un solo modello filtrato, evitando una seconda copia asincrona e mantenendo allineate le viste.

### Storici limitati e copie audio ridotte

- La deduplicazione dello storico usa ora un insieme di chiavi compatto ed esatto, limitato alla sessione. Le chiavi recenti restano in piccoli blocchi RAM; quelle più vecchie vengono conservate in un file temporaneo indicizzato. Gli snapshot copy-on-write restano sicuri per i worker; se la scrittura dell'archivio fallisce, le chiavi restano in memoria. La ricerca confronta sempre la chiave completa e non si basa su un'impronta con perdita.
- Gli aggiornamenti degli snapshot dei decode costruiscono le chiavi di appartenenza solo quando servono alla vista richiesta, evitano di copiare l'insieme delle chiavi cancellate negli aggiornamenti della sola banda e non ricalcolano predicati disattivati.
- Lo storico audio delle sorgenti streaming dirette è limitato per i consumatori grafici, mentre i segnali inviati ai produttori continuano a ricevere lo stream completo. Il limite viene attivato solo nei modi audio/tastiera interessati e nell'area di lavoro SSTV.
- Il buffer audio legacy condiviso registra fino a quale campione è stato scritto. Il reset azzera solo la coda che può contenere dati obsoleti, invece di azzerare ripetutamente tutto il grande buffer; i percorsi DSP legacy e TCI aggiornano tale estensione sotto protezione del buffer.
- Gli snapshot JT65 sono limitati ai campioni letti dal decoder (52 secondi); JT4 conserva la finestra di ricerca più tardiva (fino a 60 secondi); JT9 narrow usa la propria finestra FFT. JT65 può usare un vettore audio già posseduto senza un'altra copia completa; le richieste JT9 narrow ripetute riutilizzano gli input PCM/spettro immutabili. JT9 wide mantiene il comportamento e la finestra completa esistenti.
- Gli helper DSP usano campioni complessi già inizializzati a zero, eliminando un azzeramento ridondante.

### Waterfall, scena grafica e mappa

- Il waterfall avanza solo quando è disponibile un nuovo blocco PCM legacy, evitando righe ripetute create dallo stesso audio durante un blocco. Il rendering GPU delle righe raw non mantiene in memoria immagini CPU di supporto ridondanti; le immagini CPU vengono create quando serve il fallback.
- Gli aggiornamenti della scena grafica dello spettro visitano i nodi figli in sequenza invece di ripartire ogni volta dalla radice. I percorsi di fallback/recupero GPU su Mac e di freschezza del waterfall hanno laboratori A/B dedicati.
- L'atlante mappa locale viene caricato solo quando una vista richiede davvero l'immagine. Il database della mappa aggiunge un indice per le query di nominativo normalizzato e stato.

### Copertura di regressione e A/B aggiunta o ampliata

- Test C++: `test_compact_decode_key_set`, `test_direct_streaming_waterfall_ab`, `test_jt65_cabi_audio`, `test_jt9_narrow_audio_window`, `test_jt9_wide_audio_ab`, `test_legacy_shared_audio_reset` e `test_legacyjt_audio_window_ab`. Sono state ampliate le verifiche di gate audio TX, gate Auto-TX FT8, layer mappa, policy di transizione PTT, stato split del ricetrasmettitore e gli harness bridge di flusso decode/snapshot UI/augment legacy.
- Laboratori TX e controlli: FT8 tardivo su richiesta operatore, tempi del worker CAT, preparazione silenziosa dell'uscita audio, tempi AutoCQ, batching pile-up, replay ordinato FT2 e allineamento PCM tardivo FT8.
- Laboratori memoria/audio: benchmark coppie chiavi compatte e copie snapshot decode, coda/reset audio legacy, limiti dello storico streaming diretto, finestre JT65/JT9 narrow/wide e limiti streaming SSTV.
- Laboratori grafica/UI: reattività colori QML, freschezza e recupero dopo blocco del waterfall, fallback Mac del panadapter e nodi della scena grafica. Sono stati aggiornati anche i laboratori A/B di flusso decode, chiavi mirror, inizializzazione modello, pianificazione/snapshot UI, augment/delta/dialog legacy, precomputazione TX, tap audio, simulazione workspace SSTV e pulizia al cambio modo. Sono inclusi i fixture pile-up “before” e le note del laboratorio replay ordinato FT2 per confronti ripetibili.

Queste sono modifiche software e harness di test; questa descrizione non dichiara una nuova verifica in aria con una radio fisica. Restano incluse le funzioni della 1.0.1036 per tray, notifiche periodiche di aggiornamento e notizie DX.
