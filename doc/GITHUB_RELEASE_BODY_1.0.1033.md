# Decodium 4 FT2 1.0.1033

## English

This release improves performance and memory use across the logbook, map, waterfall and FT8 decoder.

- The QSO log now stores compact records and loads visible rows on demand. Searching, filtering, statistics, editing and selected ADIF exports retain their existing behaviour. Incremental cache updates reduce work when new contacts are logged, with safeguards for concurrent updates and changes of logbook.
- The map reuses its SQLite cache when the ADIF log is unchanged and avoids processing superseded requests. The importer checks for changes during reads and preserves valid cache data if a read fails.
- The spectrum and waterfall use less temporary memory and calculate the automatic display range more efficiently. Graphics buffers are allocated as needed and excess history memory is released when the display shrinks.
- FT8 coherent and iterative bit-metric calculations perform less repeated work. Independent buffers for parallel frequency sub-bands correct a concurrency issue, and their audio merge uses less temporary memory.
- FT4 subtraction avoids an unnecessary working buffer. Additional improvements reduce duplicate processing and improve audio initialisation and logbook synchronisation.
- Regression coverage has been expanded for ADIF parsing and normalisation, cache updates, log filtering, map handling, and decode mirror keys.

On an Apple M4, offline comparisons of 158 FT8 and FT4 recordings without an FT8 deadline produced identical decoded rows. A 40-slot FT8 replay also returned the same 483 rows in less processing time. Under tight deadlines and changing adaptive conditions, results can vary between runs and individual messages can differ. These tests do not guarantee identical decoding in all conditions or measure performance on older Intel computers.

## Italiano

Questa versione migliora prestazioni e consumo di memoria nel log, nella mappa, nel waterfall e nel decoder FT8.

- Il log QSO conserva record compatti e carica le righe visibili su richiesta. Ricerca, filtri, statistiche, modifica ed esportazione ADIF delle righe selezionate mantengono il comportamento previsto. Gli aggiornamenti incrementali della cache riducono il lavoro quando si registra un nuovo collegamento e gestiscono scritture concorrenti e cambi di log.
- La mappa riutilizza la cache SQLite quando il log ADIF non è cambiato ed evita di elaborare richieste già superate. L'importazione verifica le modifiche durante la lettura e conserva la cache valida in caso di errore.
- Spettro e waterfall impiegano meno memoria temporanea e calcolano più rapidamente la scala automatica. I buffer grafici vengono allocati quando servono e la memoria in eccesso dello storico viene rilasciata quando la vista si riduce.
- I calcoli delle metriche FT8 coerenti e iterative evitano lavoro ripetuto. Buffer indipendenti per le sottobande parallele correggono un problema di concorrenza e la fusione audio usa meno memoria temporanea.
- La sottrazione FT4 evita un buffer di lavoro superfluo. Ulteriori interventi riducono elaborazioni duplicate e migliorano inizializzazione audio e sincronizzazione del log.
- Sono stati ampliati i controlli su lettura e normalizzazione ADIF, aggiornamento della cache, filtri del log, mappa e chiavi delle decodifiche.

Su Apple M4, i confronti offline su 158 registrazioni FT8 e FT4 senza limite temporale FT8 hanno prodotto righe identiche. Anche una riproduzione FT8 di 40 slot ha restituito le stesse 483 righe con un tempo di elaborazione inferiore. Con scadenze strette e condizioni adattive variabili, i risultati possono cambiare tra esecuzioni e alcuni messaggi possono differire. Queste prove non garantiscono risultati identici in ogni situazione e non misurano le prestazioni sui vecchi computer Intel.
