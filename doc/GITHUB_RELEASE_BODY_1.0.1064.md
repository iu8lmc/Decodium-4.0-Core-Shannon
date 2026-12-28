# Decodium 4.0 — 1.0.1064

## English (UK)

### Prime controls beside the band selector

- Moves the **PrimeSync** and **Prime Advanced** toggles into the band-selector row, immediately after the last enabled, selectable band.
- Keeps the toggles in the same horizontally scrollable row as the bands. When the enabled band list is wider than the available space, users can scroll through the bands and reach the Prime controls at the end of the row.
- Keeps the compact button dimensions and existing checked-state colours and tooltips.
- Shows these controls only when the band selector is present and the active mode is FT8, FT4 or FT2.
- Removes the previous duplicate controls from the radio-control area. The embedded and detached TX panels both receive the Prime status object, so the controls continue to reflect and update the same application state.

### Verification

- `git diff --check` completed successfully.
- `qmllint` completed without syntax errors; it reports QML warnings.
- No RF or radio-hardware behaviour was changed or tested as part of this layout update.

## Italiano

### Comandi Prime accanto al selettore delle bande

- Sposta gli interruttori **PrimeSync** e **Prime Advanced** nella riga del selettore bande, subito dopo l’ultima banda abilitata e selezionabile.
- Mantiene gli interruttori nella stessa riga a scorrimento orizzontale delle bande. Se l’elenco delle bande abilitate supera lo spazio disponibile, è possibile scorrere la riga fino ai comandi Prime in fondo.
- Conserva le dimensioni compatte dei pulsanti, i colori dello stato attivo e i tooltip esistenti.
- Mostra questi comandi solo quando il selettore bande è presente e il modo attivo è FT8, FT4 o FT2.
- Rimuove i precedenti comandi duplicati dall’area dei controlli radio. Sia il pannello TX integrato sia quello separato ricevono l’oggetto di stato Prime, così i pulsanti continuano a leggere e aggiornare lo stesso stato dell’applicazione.

### Verifiche

- `git diff --check` completato correttamente.
- `qmllint` completato senza errori di sintassi; segnala alcuni avvisi QML.
- Questo aggiornamento dell’interfaccia non modifica né verifica il comportamento RF o della radio.
