# Decodium 4.0 — 1.0.1065

## British English

### FT8 decoder
- Enabled parallel preparation of eligible FT8 candidates by default on Windows, macOS and Linux. The worker pool reuses threads and shares the long FFT while retaining per-thread inverse transforms and scratch space.
- Preserved ordered decoding, cancellation and refresh after successful signal subtraction. The pool respects the requested CPU budget, the interface reserve and a maximum of four threads, including builds without OpenMP. Set `DECODIUM_FT8_PARALLEL_CANDIDATES=0` before launch to disable it.
- Added pool concurrency and cancellation coverage. Mac Apple Silicon comparisons on two recordings produced identical results with the optimisation enabled and disabled. Native Windows and Linux runtime performance remains to be verified.

### Waterfall and spectrum
- Moved the collapsed waterfall controls into the panel header in the main window, detached window and DX-Pedition, as well as CW, JTTY, RTTY and SSTV workspaces. The button no longer covers signals or callsigns. It uses a compact icon in narrow headers.
- Retained the controls' state across detach and dock. Wrapped controls can scroll in short panels, and the header provides a way to close them while keeping the spectrum visible.
- Removed the receive-frequency shading that obscured waterfall and spectrum information while retaining the frequency marker.

### CW
- Added a dedicated eight-dot error signal and a weather-report action with WX and temperature fields, validation, saved values and keyboard shortcuts. Conflicting macro shortcuts are handled and the typed-message queue preserves action order.
- Improved CW audio duration handling and prosign support across audio, WinKeyer and compatible Icom CAT keyers. Unsupported CAT keyers report the limitation explicitly.
- Improved window layout and added focused tests for CW controls, keying, timing, CAT and waveform generation. Hardware interoperability remains to be verified on each radio and keyer.

## Italiano

### Decoder FT8
- Preparazione parallela dei candidati FT8 idonei abilitata per impostazione predefinita su Windows, macOS e Linux. Il pool riutilizza i thread e condivide la FFT lunga, mantenendo trasformate inverse e memoria di lavoro separate per ogni thread.
- Mantenuti l'ordine delle decodifiche, la cancellazione e l'aggiornamento dopo la sottrazione di un segnale. Il pool rispetta il budget CPU, la riserva per l'interfaccia e il limite di quattro thread, anche senza OpenMP. Per disattivarlo impostare `DECODIUM_FT8_PARALLEL_CANDIDATES=0` prima dell'avvio.
- Aggiunti test di concorrenza e cancellazione. Su Mac Apple Silicon il confronto di due registrazioni ha prodotto risultati identici con ottimizzazione attiva e disattiva. Prestazioni e funzionamento nativi su Windows e Linux restano da verificare.

### Waterfall e spettro
- Spostato il comando dei controlli waterfall nell'intestazione della finestra principale, della finestra separata, di DX-Pedition e degli ambienti CW, JTTY, RTTY e SSTV. Il pulsante non copre più segnali e nominativi e diventa compatto nelle intestazioni strette.
- Conservato lo stato dei controlli tra distacco e riaggancio. Nei pannelli bassi i controlli scorrono e possono essere richiusi dall'intestazione, lasciando visibile lo spettro.
- Rimossa l'ombreggiatura della frequenza di ricezione che copriva le informazioni, mantenendo il relativo indicatore.

### CW
- Aggiunti il segnale di errore a otto punti e l'invio del bollettino meteo con campi WX e temperatura, validazione, salvataggio e scorciatoie da tastiera. Gestiti i conflitti con le scorciatoie delle macro e l'ordine della coda di digitazione.
- Migliorata la durata dell'audio CW e il supporto dei prosign tramite audio, WinKeyer e CAT Icom compatibili. I keyer CAT non supportati mostrano un messaggio esplicito.
- Migliorata la disposizione della finestra e aggiunti test mirati per comandi, keying, temporizzazione, CAT e generazione audio. L'interoperabilità hardware resta da verificare sulle singole radio e interfacce.
