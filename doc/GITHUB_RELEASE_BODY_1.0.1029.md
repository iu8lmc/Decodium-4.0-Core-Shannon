# Decodium 4 FT2 1.0.1029

## English

### Logbook map statistics

- Improved the map database's grouped statistics for band, mode, continent and satellite by adding expression indexes that match the existing treatment of empty values.
- Reused the overall QSO statistics for an unfiltered view, avoiding a repeated aggregate over the logbook. Filtered statistics continue to use their selected criteria.
- Added optional phase-by-phase map database diagnostic timings to help identify slow coverage, roster, statistics and award queries.

### Packaging

- For this release, runner test suites were skipped as requested. Package generation and dependency checks remain enabled.

## Italiano

### Statistiche della mappa del log

- Migliorate le statistiche raggruppate del database della mappa per banda, modo, continente e satellite, aggiungendo indici coerenti con il trattamento dei valori vuoti.
- Riutilizzate le statistiche complessive dei QSO quando la vista non ha filtri, evitando una seconda aggregazione del log. Le statistiche filtrate continuano a usare i criteri selezionati.
- Aggiunte misure diagnostiche facoltative per le fasi delle interrogazioni della mappa, utili a individuare lentezze in copertura, elenco stazioni, statistiche e diplomi.

### Pacchetti

- Per questa release le suite di test sui runner sono state saltate su richiesta. La generazione dei pacchetti e i controlli delle dipendenze restano attivi.
