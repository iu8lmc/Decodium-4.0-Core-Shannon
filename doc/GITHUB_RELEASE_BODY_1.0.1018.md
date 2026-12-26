# Decodium 4 FT2 1.0.1018

## English (UK)

Release 1.0.1018 is the iu8lmc fork build of 1.0.1017 with native FlexRadio
support, a faster decoder build and two smaller fixes.

- **FlexRadio, native network connection (new):** Decodium can now use a
  FlexRadio directly, without SmartSDR CAT or SmartSDR DAX. It controls the
  radio through the SmartSDR API (TCP 4992) and exchanges audio through the DAX
  VITA-49 streams. Open **FlexRadio - native network connection...** from the
  main menu, pick the radio (they announce themselves on the network; for a
  radio on another subnet type its address) and press **Use the FlexRadio**.
  A FLEX entry in the status bar shows the link: green when audio flows,
  orange when something needs attention (the reason is in its tooltip), red
  on air. SmartSDR itself can stay open; close SmartSDR DAX, because two DAX
  programs on one radio fight over the slice's DAX channel. Decodium takes the
  DAX transmit stream while connected and gives it back when it disconnects.
  If PTT stays requested with no audio, Decodium releases it after 2 seconds
  (a FlexRadio has no transmit timeout of its own).
  **This is the first release with it. It has been tried on one FLEX-8600
  (receive and transmit) and on a simulated radio; other models and setups
  are not tested yet.** A log of the dialogue with the radio
  (`decodium-flex*.log`) is written for bug reports; the folder is shown at
  the bottom of the FlexRadio window.
- **Faster decoder:** the Windows installers uploaded here used to be compiled
  for size (-Os) while the CI builds were compiled for speed (-O3). The
  installers are now built with -O3 and the packaging script refuses a build
  that is not Release. Same sources, measured: FT2 asynchronous decoding uses
  146 ms of CPU per attempt instead of 261 ms, and the median delay before a
  decode is shown drops from 0.68 to 0.36 s on the same weak-signal scene;
  FT8 decoded the same 450 messages from 20 real recorded slots in 78.8 s
  instead of 103.5 s. The displayed decodes of the FT2 comparison were the
  same; the raw rows differ slightly at the edges of the time window.
- **FT4 known-call seeds:** the refresh read the least important logs first
  and ran out of time before reaching the current month, and it never used
  Decodium's own live ALL.TXT. It now starts from the most important file. On
  a copy of real logs, the calls seeded that had been heard on the air in the
  last two hours went from 75 to 636 of about 850.
- **Network interfaces off the interface thread:** the rotor diagnostics and
  the DecoPort announcement asked Windows for the list of network adapters on
  the main thread, 4–5 ms each time and sometimes much more. The list is now
  read once and refreshed in the background.
- **Settings kept in memory:** the settings pool of 1.0.1017 is now switched
  on only after the settings folder is final. This fixes the failing CI test
  of 1.0.1017 (`test_settings_profile_restart`); the behaviour of the program
  is the one described for 1.0.1017.
- Everything in 1.0.1017 is included. The previously reported Hound/SuperFox
  RR73 issue remains open.

## Italiano

La release 1.0.1018 è la build del fork iu8lmc della 1.0.1017 con il supporto
nativo ai FlexRadio, una build del decoder più veloce e due correzioni minori.

- **FlexRadio, collegamento nativo in rete (novità):** Decodium può usare un
  FlexRadio direttamente, senza SmartSDR CAT né SmartSDR DAX. Comanda la radio
  con l'API SmartSDR (TCP 4992) e scambia l'audio con i flussi DAX VITA-49.
  Dal menu principale apri **FlexRadio - collegamento nativo in rete...**,
  scegli la radio (si annunciano da sole in rete; per una radio in un'altra
  sottorete scrivi l'indirizzo) e premi **Usa il FlexRadio**. Nella barra di
  stato compare la voce FLEX: verde se l'audio scorre, arancione se qualcosa
  richiede attenzione (il motivo sta nel suggerimento), rossa in trasmissione.
  SmartSDR può restare aperto; chiudi SmartSDR DAX, perché due programmi DAX
  sulla stessa radio si contendono il canale DAX della slice. Decodium prende
  il flusso DAX di trasmissione finché è collegato e lo rende quando si
  scollega. Se il PTT resta chiesto senza audio, Decodium lo rilascia dopo
  2 secondi (il FlexRadio non ha un tempo massimo di trasmissione suo).
  **È la prima release che lo contiene. È stato provato su una FLEX-8600
  (ricezione e trasmissione) e su una radio simulata; altri modelli e altre
  configurazioni non sono ancora stati provati.** Per le segnalazioni viene
  scritto un registro del dialogo con la radio (`decodium-flex*.log`): la
  cartella è indicata in fondo alla finestra FlexRadio.
- **Decoder più veloce:** gli installer Windows caricati qui erano compilati
  per la dimensione (-Os), mentre le build della CI lo erano per la velocità
  (-O3). Ora gli installer sono compilati con -O3 e lo script di
  impacchettamento rifiuta una build che non sia Release. Stessi sorgenti,
  misurato: la decodifica asincrona FT2 usa 146 ms di CPU per tentativo invece
  di 261 ms, e il ritardo mediano prima che una decodifica compaia scende da
  0,68 a 0,36 s sulla stessa scena di segnali deboli; l'FT8 ha decodificato
  gli stessi 450 messaggi da 20 slot reali registrati in 78,8 s invece di
  103,5 s. Le decodifiche mostrate nel confronto FT2 erano le stesse; le righe
  grezze differiscono di poco ai bordi della finestra temporale.
- **Semi dei nominativi FT4:** l'aggiornamento leggeva per primi i registri
  meno importanti e finiva il tempo prima di arrivare al mese in corso, e non
  usava mai l'ALL.TXT vivo di Decodium. Ora parte dal file più importante. Su
  una copia di registri veri, i nominativi seminati che erano stati sentiti in
  aria nelle ultime due ore sono passati da 75 a 636 su circa 850.
- **Interfacce di rete fuori dal thread dell'interfaccia:** la diagnostica del
  rotore e l'annuncio DecoPort chiedevano a Windows l'elenco delle schede di
  rete sul thread principale, 4–5 ms ogni volta e a volte molto di più. Ora
  l'elenco è letto una volta e aggiornato in secondo piano.
- **Impostazioni tenute in memoria:** la riserva di impostazioni della 1.0.1017
  ora si accende solo dopo che la cartella delle impostazioni è definitiva.
  Corregge il test di CI fallito della 1.0.1017
  (`test_settings_profile_restart`); il comportamento del programma è quello
  descritto per la 1.0.1017.
- Tutto ciò che c'è nella 1.0.1017 è incluso. Il problema Hound/SuperFox RR73
  precedentemente segnalato rimane aperto.
