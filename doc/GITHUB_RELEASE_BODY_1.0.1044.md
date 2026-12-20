## English

### FT2 sequencing and asynchronous mode

- Rechecks the selected station, TX step and message before delayed transmissions. A failed audio playback clears the pending reply.
- Keeps the partner slot aligned when a signal arrives slightly early. A change of station clears the previous timing reference.
- With adaptive TX gates enabled, FT2 can check for same-slot collisions earlier during the initial exchange with a strong station.
- Manual hold no longer consumes the duplicate window. Low-confidence AP recovery alone cannot restart a suspended FT2 contact.

The FT2 period remains 3.75 seconds. Local tests covered sequencing, asynchronous audio buffering and simulated contacts. On-air gains have not been measured.

## Italiano

### Sequencer FT2 e modo asincrono

- Prima di una trasmissione differita il programma ricontrolla nominativo, fase e messaggio. Un errore audio annulla la risposta in attesa.
- Un segnale in leggero anticipo mantiene lo slot corretto. Al cambio di stazione si azzera il riferimento temporale precedente.
- Con i controlli TX adattivi attivi, FT2 può rilevare prima le collisioni durante lo scambio iniziale con una stazione forte.
- La pausa manuale lascia disponibile la risposta successiva. Una decodifica AP a bassa affidabilità da sola non riavvia un QSO FT2 sospeso.

Il periodo FT2 resta di 3,75 secondi. I test locali hanno coperto sequencer, buffer audio asincrono e QSO simulati. I benefici in aria restano da misurare.
