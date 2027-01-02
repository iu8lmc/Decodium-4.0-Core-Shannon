# Decodium 4 FT2 1.0.1067

## English (United Kingdom)

This release improves CAT setup and recovery, FT8 decoding and reporting, CW operation, and cross-platform packaging.

### CAT and radio control

- Introduces automatic serial-speed selection for supported Yaesu, Kenwood and Icom protocols, using bounded read-only requests and validating replies. Remembers the last verified speed per profile, radio and port. Other radios use their Hamlib model defaults.
- Preserves explicit serial settings, warns about speeds outside the model's Hamlib range, displays the effective framing and flow control, and offers a reset to model defaults. Existing saved manual settings are retained.
- Keeps the selected radio and the model displayed in the interface in sync. Ambiguous USB identifiers suggest a port without guessing the model. Normalises port names and keeps selected ports visible.
- Prevents RTS/CTS flow control and RTS PTT from sharing the same CAT line, respects intentional PTT and modem-line settings, and reports serial-line configuration failures. Custom Hamlib serial overrides are honoured.
- Improves Icom CI-V startup tolerance with a bounded additional read retry, restores configured timeouts after opening, and preserves normal PTT and write timing.
- Corrects cancellation, stale connection updates and reconnection handling. Supports cancelling automatic speed detection from the settings and rig-control panels.
- In CW, suspends digital-mode split emulation and automatic TX frequency offsets, leaving hardware split and VFO control to the operator. Restores the selected digital split configuration when returning to digital modes. Includes corresponding CAT4OM, TCI and other backend handling.

### FT8 decoding and reporting

- Accepts valid four-letter CQ modifiers, including YOTA, TRAP and CQDX, throughout message identification and filtering.
- Improves SNR estimation in the presence of adjacent signals, with safeguards for weak signals, fading, interference and narrow receiver filters.
- Extends recovery of strongly negative DT candidates using additional synchronisation checks, reducing unnecessary attempts on noise.
- Improves decoded callsign and message handling and related filtering and selection paths.

### CW and display

- Adds a Hold tone control for locking the CW decoder to a stable detected tone, with an accessible indication and a return to automatic tracking.
- Stabilises the automatic CW tone marker across changing spectrum bins and silence. Updates waterfall markers and clears the receive and transmit text together when requested.
- Refines CW CAT behaviour and preserves explicit tuning requests while cancelling queued split operations.

### Distribution and updates

- Provides one macOS DMG per architecture. Apple Silicon builds target macOS 15 and later. Intel builds target macOS 13 and later. The updater chooses a compatible package and continues to recognise older OS-labelled releases.
- Updates macOS packaging, dependency handling and DMG launch checks. Provides Windows x64, Linux x86_64 and Linux aarch64 builds alongside the source code.
- Adds and extends regression coverage for CAT, PTT, CW, FT8, updater selection, waterfall and sequencing.

CAT speed detection and recovery have been exercised with simulated radios and serial ports. Radio-specific behaviour and USB control-line electrical behaviour should still be verified with the actual equipment. Manual serial settings remain available.

---

## Italiano

Questa versione migliora la configurazione e il recupero della CAT, la decodifica e la stima SNR in FT8, l'operatività CW e la distribuzione sulle diverse piattaforme.

### CAT e controllo radio

- Introduce la selezione automatica della velocità seriale per i protocolli Yaesu, Kenwood e Icom supportati, con richieste di sola lettura limitate e risposte verificate. Memorizza l'ultima velocità convalidata per profilo, radio e porta. Le altre radio usano i valori predefiniti Hamlib del modello.
- Conserva le impostazioni seriali esplicite, avvisa se la velocità è fuori dall'intervallo Hamlib, mostra i parametri effettivi e permette di ripristinare quelli del modello. Le impostazioni manuali già salvate vengono mantenute.
- Mantiene allineati il modello selezionato e quello mostrato. Un'identificazione USB ambigua propone la porta senza indovinare la radio. Normalizza i nomi delle porte e mantiene visibili quelle selezionate.
- Impedisce l'uso contemporaneo di RTS per handshake RTS/CTS e PTT sulla stessa porta CAT, rispetta le impostazioni intenzionali di PTT e linee modem e segnala gli errori di configurazione. Rispetta gli override seriali Hamlib personalizzati.
- Migliora la tolleranza iniziale alle risposte CI-V mancanti delle radio Icom con un tentativo di lettura aggiuntivo limitato e ripristina i timeout configurati dopo l'apertura, mantenendo invariati i tempi di PTT e scrittura ordinari.
- Corregge l'annullamento, gli aggiornamenti tardivi dello stato e la riconnessione. La ricerca della velocità può essere annullata dalle impostazioni e dal pannello di controllo radio.
- In CW sospende l'emulazione split e gli spostamenti automatici della frequenza TX dei modi digitali, lasciando all'operatore lo split hardware e i VFO. Ripristina la configurazione scelta tornando ai modi digitali. Include la gestione dei backend CAT4OM, TCI e degli altri backend interessati.

### Decodifica e rapporti FT8

- Accetta i modificatori CQ validi di quattro lettere, inclusi YOTA, TRAP e CQDX, nell'identificazione e nei filtri dei messaggi.
- Migliora la stima SNR in presenza di segnali adiacenti, con protezioni per segnali deboli, fading, interferenze e filtri di ricezione stretti.
- Estende il recupero dei candidati con DT fortemente negativo mediante ulteriori controlli di sincronizzazione, limitando i tentativi sul rumore.
- Migliora il trattamento dei nominativi e dei messaggi decodificati e i relativi percorsi di filtro e selezione.

### CW e visualizzazione

- Aggiunge il controllo Hold tone per bloccare il decodificatore CW su un tono stabile rilevato, con indicazione accessibile e ritorno al tracciamento automatico.
- Stabilizza il marcatore automatico del tono CW durante le variazioni dello spettro e il silenzio. Aggiorna i marcatori del waterfall e cancella insieme i testi RX e TX quando richiesto.
- Affina il comportamento CAT in CW e conserva le richieste esplicite di sintonia mentre annulla le operazioni split in coda.

### Distribuzione e aggiornamenti

- Un solo DMG macOS per architettura. La versione Apple Silicon richiede macOS 15 o successivo, quella Intel macOS 13 o successivo. L'aggiornamento automatico seleziona un pacchetto compatibile e riconosce le release precedenti con il nome del sistema operativo nel file.
- Aggiorna la creazione dei pacchetti macOS, la gestione delle dipendenze e i controlli di avvio dal DMG. Sono disponibili build Windows x64, Linux x86_64 e Linux aarch64 insieme al codice sorgente.
- Estende i test di regressione per CAT, PTT, CW, FT8, selezione degli aggiornamenti, waterfall e sequenziamento.

La ricerca della velocità CAT e il recupero sono stati verificati con radio e porte seriali simulate. Il comportamento specifico della radio e quello elettrico delle linee USB restano da verificare sull'hardware effettivo. La configurazione seriale manuale resta disponibile.
