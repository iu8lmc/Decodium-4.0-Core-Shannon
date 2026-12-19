## English

### FT8 weak-signal decoding

- Adds a blind coherent recovery pass for complete FT8 slots at decode depth 3 or higher, when sufficient processing time remains. Candidate validation and subtraction checks reduce stale or uncertain results.
- In a labelled synthetic corpus, the tested configuration recovered 1,702 of 2,064 messages versus 1,352 for the previous decoder, with no losses in that corpus. Results vary with signals, CPU load and decode settings; false decodes remain possible.
- Retains the FT2 decoder and timing changes from the fork's 1.0.1041 and includes the radio tools and reliability updates below from elisir80.


### SOTA and the DX Cluster

- Recognises SOTA summit references in DX Cluster spots, highlights them and offers a SOTA-only filter.
- Adds an optional SOTA map layer. Recent spots are matched with summit coordinates from the official SOTA database when the layer is enabled; stale spots and QRT announcements are removed. Lookups are rate-limited and respect offline mode. This is spot-based mapping, not automatic SOTA logbook credit.

### Experimental multi-signal CW

- Adds an optional, experimental receiver that displays multiple simultaneous CW signals in the CW window alongside the existing decoder. It is disabled by default and does not initiate contacts. Very weak signals may produce incorrect text.

### Packet and APRS reception

- Adds an optional Packet receive window with AX.25 UI frame validation, decoded messages and basic uncompressed APRS positions. Recent decoded positions can be shown on an optional map layer.
- Supports several AFSK, FSK/G3RUH and BPSK decoding paths. The current live audio tap runs at 12 kHz, so the faster 9600-baud paths are available to the decoder at higher sample rates but are not available through that live tap. Compressed APRS and transmission are not included.

### Logbook, callsigns and memory

- Adds “Select all filtered QSOs” to the logbook export menu, so a selection is no longer limited to the rows currently instantiated on screen. Both embedded and detached log windows are covered.
- Avoids an unnecessary CALL3 map copy when loading into an empty callsign cache, while retaining existing entries when the cache is already populated.
- Bounds TX-only growth in the Signal RX history, keeping recent transmissions and preserving RX rows.
- Corrects eQSL Authenticity Guaranteed imports, ignores the list terminator and invalidates cached callsign results after an import so changed membership can be reflected.

### TCI and PTT recovery

- Adds TCI reconnection after connection loss and tracks an outstanding PTT-off request across reconnects. A pending release is retried and a new PTT-on request is held until the outstanding release is confirmed. Actual radio behaviour depends on the TCI server and hardware.

### Tests and attribution

- Adds regression tests for SOTA spots, Packet/APRS frames, multi-signal CW, TCI recovery, eQSL imports, TX history and bulk log export, plus application-level synthetic audio checks. Adds external-vector tests for SSTV and WEFAX comparison; no new SSTV decoder is claimed in this release.
- Includes third-party source licences and attribution for the incorporated decoding components.

## Italiano

### Decodifica FT8 dei segnali deboli

- Aggiunge una ricerca coerente senza messaggio noto per gli slot FT8 completi, con profondita di decodifica almeno 3 e tempo di elaborazione sufficiente. Nuovi controlli sui candidati e sulla sottrazione limitano risultati incerti o non aggiornati.
- In un corpus sintetico etichettato, la configurazione provata ha recuperato 1.702 messaggi su 2.064, contro 1.352 del decoder precedente, senza perdite in quel corpus. I risultati dipendono dai segnali, dal carico del PC e dalle impostazioni; le false decodifiche restano possibili.
- Mantiene gli aggiornamenti FT2 e di temporizzazione della 1.0.1041 del fork e include le novita radio e di affidabilita di elisir80 descritte sotto.


### SOTA e DX Cluster

- Riconosce i riferimenti alle vette SOTA negli spot del DX Cluster, li evidenzia e offre un filtro dedicato.
- Aggiunge un livello SOTA opzionale alla mappa. Quando è attivo, gli spot recenti vengono associati alle coordinate del database SOTA ufficiale; spot scaduti e annunci QRT vengono rimossi. Le richieste sono limitate e rispettano la modalità offline. La mappa usa gli spot e non attribuisce automaticamente crediti SOTA al log.

### CW multisegnale sperimentale

- Aggiunge un ricevitore opzionale e sperimentale che mostra più segnali CW contemporanei nella finestra CW, accanto al decoder esistente. È disattivato inizialmente e non avvia collegamenti. Con segnali molto deboli può produrre testo errato.

### Ricezione Packet e APRS

- Aggiunge una finestra di ricezione Packet opzionale, con verifica dei frame AX.25 UI, messaggi decodificati e posizioni APRS non compresse. Le posizioni recenti possono essere mostrate su un livello opzionale della mappa.
- Supporta percorsi di decodifica AFSK, FSK/G3RUH e BPSK. Il flusso audio live attuale è a 12 kHz: i percorsi a 9600 baud sono disponibili al decoder con frequenze di campionamento superiori, ma non tramite tale flusso live. APRS compresso e trasmissione non sono inclusi.

### Log, nominativi e memoria

- Aggiunge «Seleziona tutti i QSO filtrati» al menu di esportazione del log, eliminando il limite legato alle righe effettivamente create sullo schermo. La funzione è disponibile nella finestra integrata e in quella separata.
- Evita una copia superflua della mappa CALL3 quando la cache dei nominativi è vuota, conservando le voci esistenti quando è già popolata.
- Limita la crescita dello storico Signal RX quando contiene prevalentemente righe TX, mantenendo le trasmissioni più recenti e le righe RX.
- Corregge l'importazione dello stato Authenticity Guaranteed di eQSL, ignora il terminatore della lista e invalida la cache dei nominativi dopo l'importazione per riflettere gli aggiornamenti.

### Recupero TCI e PTT

- Aggiunge la riconnessione TCI dopo una perdita di collegamento e conserva una richiesta PTT-off pendente attraverso la riconnessione. Il rilascio viene ritentato e un nuovo PTT-on resta sospeso fino alla conferma del rilascio precedente. Il comportamento effettivo dipende dal server TCI e dalla radio.

### Test e attribuzioni

- Aggiunge test di regressione per spot SOTA, frame Packet/APRS, CW multisegnale, recupero TCI, importazioni eQSL, storico TX ed esportazione multipla del log, oltre a prove nell'app con audio sintetico. Aggiunge test con vettori esterni per il confronto SSTV e WEFAX; questa release non introduce un nuovo decoder SSTV.
- Include licenze e attribuzioni dei componenti di decodifica di terze parti incorporati.
