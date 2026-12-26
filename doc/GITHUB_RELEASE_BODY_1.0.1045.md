## English

### Build and packaging fixes

- The FT2 asynchronous ring regression test now explicitly requires C++17. This fixes full builds with compilers that otherwise select C++11 and reject its namespace and compile-time assertions. The change concerns the test target and does not change the radio decoder or sequencer.
- Two UTC slot-time conversions use the current Qt time-zone API rather than a deprecated overload. The calculations continue to use UTC; the change allows tests compiled with warnings treated as errors to build with current Qt versions.
- The 1.0.1044 release notes were expanded in both languages to document the FT2 sequencing and asynchronous transmission changes in detail.

### Release consistency and verification

- The 1.0.1045 tag includes these fixes, so the automatically generated source archives and the platform packages are built from the same revision. The original signed 1.0.1044 tag is preserved.
- Local verification covered the full macOS build and the FT2 asynchronous ring, QSO sequencer and recent decode index tests. These checks do not replace on-air testing.

## Italiano

### Correzioni di compilazione e pacchettizzazione

- Il test di regressione del buffer circolare FT2 asincrono richiede ora esplicitamente C++17. Questo corregge le build complete con compilatori che altrimenti selezionano C++11 e rifiutano il namespace e le verifiche a tempo di compilazione. La modifica riguarda il target di test e non cambia il decoder radio né il sequencer.
- Due conversioni dell'orario di slot UTC usano l'API Qt attuale per i fusi orari invece di un overload deprecato. I calcoli continuano a usare UTC; la modifica consente di compilare con le versioni Qt recenti i test che trattano gli avvisi come errori.
- Le note della release 1.0.1044 sono state ampliate in entrambe le lingue per documentare in dettaglio le modifiche al sequencer FT2 e alla trasmissione asincrona.

### Coerenza della release e verifiche

- Il tag 1.0.1045 include queste correzioni: gli archivi sorgente generati automaticamente e i pacchetti delle varie piattaforme sono quindi costruiti dalla stessa revisione. Il tag originale firmato 1.0.1044 è preservato.
- Le verifiche locali hanno coperto la build completa macOS e i test del buffer asincrono FT2, del sequencer QSO e dell'indice delle decodifiche recenti. Questi controlli non sostituiscono le prove in aria.
