# Decodium 4.0 1.0.1057

## English

### FT8 PrimeSync

- Added a session monitor accessible from the main menu or with Ctrl+Shift+P. It shows recovered messages with the original slot time, audio frequency, SNR, DT and quality. Collection continues while the monitor is closed.
- Corrected the monitor layout so recovered rows remain visible.
- Improved eligibility of live deep decoding and candidate selection. An isolated helper continues processing after the ordinary deadline, with late results shown in their original slot without triggering automatic sequencing or transmission.
- Added a bounded two-slot search for repeated messages. The monitor marks combined results with `2×`. Candidate matching checks frequency, timing, session, band and independent evidence in both transmissions. Combined results are display-only and do not initiate a QSO.
- Added vectorised synchronisation across independent candidates with NEON, SSE2, AVX and AVX2 selection and a generic fallback. A/B and regression coverage checks ordinary and combined results. Actual recovery depends on signal conditions and delayed results can arrive after the slot.

### CW

- Display recognised callsigns on the waterfall at their observed audio frequency. Labels expire after two minutes and are cleared on mode or frequency changes and decoder reset. Clicking a label selects the receive frequency and callsign without transmitting.
- Give configured CW macro shortcuts priority over conflicting text-field shortcuts and avoid a conflict with the main log shortcut.
- Route Escape to the CW Stop action when the CW window is active, including clearing queued typed text. The application-wide stop remains available outside that window.
- Added missing punctuation to the multi-channel CW decoder and verified the software keyer, main decoder and WinKeyer input mappings for `&`, `!`, `;`, `$`, `_`, quotation marks and apostrophes. The sequence for `&` is also the WAIT prosign.

### FT2-Link

- Improve listen-before-transmit handling for isolated audio peaks, use the current clock for the SNIFF countdown and display the reason when CQ is waiting for a busy channel.

### Other changes

- Updated macOS release runner compatibility and added PrimeSync benchmark documentation and regression tests. CW hardware behaviour, real HF reception and Intel AVX/AVX2 execution require further validation on the respective systems.

## Italiano

### FT8 PrimeSync

- Aggiunto un monitor di sessione accessibile dal menu principale o con Ctrl+Maiusc+P. Mostra i messaggi recuperati con l'ora dello slot originale, la frequenza audio, SNR, DT e qualità. La raccolta prosegue anche con la finestra chiusa.
- Corretta la disposizione del monitor per mantenere visibili le righe recuperate.
- Migliorati l'accesso alla ricerca approfondita live e la selezione dei candidati. Un processo isolato prosegue oltre la scadenza ordinaria e mostra i risultati tardivi nello slot originale senza avviare sequenza o trasmissione automatica.
- Aggiunta una ricerca limitata su due slot per messaggi ripetuti. Il monitor contrassegna i risultati combinati con `2×`. L'abbinamento controlla frequenza, tempo, sessione, banda ed evidenza indipendente nelle due trasmissioni. I risultati combinati sono solo visualizzati e non avviano un QSO.
- Aggiunta la sincronizzazione vettoriale di candidati indipendenti con selezione NEON, SSE2, AVX e AVX2 e percorso generico. Le prove A/B e di regressione controllano i risultati ordinari e combinati. I recuperi dipendono dalle condizioni del segnale e quelli tardivi possono arrivare dopo lo slot.

### CW

- Visualizzazione dei nominativi riconosciuti sul waterfall alla frequenza audio rilevata. Le etichette scadono dopo due minuti e vengono cancellate al cambio di modo o frequenza e all'azzeramento del decoder. Un clic seleziona frequenza di ricezione e nominativo senza trasmettere.
- Priorità alle scorciatoie configurate per le macro CW rispetto ai comandi in conflitto dei campi di testo e correzione del conflitto con la scorciatoia del log.
- Escape richiama Stop quando la finestra CW è attiva e cancella il testo in attesa. Il comando generale rimane disponibile fuori dalla finestra.
- Aggiunta la punteggiatura mancante al decoder CW multicanale e verificate le mappature del manipolatore software, del decoder principale e dell'input WinKeyer per `&`, `!`, `;`, `$`, `_`, virgolette e apostrofo. La sequenza di `&` è usata anche dal prosign WAIT.

### FT2-Link

- Migliorata la gestione dei picchi audio isolati prima della trasmissione. Il conto SNIFF usa l'orologio corrente e mostra il motivo dell'attesa quando il canale è occupato.

### Altre modifiche

- Aggiornata la compatibilità dei runner macOS e aggiunti documentazione dei benchmark PrimeSync e test di regressione. Il comportamento con hardware CW, la ricezione HF reale e l'esecuzione AVX/AVX2 Intel richiedono ulteriori verifiche sui rispettivi sistemi.
