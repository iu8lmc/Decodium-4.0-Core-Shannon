# Decodium 1.0.1050 — FT2-Link reliability, CW and usability fixes

## English (UK)

This release advances the elisir80 `main` line from 1.0.1048 through 1.0.1049 to 1.0.1050. It includes the 1.0.1049 PrimeSync V19 work and the changes listed below. The earlier FT2-Link, DecoSync, CW, FreeDV/RADE and cross-platform work already present in 1.0.1048 is retained.

### FT8 PrimeSync V19 carried forward from 1.0.1049

- PrimeSync V19 is enabled by default for eligible full-slot FT8 decodes, with depth 4 or greater when the decoder is not under resource pressure.
- The retry runs selected rejected candidates through an isolated decoder process and the existing FT8 FEC/CRC path. It does not replace the ordinary decoder or change the standard Costas sequence.
- The Windows Start Menu includes the standard Decodium entry and an explicit “Decodium PrimeSync V19” entry; both use the same default-on behaviour. The release also includes the PrimeSync V19 launch helper and technical research notes, including an experimental Riemann variant that remains opt-in.
- An A/B study of 63 public real-world FT8 audio slots reported no extra messages from the retry in 126 enabled runs. That study used an earlier retry configuration and therefore does not validate the candidate window or deadline reserve in this release. Validation of this exact configuration on real recordings and on air remains open.

### FT2-Link transmission and delivery

- Serialises adaptive data, ACK and handshake traffic more carefully. ACKs are queued immediately so that they reserve their channel turn instead of allowing a delayed callback to be overtaken by chat or another burst.
- Keeps the peer's turn reserved while a multi-block inbound burst is in progress, allows time for the peer's playback tail and receiver restart, and releases the reservation on completion or after a bounded timeout.
- Checks the bridge's live transmit/tune state before starting another queued burst, in addition to the playback deadline. This prevents a second request from overlapping audio that is still active.
- Reports completion only after the bridge has returned to receive, so the next queued burst cannot start during the previous transmission's finalisation.
- Removes stale queued ACK, HELLO_ACK and data items when a session closes and drains remaining work again after cleanup.
- Adds regression coverage for handshake/ACK ordering, channel reservations, bridge-busy deferral, multi-block receive and a two-adapter chat round trip through generated audio chunks. This is virtual-audio coverage, not an RF or third-party interoperability result.
- The 500/2300 Hz selector now controls which data bandwidths the station advertises. A 500 Hz selection cannot negotiate W2300. Beacon and CQ control waveforms remain narrow and centred at 1500 Hz.

### DecoSync clock discipline

- Treats a synchronised UDP NTP source as authoritative and ignores the coarse HTTPS Date fallback after NTP has locked.
- Applies the first trusted NTP sample and detected NTP phase steps by rebasing the estimator, rather than treating a clock correction as persistent oscillator drift.
- Uses monotonic elapsed time for Kalman prediction, avoiding wall-clock jumps in the drift interval.

### CW operation

- Stops CW audio whenever the CW transmit owner is active, even if the general transmit/tune UI flags have already changed. This closes an abort race in which Escape or remote abort could leave CW audio running.
- Adds CW decoding/keying support for quotation mark, ampersand, exclamation mark, semicolon, dollar sign and underscore; WinKeyer now passes dollar sign and underscore through.
- Makes Return in the CW QSO-call field run the same QSO logging action as the on-screen button and leaves an empty call unlogged.

### Windows and toolbar usability

- Restores the saved maximised state when the main window is opened from the system tray. The restore path captures the saved state before showing the window, avoiding a Windows state-change event that could otherwise reduce it to normal size.
- Adds a Hound quick toggle to the main toolbar. Its visibility and position are configurable through the existing UI button settings and toolbar ordering. With the SuperFox preference enabled, the active mode is shown as SuperHound (`S-Hound`). The toggle is disabled during transmit or tune.
- Changes Windows uninstall behaviour so settings, legacy registry values and QSO data are kept unless the user explicitly confirms deletion. Silent upgrades preserve them without prompting.

## Italiano

Questa release porta la linea `main` di elisir80 dalla 1.0.1048, attraverso la 1.0.1049, alla 1.0.1050. Include il lavoro PrimeSync V19 della 1.0.1049 e le modifiche elencate qui sotto. Restano incluse le modifiche a FT2-Link, DecoSync, CW, FreeDV/RADE e compilazione multipiattaforma già presenti nella 1.0.1048.

### PrimeSync V19 FT8 dalla 1.0.1049

- PrimeSync V19 è attivo per impostazione predefinita nelle decodifiche FT8 complete idonee, con profondità almeno 4 e quando il decoder non è sotto pressione di risorse.
- Il retry prova candidati scartati selezionati in un processo decoder isolato usando il percorso FT8 FEC/CRC già esistente. Non sostituisce il decoder normale e non modifica la sequenza Costas standard.
- Il menu Start di Windows contiene la voce standard Decodium e una voce esplicita “Decodium PrimeSync V19”; entrambe hanno lo stesso comportamento predefinito. Sono inclusi anche lo script di avvio PrimeSync V19 e le note tecniche di ricerca, compresa una variante Riemann sperimentale che resta disattivata per impostazione predefinita.
- Uno studio A/B su 63 slot audio FT8 pubblici e reali non ha rilevato messaggi aggiuntivi dal retry in 126 esecuzioni abilitate. Lo studio usava una configurazione precedente e quindi non convalida la finestra dei candidati né la riserva temporale di questa release. La verifica di questa configurazione esatta su registrazioni reali e via radio resta aperta.

### Trasmissione e consegna FT2-Link

- Gestisce con maggiore attenzione l'ordine tra dati adattivi, ACK e handshake. Gli ACK vengono messi subito in coda e prenotano il proprio turno, evitando che un callback ritardato venga superato da una chat o da un altro burst.
- Mantiene prenotato il turno del peer durante un burst in ingresso composto da più blocchi, concede tempo alla coda audio e al riavvio del ricevitore e rilascia la prenotazione al completamento o dopo un timeout limitato.
- Controlla lo stato TX/TUNE corrente del bridge prima di avviare un altro burst, oltre alla scadenza stimata della riproduzione. Questo evita sovrapposizioni mentre l'audio precedente è ancora attivo.
- Segnala il completamento solo dopo il ritorno del bridge in ricezione, così il burst successivo non parte durante la chiusura della trasmissione precedente.
- Alla chiusura di una sessione elimina dalla coda gli ACK, HELLO_ACK e dati obsoleti, quindi riprende lo svuotamento della coda.
- Aggiunge copertura di regressione per l'ordine handshake/ACK, le prenotazioni del canale, l'attesa mentre il bridge è occupato, la ricezione multi-blocco e un round trip chat tra due adapter attraverso audio generato. È una verifica con audio virtuale, non una prova RF né di interoperabilità con software terzi.
- Il selettore 500/2300 Hz ora determina quali larghezze dati vengono annunciate. Se si sceglie 500 Hz, la sessione non può negoziare W2300. Le forme d'onda di controllo beacon e CQ restano strette e centrate a 1500 Hz.

### Sincronizzazione dell'orologio DecoSync

- Considera autorevole la sorgente UDP NTP dopo la sincronizzazione e ignora la data HTTPS, meno precisa, quando NTP è già bloccato.
- Applica il primo campione NTP attendibile e i salti di fase rilevati reinizializzando la stima, invece di interpretarli come deriva persistente dell'oscillatore.
- Usa il tempo trascorso monotono per la previsione Kalman, così i salti dell'orologio civile non alterano l'intervallo di deriva.

### Uso CW

- Interrompe l'audio CW quando il proprietario della trasmissione CW è attivo, anche se gli indicatori generali TX/TUNE sono già cambiati. Corregge una condizione di gara in cui Escape o l'interruzione remota potevano lasciare l'audio CW in trasmissione.
- Aggiunge decodifica e manipolazione CW per virgolette, ampersand, punto esclamativo, punto e virgola, dollaro e underscore; WinKeyer ora inoltra anche dollaro e underscore.
- Fa eseguire a Invio nel campo nominativo CW la stessa azione di registrazione QSO del pulsante e non registra un nominativo vuoto.

### Usabilità Windows e toolbar

- Quando la finestra principale viene riaperta dall'icona nell'area di notifica, ripristina lo stato massimizzato salvato. Lo stato viene acquisito prima di mostrare la finestra, evitando un evento Windows che poteva ridurla alle dimensioni normali.
- Aggiunge alla toolbar principale un comando rapido Hound. Visibilità e posizione sono configurabili tramite le impostazioni esistenti dei pulsanti UI e dell'ordine toolbar. Se la preferenza SuperFox è attiva, la modalità viene mostrata come SuperHound (`S-Hound`). Il comando è disabilitato durante TX o tune.
- La disinstallazione Windows conserva impostazioni, valori legacy del registro e dati QSO, salvo conferma esplicita dell'utente. Gli aggiornamenti silenziosi li conservano senza mostrare richieste.
