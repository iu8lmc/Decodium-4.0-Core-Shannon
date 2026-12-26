## English

This release brings together the changes from 1.0.1046 through 1.0.1048.

### FT2 contact handling

- During an active FT2 contact with the same station, double-clicking a confirmed report such as `R-09 TU` selects TX4 (RR73 or RRR, according to settings) and records the received report.
- A `?`, malformed report or inactive contact is ignored, so an uncertain sign-off cannot restart the call. Automatic sequencing continues to reject uncertain sign-offs.
- If Quick QSO or disabled TX1 moves the reply to TX2, the manual transmit request follows the selected message.

### FT2-Link application and band operation

- Added separate FT2-Link dial presets for IARU Region 1 candidate frequencies: 1.845, 3.610, 5.3625, 7.083, 10.147, 14.120, 18.118, 21.160, 24.935, 28.310, 50.390, 70.225, 144.240 and 432.275 MHz, plus 1.2963, 2.396, 5.750, 10.200 and 24.075 GHz. The 10.147 MHz preset is restricted to W500/Narrow.
- These are dial-frequency candidates, not a live occupancy check or a guarantee of regulatory suitability. Check the current band plan and local rules before transmitting.
- Kept the FT2-Link band selection distinct when the embedded legacy decoder synchronises to its FT2 base mode. Band changes and state refreshes therefore retain the FT2-Link frequency preset.
- Refined the FT2-Link panel, tabs, band controls, pop-out and status display for ARM, CQ, automatic CQ, received stations, channel activity and transmit state.
- Adjusted listen-before-transmit activity thresholds so the normal receive noise floor does not keep a CQ slot marked busy. The outstanding radio transmit guard still prevents overlapping transmissions.
- Fixed a second panadapter throttle in the direct PCM path. FT2-Link now follows the configured 15/20/30 fps limit instead of applying an extra 66 ms floor to legacy PCM.
- Removed the FT2-Link password gate from the application, QML interface and CMake configuration. FT2-Link is permanently available without a password in all builds.

### FT2-Link W2300 and transfer modes

- Reworked the W2300 waveform and receiver around coherent four-carrier QPSK, improved synchronisation, and pilot-based frequency and phase tracking.
- Added punctured FAST transmission, protected headers, interleaving, FEC-64 and adaptive FAST, ROBUST, WEAK, DEEP and ULTRA rates, with dedicated audio, modem and stream handling.
- Added selective deeper searches with alternative Viterbi paths and integrity checks. Improved continuous-noise reception while preventing duplicate frame delivery.
- Improved acknowledgement protection to follow the received data rate and updated capability negotiation so compatible stations can fall back to W500. Both stations must use a compatible build for W2300.
- Deep Search is enabled and Low CPU is temporarily disabled during FT2-Link operation. The previous settings are restored when leaving the mode or closing the application normally.

### Offline research and verification

- Added an offline FT2-Link laboratory with adaptive-rate, burst, weak-signal, acquisition, synchronisation, FEC, audio-channel and throughput simulations. Python and native C++ probes, CSV measurements and protocol notes are included in the source.
- Added focused tests for acknowledgements, burst negotiation and delivery, adaptive rate selection, FAST and weak-stream acquisition, audio delivery and high-stream regressions.
- Synthetic audio and laboratory results make the tests reproducible; they do not establish over-the-air range, interference performance or interoperability. The additional research modem remains separate from the live application modem.

### Experimental digital voice

- Added FreeDV RADE V1 and V2 receive and manual hold-to-talk controls to the SSB window, including decoded-audio monitoring and status information.
- Integrated RADE and Opus into the application build and recorded the corresponding third-party notices. Receive stops when leaving SSB or closing its window; transmit stops when the window loses focus or radio routing changes.
- Added streaming loopback coverage. Radio interoperability and speech quality in real-world conditions remain to be verified.

### CW, RTTY, JTTY and interface

- Added configurable keyboard shortcuts for CW macros while preserving F1–F12 bindings when older macro settings are loaded.
- Improved Escape handling to stop the active CW, RTTY or JTTY transmitter through its own controller, and to clear queued typed CW text when stopping.
- Clarified station and weather telemetry settings and corrected the displayed drift unit in DecoSync.

### DecoSync and build fixes

- Let DecoSync feed trusted NTP samples held by the weak-sync display deadband into its drift estimator without changing the displayed/global offset.
- Calculate measurement uncertainty by source: HTTPS includes the one-second `Date` header quantisation uncertainty independently of response time.
- Fixed Windows CMake configuration when optional RADE tests are unavailable and corrected CW test fixtures for macOS builds.
- Fixed strict Linux compiler warnings across FT2-Link acknowledgement, burst, FEC, audio and modem sources. Patched RADE's Opus command and Windows shell invocation, and declared its archive output so Ninja can link the Windows release build.

## Italiano

Questa release raccoglie le modifiche dalla versione 1.0.1046 alla 1.0.1048.

### Gestione dei QSO FT2

- Durante un QSO FT2 attivo con lo stesso corrispondente, il doppio clic su un rapporto confermato come `R-09 TU` seleziona TX4 (RR73 o RRR, secondo le impostazioni) e registra il rapporto ricevuto.
- Un `?`, un rapporto malformato o un QSO inattivo vengono ignorati, così una chiusura incerta non rilancia la chiamata. La sequenza automatica continua a rifiutare le chiusure incerte.
- Se Quick QSO o TX1 disabilitato spostano la risposta su TX2, la richiesta manuale di trasmissione segue il messaggio selezionato.

### Applicazione FT2-Link e bande

- Aggiunti preset di sintonia FT2-Link separati, con frequenze candidate per la Regione 1 IARU: 1,845, 3,610, 5,3625, 7,083, 10,147, 14,120, 18,118, 21,160, 24,935, 28,310, 50,390, 70,225, 144,240 e 432,275 MHz, oltre a 1,2963, 2,396, 5,750, 10,200 e 24,075 GHz. Il preset a 10,147 MHz è limitato a W500/Narrow.
- Sono frequenze candidate di sintonia, non un controllo dell’occupazione in tempo reale né una garanzia di conformità normativa. Prima di trasmettere, verificare il piano di banda aggiornato e le regole locali.
- Mantenuta distinta la selezione di banda FT2-Link quando il decoder legacy integrato si sincronizza sul modo base FT2. I cambi banda e gli aggiornamenti di stato conservano quindi il preset FT2-Link.
- Aggiornati pannello, schede, controlli di banda, finestra separata e indicatori di stato per ARM, CQ, CQ automatico, stazioni ricevute, attività del canale e trasmissione.
- Regolate le soglie di ascolto prima della trasmissione, affinché il normale rumore di ricezione non mantenga lo slot CQ in stato occupato. La protezione della trasmissione radio in corso continua a impedire sovrapposizioni.
- Corretto un secondo throttle del panadapter nel percorso PCM diretto. FT2-Link ora rispetta il limite configurato di 15/20/30 fps senza il limite aggiuntivo di 66 ms applicato al PCM legacy.
- Rimosso il blocco password FT2-Link dall’applicazione, dall’interfaccia QML e dalla configurazione CMake. FT2-Link è sempre accessibile senza password in tutte le compilazioni.

### W2300 e modalità di trasferimento FT2-Link

- Rinnovati la forma d’onda W2300 e il ricevitore con QPSK coerente su quattro portanti, sincronizzazione migliorata e inseguimento di frequenza e fase mediante piloti.
- Aggiunti trasmissione FAST con puncturing, intestazioni protette, interleaving, FEC-64 e livelli adattivi FAST, ROBUST, WEAK, DEEP e ULTRA, con gestione dedicata di audio, modem e flussi.
- Aggiunte ricerche approfondite selettive con percorsi Viterbi alternativi e controlli d’integrità. Migliorata la ricezione con rumore continuo evitando la consegna di frame duplicati.
- Migliorata la protezione degli ACK in base al livello dei dati ricevuti e aggiornata la negoziazione delle capacità, con ripiego su W500 quando compatibile. Per usare W2300, entrambe le stazioni devono avere una versione compatibile.
- Durante l’uso di FT2-Link vengono attivati Deep Search e disattivata temporaneamente Low CPU. Le impostazioni precedenti vengono ripristinate al cambio di modo o alla chiusura regolare dell’applicazione.

### Ricerca offline e verifiche

- Aggiunto un laboratorio FT2-Link offline con simulazioni di velocità adattiva, burst, segnali deboli, acquisizione, sincronizzazione, FEC, canale audio e throughput. Nei sorgenti sono inclusi strumenti di prova Python e C++, misurazioni CSV e note sul protocollo.
- Aggiunti test mirati per ACK, negoziazione e consegna burst, scelta del rate adattivo, acquisizione FAST e weak-stream, trasporto audio e regressioni high-stream.
- L’audio sintetico e i risultati del laboratorio rendono riproducibili i test, ma non dimostrano portata via radio, prestazioni con interferenze o interoperabilità. Il modem di ricerca aggiuntivo resta separato dal modem usato nell’applicazione.

### Voce digitale sperimentale

- Aggiunti alla finestra SSB la ricezione FreeDV RADE V1 e V2 e i comandi manuali push-to-talk, con ascolto dell’audio decodificato e informazioni di stato.
- Integrati RADE e Opus nella compilazione e aggiunte le relative note sulle licenze di terze parti. La ricezione si interrompe all’uscita da SSB o alla chiusura della finestra; la trasmissione si ferma se la finestra perde il fuoco o cambia l’instradamento radio.
- Aggiunta copertura per loopback audio in streaming. Restano da verificare l’interoperabilità radio e la qualità della voce in condizioni reali.

### CW, RTTY, JTTY e interfaccia

- Aggiunte scorciatoie da tastiera configurabili per le macro CW, conservando i tasti F1–F12 quando si caricano impostazioni precedenti.
- Migliorato il tasto Esc per arrestare il trasmettitore CW, RTTY o JTTY tramite il rispettivo controller e svuotare il testo CW digitato in attesa.
- Chiarite le impostazioni della telemetria di stazione e meteo e corretta l’unità della deriva mostrata in DecoSync.

### DecoSync e correzioni di compilazione

- DecoSync usa i campioni NTP attendibili trattenuti dalla soglia di stabilità della visualizzazione per aggiornare la stima della deriva, senza modificare l’offset globale mostrato.
- L’incertezza della misura viene calcolata in base alla sorgente: HTTPS include l’incertezza di quantizzazione di un secondo dell’intestazione `Date`, indipendentemente dal tempo di risposta.
- Corretta la configurazione CMake di Windows quando i test RADE opzionali non sono disponibili e sistemati i fixture CW per le compilazioni macOS.
- Corretti gli avvisi del compilatore Linux trattati come errori nei componenti ACK, burst, FEC, audio e modem di FT2-Link. Sistemati il comando Opus di RADE, l’invocazione shell su Windows e l’archivio prodotto, così Ninja può collegare la release.
