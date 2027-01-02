# Decodium 4 FT2 1.0.1038

## English (UK)

Version 1.0.1038 improves the macOS system tray path, fixes the placement and
data source of DX news, and completes the system tray menu translations.

### macOS system tray stability

- The macOS Intel release now builds with Qt 6.11.3, and uses a matching Qt
  cache directory.
- The Apple Silicon release checks the installed Qt version and stops with a
  clear error if it is older than 6.11.3. CMake applies the same minimum Qt
  requirement to macOS builds.
- These checks ensure that macOS packages use the Qt Cocoa system tray fix for
  the crash that occurred when opening the tray menu on macOS 27.

### DX news window and feed

- The DX news dialog is now parented to the application's QML overlay and
  centred and sized against that overlay. This prevents it from appearing in
  the top-left corner when opened from the system tray.
- Opening DX news from the tray now shows, raises and activates the main
  application window before opening the dialog.
- Decodium now requests `https://hamhub.cloud/hh-api/articles`, the endpoint
  used by the HamHub news page, instead of the previous endpoint that returned
  an empty list.

### System tray translations

- Added translations for the four tray menu items: **Open Decodium**,
  **Check for updates**, **DX news** and **Quit**.
- The translations are included in all 15 application catalogues: Catalan,
  Danish, German, English, Spanish, French, Hungarian, Italian, Japanese,
  Latvian, Dutch, Romanian, Russian, Simplified Chinese and Traditional
  Chinese.

## Italiano

La versione 1.0.1038 migliora il percorso della system tray su macOS, corregge
posizione e sorgente delle notizie DX e completa le traduzioni del menu della
system tray.

### Stabilità della system tray su macOS

- La release macOS Intel ora viene compilata con Qt 6.11.3 e usa una cache Qt
  corrispondente.
- La release Apple Silicon controlla la versione di Qt installata e si ferma
  con un errore esplicito se è precedente alla 6.11.3. Anche CMake impone lo
  stesso requisito minimo per le build macOS.
- Questi controlli assicurano che i pacchetti macOS usino la correzione Qt
  Cocoa per il crash che si verificava aprendo il menu della system tray su
  macOS 27.

### Finestra e feed delle notizie DX

- Il dialogo delle notizie DX ora usa l'overlay QML dell'applicazione come
  elemento padre e viene centrato e dimensionato rispetto a tale overlay.
  Questo evita che si apra nell'angolo superiore sinistro quando viene scelto
  dal menu della system tray.
- Aprendo le notizie DX dalla system tray, Decodium ora mostra, porta in primo
  piano e attiva la finestra principale prima di aprire il dialogo.
- Decodium ora richiede `https://hamhub.cloud/hh-api/articles`, l'endpoint
  usato dalla pagina delle notizie HamHub, al posto del precedente endpoint
  che restituiva un elenco vuoto.

### Traduzioni della system tray

- Aggiunte le traduzioni delle quattro voci del menu: **Apri Decodium**,
  **Controlla aggiornamenti**, **Notizie DX** ed **Esci**.
- Le traduzioni sono incluse in tutti i 15 cataloghi dell'applicazione:
  catalano, danese, tedesco, inglese, spagnolo, francese, ungherese, italiano,
  giapponese, lettone, olandese, rumeno, russo, cinese semplificato e cinese
  tradizionale.
