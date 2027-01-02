## English

### FT8 decoding
- Corrected an ambiguous 12-bit callsign hash which could attribute another station's sign-off to the local station. Improved handling of cached and predictive decodes, historical hash resolution and duplicate results.
- Added regression coverage for colliding callsigns, the FT8 decoder worker and directed-message handling.

### Responsiveness and mode changes
- Reduced repeated work during mode transitions, batching transmission notifications and avoiding duplicate audio and frequency resets.
- Improved handling of transmission scheduling, automatic CQ, CAT state, QSO fields and transmit message updates.
- Refined decode list clearing, filtering, legacy state synchronisation and WAV decode handling.
- Split map and propagation notifications across UI turns to reduce pauses while preserving updates. Improved waterfall and panadapter update handling and the controls for detached panels.
- Updated UI controls and supporting diagnostics, with additional tests and A/B harnesses for mode changes, decode views, transmission guards and map updates.

### Build infrastructure
- Migrated the Windows release environment to MSYS2 UCRT64.

## Italiano

### Decodifica FT8
- Corretta l'attribuzione alla stazione locale di una chiusura appartenente a un'altra stazione in presenza di collisioni dell'hash a 12 bit. Migliorata la gestione delle decodifiche predittive e memorizzate, della risoluzione tramite storico e dei duplicati.
- Aggiunti test di regressione per nominativi con hash coincidenti, worker FT8 e messaggi diretti.

### Reattività e cambio modo
- Ridotto il lavoro ripetuto durante i cambi di modo, raggruppando le notifiche della trasmissione ed evitando ripristini duplicati di audio e frequenza.
- Migliorata la gestione della programmazione TX, di Auto CQ, dello stato CAT, dei dati QSO e dei messaggi da trasmettere.
- Rivista la pulizia e il filtraggio delle liste di decodifica, la sincronizzazione con il backend e la gestione dei file WAV.
- Distribuiti gli aggiornamenti della mappa e della propagazione su più cicli dell'interfaccia per ridurre le pause. Migliorati gli aggiornamenti del waterfall e del panadapter e i controlli dei pannelli separati.
- Aggiornati controlli grafici e diagnostica, con ulteriori test e strumenti A/B per cambi di modo, liste, protezioni TX e mappa.

### Compilazione
- Migrato l'ambiente di rilascio Windows a MSYS2 UCRT64.
