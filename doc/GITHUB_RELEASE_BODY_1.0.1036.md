# Decodium 4 FT2 1.0.1036

## English (UK)

Release 1.0.1036 is the iu8lmc fork build of 1.0.1035, with a system tray icon,
news from hamhub.cloud and more timely update notices.

### System tray

- Closing the main window with the X no longer stops Decodium: the window is
  hidden and Decodium keeps running in the tray, so decoding and rig control
  carry on.
- The tray menu has four entries:
  - **Apri Decodium**: brings the window back.
  - **Controlla aggiornamenti**: checks for a new release now.
  - **Notizie DX**: opens the DX news window.
  - **Esci**: closes Decodium completely.
- To see the icon on Windows 11, it may be in the overflow arrow next to the
  clock. You can pin it in Settings → Personalisation → Taskbar → Other system
  tray icons.

### Update notices

- Decodium checks for a new release every 6 hours while it is running, not only
  at start-up.
- When a new release appears, a system notification is shown, and the update
  window opens as before. Nothing is downloaded or installed without your click.

### DX news

- A new **Notizie DX** window shows news from hamhub.cloud: contests, DXpeditions
  and association news (ARRL, RSGB), with a link to each source.
- Filter by category, read the summary and open the source in your browser.
- The last list received is kept on your PC, so you can read it offline.
- The service is read-only: Decodium sends no key and no callsign.
- The list can be empty while the news service has no items.

### Not verified on the air

The tray menu was tested with an isolated build, not on a station in use. Please
report any problem with minimising, restoring or quitting from the tray.

### From 1.0.1035

Everything in 1.0.1035 is included: the DX-Pedition queue limit, max periods and
CQ type, and the CAT transmit changes from 1.0.1034.

## Italiano

La release 1.0.1036 è la build del fork iu8lmc della 1.0.1035, con l'icona nel
tray, le notizie da hamhub.cloud e avvisi di aggiornamento più tempestivi.

### Area di notifica (tray)

- Con la X la finestra si chiude, ma Decodium non si ferma: la finestra si
  nasconde e l'applicazione resta attiva nel tray, quindi decodifica e controllo
  radio continuano.
- Il menu del tray ha quattro voci:
  - **Apri Decodium**: riporta in primo piano la finestra.
  - **Controlla aggiornamenti**: cerca subito una nuova release.
  - **Notizie DX**: apre la finestra delle notizie DX.
  - **Esci**: chiude Decodium del tutto.
- Su Windows 11 l'icona può stare nella freccia accanto all'orologio. Per tenerla
  sempre visibile: Impostazioni → Personalizzazione → Barra delle applicazioni →
  Altre icone nell'area di notifica.

### Avvisi di aggiornamento

- Decodium controlla una nuova release ogni 6 ore mentre è aperto, non solo
  all'avvio.
- Quando esce una nuova versione compare una notifica di sistema e si apre la
  finestra di aggiornamento come prima. Non scarica né installa nulla senza un
  tuo clic.

### Notizie DX

- La nuova finestra **Notizie DX** mostra le notizie di hamhub.cloud: contest,
  DXpedition e notizie delle associazioni (ARRL, RSGB), con il link alla fonte.
- Si filtra per categoria, si legge il riassunto e si apre la fonte nel browser.
- L'ultimo elenco ricevuto resta sul PC, così si legge anche senza rete.
- Il servizio è in sola lettura: Decodium non invia chiavi né il nominativo.
- L'elenco può essere vuoto quando il servizio non ha notizie.

### Non verificato in aria

Il menu del tray è stato provato con una build isolata, non su una stazione in
uso. Se minimizzare, riaprire o uscire dal tray dà problemi, segnalalo.

### Dalla 1.0.1035

Tutto ciò che c'è nella 1.0.1035 è incluso: il limite di coda, i periodi massimi
e il tipo di CQ della DX-Pedition, e le modifiche alla trasmissione CAT della
1.0.1034.
