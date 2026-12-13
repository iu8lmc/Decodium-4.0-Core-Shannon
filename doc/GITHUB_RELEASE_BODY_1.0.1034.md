## English

This release improves CAT transmit timing and recovery when using a network rig-control connection.

- Rejects PTT requests that have expired while frequency changes or CAT operations were pending, helping to prevent late transmissions.
- Waits for transmit confirmation before starting audio and cancels audio when confirmation fails.
- Tracks the return to receive and blocks a new transmit request while release remains unconfirmed.
- Adds a separate local rig-control monitor for PTT feedback, and improves handling of rejected requests and recovery after delayed responses.
- Improves transmit audio startup and timing, including handling of the available audio window.
- Adds regression coverage for PTT transitions, split-frequency operations and network PTT monitoring.

The complementary shared-CAT changes in DecoDXLog are maintained separately. Physical radio timing depends on the radio and its USB connection.

## Italiano

Questa versione migliora i tempi di trasmissione CAT e il recupero degli errori con un collegamento di controllo radio di rete.

- Rifiuta le richieste PTT scadute mentre erano in corso cambi di frequenza o operazioni CAT, contribuendo a prevenire trasmissioni tardive.
- Attende la conferma della trasmissione prima di avviare l'audio e annulla l'audio se la conferma manca.
- Controlla il ritorno in ricezione e blocca una nuova richiesta di trasmissione finché il rilascio non è confermato.
- Introduce un monitor locale separato per lo stato PTT e migliora la gestione delle richieste rifiutate e delle risposte tardive.
- Migliora l'avvio e la temporizzazione dell'audio di trasmissione, tenendo conto della finestra audio disponibile.
- Aggiunge test di regressione per le transizioni PTT, le operazioni split e il monitoraggio PTT di rete.

Le modifiche complementari al CAT condiviso di DecoDXLog sono gestite separatamente. La temporizzazione sulla radio dipende dal ricetrasmettitore e dal collegamento USB.
