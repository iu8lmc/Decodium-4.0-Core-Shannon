## English (UK)

### Changes since 1.0.1051

- **FT8 Hound and exchange flow:** added the Hound exchange state and connected it to decode identification, exchange sequencing, special-operation handling and transmit preparation/completion. Updated the main window and transmit panel controls for the integrated workflow.
- **FT8 decoding and transmission:** refined FT8 stage-4 decode handling, message-token rules, waveform generation and sequencing so the exchange can be dispatched and completed consistently. Added focused regression coverage for Hound exchange, decode identity, QSO sequencing and TX dispatch.
- **Receive-audio diagnostics:** added live RX input diagnostics for inactive sources, missing sample callbacks, present-but-near-silent audio, and clipping/overdrive. The panel suggests checks for device selection, permissions, radio/TCI routing and input gain. Quiet bands and idle virtual inputs are treated as potentially normal; silence does not trigger a capture restart. Checks pause during TX/TUNE. Italian translations are included.
- **Interface integration:** refreshed FT8 workspace/header and TX controls to expose the updated workflow and audio-health information.

### Validation

The local `decodium_app` target built successfully. The local `decodium_app` target built successfully. GitHub Actions is generating the requested platform packages.

## Italiano

### Modifiche dalla 1.0.1051

- **Hound FT8 e flusso di scambio:** aggiunto lo stato dello scambio Hound e collegato a identificazione dei decode, sequenziamento, operazioni speciali e preparazione/completamento della trasmissione. Aggiornati i controlli della finestra principale e del pannello TX per il flusso integrato.
- **Decodifica e trasmissione FT8:** rifiniti la gestione dello stage 4, le regole dei token, la generazione della forma d’onda e il sequenziamento, per rendere coerente l’invio e il completamento dello scambio. Aggiunti test di regressione mirati per Hound, identità dei decode, sequenziamento QSO e dispatch TX.
- **Diagnostica audio in ricezione:** aggiunta una diagnostica RX in tempo reale per sorgente inattiva, callback dei campioni assenti, audio presente ma quasi muto e clipping/sovrapilotaggio. Il pannello suggerisce controlli su dispositivo, permessi, instradamento radio/TCI e guadagno d’ingresso. Una banda silenziosa o un ingresso virtuale inattivo possono essere normali; il silenzio non riavvia la cattura. I controlli si sospendono durante TX/TUNE. Incluse le traduzioni italiane.
- **Integrazione dell’interfaccia:** aggiornati intestazione/workspace FT8 e controlli TX per esporre il flusso aggiornato e lo stato audio RX.

### Verifica

Il target locale `decodium_app` è stato compilato correttamente. Il target locale `decodium_app` è stato compilato correttamente. GitHub Actions sta generando i pacchetti richiesti per le piattaforme.
