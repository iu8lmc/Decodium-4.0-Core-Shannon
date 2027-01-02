## English (UK)

### CW operating improvements

- Adds a temporary **Hold** control for the automatically detected CW decoder tone. The RX marker turns yellow at the held tone and returns to cyan when automatic selection resumes. The hold is released on a band change and does not retune the radio or change transmission settings.
- Adds straight-key operation with mouse or Ctrl+Space for supported serial DTR/RTS keyers and WinKeyer, including automatic release and safeguards when the window loses focus.
- Improves the CW error signal, queued typing and transmit controls, including presentation of transmitted progress and macro behaviour.
- Improves serial keyer, WinKeyer and sidetone handling, alongside multi-signal CW decoding and the CW window layout.

### Decoding and callsigns

- Makes the Full Spectrum decode count cumulative for each received UTC sequence across decoder passes. Duplicate decodes, TX messages and period separators are excluded. Both docked and detached views use the same count.
- Corrects sequence handling around midnight and distinguishes adjacent fractional FT2 and FT4 periods.
- Accepts valid callsigns with US state suffixes and preserves the correct base callsign for DXCC lookup and sequencing.

### Verification

Focused automated tests cover the CW controls and decoder, serial keyers, Full Spectrum counting, callsign handling and UI behaviour. FT8 replay tests exercised late passes and docked and detached counts. CW Hold was tested using synthetic signals. Radio hardware and on-air operation were not verified in these tests.

## Italiano

### Miglioramenti operativi CW

- Aggiunge **Hold** per bloccare temporaneamente il tono CW rilevato automaticamente. Il marcatore RX diventa giallo sul tono bloccato e torna azzurro quando riprende la selezione automatica. Il blocco viene rilasciato al cambio banda e non modifica la frequenza della radio o la trasmissione.
- Aggiunge il tasto telegrafico manuale con mouse o Ctrl+Spazio per manipolatori seriali DTR/RTS e WinKeyer supportati, con rilascio automatico e protezioni quando la finestra perde il fuoco.
- Migliora il segnale di errore CW, la digitazione in coda e i comandi di trasmissione, compresa la visualizzazione dell'avanzamento del testo trasmesso e il comportamento delle macro.
- Migliora la gestione del manipolatore seriale, WinKeyer e sidetone, la decodifica CW multisegnale e la disposizione della finestra CW.

### Decodifica e nominativi

- Rende cumulativo il conteggio Full Spectrum per ogni sequenza UTC ricevuta attraverso le diverse passate del decoder. Sono esclusi duplicati, messaggi TX e separatori. Le viste integrate e separate usano lo stesso conteggio.
- Corregge la gestione delle sequenze attorno alla mezzanotte e distingue i periodi frazionari consecutivi FT2 e FT4.
- Accetta i nominativi validi con suffissi degli stati USA e mantiene il nominativo base corretto per la ricerca DXCC e il sequenziamento.

### Verifiche

I test automatici mirati coprono comandi e decoder CW, manipolatori seriali, conteggio Full Spectrum, nominativi e interfaccia. I replay FT8 hanno verificato passate tardive e conteggi nelle finestre integrate e separate. Hold CW è stato provato con segnali sintetici. Le prove non hanno verificato radio fisiche o operazioni in aria.
