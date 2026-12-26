# Decodium 1.0.1051 — mode workspaces and movable controls

## English (UK)

This release adds an optional integrated workspace layout for the CW, RTTY, JTTY and SSTV operating screens, and improves the placement and keyboard control of several frequently used controls.

### Integrated mode workspaces

- CW, RTTY, JTTY and SSTV workspaces now have a mode and layout selector. Operators can choose an integrated workspace layout or keep the existing separate-window layout; the choice is saved in Decodium settings.
- The integrated layout provides a mode-specific waterfall above the workspace controls. Selecting FT8, FT4 or FT2 returns to the main digital-mode screen; selecting CW, RTTY, JTTY or SSTV opens that mode's workspace.
- Workspace sizing adapts to the available desktop area. Switching or closing a workspace restores the main window as appropriate, while the mode waterfall is loaded only while its integrated workspace is visible.
- The CW, JTTY, RTTY and SSTV workspaces share the same header and layout control. Waterfall frequency selection continues to update the radio transmit frequency.
- The CW, RTTY and JTTY screens now share a reusable workspace header component. The accompanying CW layout mock-up is included as PNG and SVG source material.

### Movable header controls

- Filter Bypass, PSK Reporter, font scaling and DX Cluster can each be moved with a dedicated drag handle, independently of the surrounding toolbar layout.
- On release, controls snap to an 8-pixel grid and search for the nearest free position to avoid overlapping another movable control or the World Clock. Their positions are saved and restored, and are clamped back inside the main window when its size changes.

### Hound and transmit controls

- The Hound quick toggle has moved from the top toolbar to the lower TX toolbar and is labelled for FT8 operation. It can be shown or hidden in the TX-panel button settings.
- Hound can be enabled from the quick toggle while FT8 is selected. If it is already active when the operator changes mode, the control remains available to turn it off. When SuperFox is enabled, the active state is identified as SuperHound.
- The advanced Hound setting is disabled outside FT8 unless Hound is already active, so an existing state can still be cleared. TX and tune activity disable the quick toggle.

### Escape handling and CW Morse output

- Escape is handled once at application scope to avoid competing window shortcuts. It is routed to the active transmit owner for CW, RTTY, JTTY, FT2-Link or the main bridge, and retains the full-screen exit behaviour after the stop request.
- The CW window no longer registers a second Escape shortcut of its own.
- The Morse audio encoder now emits the supported punctuation codes for question mark, comma, full stop, equals, plus, hyphen, at sign, colon, brackets, quotation mark, apostrophe, ampersand, exclamation mark, semicolon, dollar sign and underscore.

### Release packages

- Windows x64 installer (`.exe`).
- macOS Apple Silicon DMGs for macOS 15 Sequoia and macOS 26 Tahoe.
- macOS Intel DMGs for macOS Ventura, Sonoma and Sequoia.
- Linux x86_64 and aarch64 AppImages, each with a SHA-256 file; macOS DMGs also have SHA-256 files.
- GitHub's source-code ZIP and tar archives for the release tag.

## Italiano

Questa release aggiunge una visualizzazione integrata opzionale per i workspace CW, RTTY, JTTY e SSTV e migliora il posizionamento e il controllo da tastiera di diversi comandi usati di frequente.

### Workspace di modo integrati

- I workspace CW, RTTY, JTTY e SSTV ora includono un selettore di modo e di visualizzazione. Si può scegliere il workspace integrato oppure mantenere le finestre separate già esistenti; la scelta viene salvata nelle impostazioni di Decodium.
- La visualizzazione integrata presenta il waterfall del modo sopra i relativi comandi. Selezionando FT8, FT4 o FT2 si torna alla schermata principale dei modi digitali; selezionando CW, RTTY, JTTY o SSTV si apre il workspace corrispondente.
- Le dimensioni del workspace si adattano allo spazio desktop disponibile. Quando si cambia o si chiude un workspace, la finestra principale viene ripristinata quando necessario; il waterfall del modo viene caricato solo mentre il workspace integrato è visibile.
- I workspace CW, JTTY, RTTY e SSTV usano la stessa intestazione e lo stesso comando di visualizzazione. La selezione di frequenza nel waterfall continua ad aggiornare la frequenza TX della radio.
- Gli schermi CW, RTTY e JTTY condividono ora un componente riutilizzabile per l'intestazione del workspace. Il materiale sorgente include anche il mock-up del layout CW in formato PNG e SVG.

### Comandi mobili nell'intestazione

- Bypass filtri, PSK Reporter, dimensione dei caratteri e DX Cluster si possono spostare individualmente tramite una maniglia dedicata, senza dipendere dalla disposizione della toolbar.
- Al rilascio, i comandi si agganciano a una griglia da 8 pixel e cercano la posizione libera più vicina per evitare sovrapposizioni con gli altri comandi mobili o con l'orologio mondiale. Le posizioni vengono salvate e ripristinate; se cambia la dimensione della finestra principale, i comandi vengono mantenuti al suo interno.

### Hound e comandi di trasmissione

- Il comando rapido Hound è stato spostato dalla toolbar superiore a quella TX inferiore ed è indicato per l'uso in FT8. Può essere mostrato o nascosto dalle impostazioni dei pulsanti del pannello TX.
- Il comando rapido consente di attivare Hound con FT8 selezionato. Se Hound è già attivo quando si cambia modo, il comando resta disponibile per disattivarlo. Con SuperFox abilitato, lo stato attivo viene indicato come SuperHound.
- L'impostazione Hound avanzata è disabilitata fuori da FT8, a meno che Hound non sia già attivo: in quel caso resta possibile disattivarlo. Il comando rapido è disabilitato durante TX e tune.

### Gestione di Esc e trasmissione Morse CW

- Esc viene gestito una sola volta a livello applicazione, evitando scorciatoie concorrenti tra finestre. Il tasto viene indirizzato al proprietario TX attivo per CW, RTTY, JTTY, FT2-Link o al bridge principale e mantiene il comportamento di uscita dallo schermo intero dopo la richiesta di stop.
- La finestra CW non registra più una seconda scorciatoia Esc.
- L'encoder audio Morse CW ora genera i codici supportati per punto interrogativo, virgola, punto, uguale, più, trattino, chiocciola, due punti, parentesi, virgolette, apostrofo, &, punto esclamativo, punto e virgola, dollaro e underscore.

### Pacchetti della release

- Installer Windows x64 (`.exe`).
- DMG per macOS Apple Silicon compatibili con macOS 15 Sequoia e macOS 26 Tahoe.
- DMG per Mac Intel compatibili con macOS Ventura, Sonoma e Sequoia.
- AppImage Linux x86_64 e aarch64, ciascuna con file SHA-256; anche i DMG macOS includono i rispettivi file SHA-256.
- Archivi ZIP e tar del codice sorgente generati da GitHub per il tag della release.
