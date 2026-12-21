## English

### Build and research updates

- Fixed Windows configuration when optional RADE tests are unavailable and corrected CW test fixtures for macOS builds.
- Added an offline FT2-Link research laboratory with adaptive-rate, weak-signal and throughput simulations, including reproducible results. This experimental modem is not integrated into the live application.

### FT2-Link

- Reworked the W2300 waveform and receiver with coherent four-carrier QPSK, improved synchronisation and pilot-based frequency and phase tracking.
- Added punctured FAST transmission, protected headers, interleaving and adaptive FAST, ROBUST, WEAK, DEEP and ULTRA rates.
- Added a selective deeper search with alternative Viterbi paths and integrity checks, and improved reception in continuous background noise without delivering duplicate frames.
- Improved acknowledgement protection to follow the received data rate and updated capability negotiation so compatible stations can fall back to W500. The new W2300 waveform requires both stations to be updated.
- Deep Search is enabled and Low CPU is temporarily disabled during FT2-Link operation. The previous settings are restored when leaving the mode or closing the application normally.
- Added reproducible sensitivity measurements, test coverage and updated protocol documentation. Results from synthetic audio do not establish over-the-air performance.

### Experimental digital voice

- Added FreeDV RADE V1 and V2 receive and manual hold-to-talk controls to the SSB window, including monitoring of decoded audio and status information.
- Integrated the RADE modem and Opus into the application build, with the corresponding third-party notices. Receive stops when leaving SSB or closing its window, and transmission stops when the window loses focus or radio routing changes.
- Added streaming loopback tests. Radio interoperability and speech quality in real-world conditions remain to be verified.

### CW and interface

- Added configurable keyboard shortcuts for CW macros and preserved existing F1–F12 bindings when loading older macro settings.
- Improved Escape handling to stop the active CW, RTTY or JTTY transmitter through its own controller, and clear queued typed CW text when stopping.
- Clarified station and weather telemetry settings and corrected the displayed drift unit in DecoSync.

## Italiano

### Compilazione e ricerca

- Corretta la configurazione Windows quando i test opzionali RADE non sono disponibili e sistemati i dati di prova CW per le compilazioni macOS.
- Aggiunto un laboratorio offline FT2-Link con simulazioni riproducibili di velocità adattiva, segnali deboli e trasferimento dati. Questo modem sperimentale non è integrato nell’applicazione.

### FT2-Link

- Rinnovata la forma d’onda W2300 e la ricezione con QPSK coerente su quattro portanti, sincronizzazione migliorata e inseguimento di frequenza e fase mediante piloti.
- Aggiunti la trasmissione FAST con puncturing, intestazioni protette, interleaving e i livelli adattivi FAST, ROBUST, WEAK, DEEP e ULTRA.
- Aggiunta una ricerca approfondita selettiva con percorsi Viterbi alternativi e controlli di integrità, e migliorata la ricezione con rumore continuo evitando la consegna di frame duplicati.
- Migliorata la protezione degli ACK in base al livello dei dati ricevuti e aggiornata la negoziazione delle capacità, con ripiego su W500 quando supportato. La nuova forma d’onda W2300 richiede l’aggiornamento di entrambe le stazioni.
- Durante l’uso di FT2-Link vengono attivati Deep Search e disattivata temporaneamente Low CPU. Le impostazioni precedenti vengono ripristinate al cambio di modo o alla chiusura regolare dell’applicazione.
- Aggiunti misurazioni di sensibilità riproducibili, test e documentazione del protocollo. Le simulazioni audio non stabiliscono le prestazioni via radio.

### Voce digitale sperimentale

- Aggiunti alla finestra SSB la ricezione FreeDV RADE V1 e V2 e il comando manuale da tenere premuto per trasmettere, con ascolto dell’audio decodificato e informazioni di stato.
- Integrati nella compilazione il modem RADE e Opus, con le relative note sulle licenze. La ricezione si interrompe all’uscita da SSB o alla chiusura della finestra. La trasmissione si ferma se la finestra perde il fuoco o cambia l’instradamento radio.
- Aggiunti test di loopback in streaming. Restano da verificare l’interoperabilità radio e la qualità della voce in condizioni reali.

### CW e interfaccia

- Aggiunte scorciatoie da tastiera configurabili per le macro CW, conservando i tasti F1–F12 nel caricamento delle impostazioni precedenti.
- Migliorato il tasto Esc per arrestare il trasmettitore CW, RTTY o JTTY tramite il rispettivo controller e svuotare il testo CW in attesa.
- Chiarite le impostazioni della telemetria di stazione e meteo e corretta l’unità della deriva mostrata in DecoSync.
