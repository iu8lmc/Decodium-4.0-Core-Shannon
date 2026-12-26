## English

### FT8 reception during a QSO

- Retains the fast FT8 decoding pass for timely transmission decisions and allows a bounded deep decoding pass over the preceding receive period while transmitting. This improves visibility of weak third-party stations when DEEP is enabled.
- Preserves the preceding receive audio when transmission starts before the normal period transition. Additional results remain associated with their original receive slot and do not advance the QSO or trigger automatic replies.
- Prevents late list-only results from triggering alerts, clock calibration, PSK Reporter or UDP replay. Duplicate uncertain AP results are suppressed when a matching clean result is already present.
- Enables this feature by default when no preference has been saved, while respecting an existing explicit opt-out. CPU pressure, thread availability and time-budget safeguards remain in place. The settings tooltip has been updated in all supported languages.

### Windows window closing

- Closing the main window now shuts down Decodium completely, even when an existing profile has close-to-tray enabled. The minimise button and individual detached windows retain their usual behaviour.

### Tests

- Added regression coverage for receive-slot boundaries, time and workload guards, list-only result routing and Windows close behaviour, plus a repeatable synthetic FT8 comparison tool.

## Italiano

### Ricezione FT8 durante un QSO

- Mantiene la decodifica rapida per decidere tempestivamente la trasmissione e consente una decodifica approfondita, entro un limite di tempo, dello slot di ricezione precedente durante la TX. Con DEEP attivo migliora la visibilità delle stazioni deboli di terzi.
- Conserva l'audio ricevuto quando la trasmissione inizia prima del normale cambio di periodo. I risultati aggiuntivi rimangono associati allo slot originale e non fanno avanzare il QSO né attivano risposte automatiche.
- Impedisce ai risultati tardivi destinati alla lista di attivare avvisi, calibrazione dell'orologio o reinvii a PSK Reporter e UDP. Elimina i duplicati AP incerti quando esiste già una decodifica pulita corrispondente.
- Abilita la funzione per impostazione predefinita se non è stata salvata una preferenza, rispettando le disattivazioni esplicite esistenti. Restano attive le protezioni per carico CPU, disponibilità dei thread e tempo. La descrizione nelle impostazioni è stata aggiornata in tutte le lingue supportate.

### Chiusura della finestra su Windows

- La chiusura della finestra principale termina completamente Decodium anche se un profilo esistente prevede la chiusura nella tray. Il pulsante di riduzione e le singole finestre separate mantengono il comportamento abituale.

### Test

- Aggiunti test di regressione per i confini dello slot RX, i limiti di tempo e carico, la gestione dei risultati destinati alla lista e la chiusura su Windows, oltre a uno strumento ripetibile di confronto FT8 con segnali sintetici.
