# Decodium 4 FT2 1.0.1020

## English (UK)

Release 1.0.1020 is the iu8lmc fork build of 1.0.1019 with fixes to the native
FlexRadio connection, found in the logs of a second test on a real FLEX-8600.

- **Band changes with the FlexRadio:** Decodium tuned the slice with
  `autopan=0`. On a band change (20 m to 80 m) the frequency fell outside the
  panadapter, the radio only answered `detached=1` and never reported the
  frequency again, and a detached slice stops delivering DAX audio. Result:
  Decodium put the old frequency back on its dial (the CAT did not follow),
  and in one session the receive audio stayed dead for 25 minutes (no decodes,
  waterfall stopped, the audio watchdog restarting in a loop). The slice is now
  tuned with `autopan=1`, so the panadapter follows it.
- **The requested frequency counts at once:** it is taken as current without
  waiting for the radio, and restored only if the radio refuses the command.
  This also removes the case where an old frequency report arrived between the
  command and the radio's answer and reverted the dial. The second identical
  tune command, sent a few milliseconds after the first, is no longer sent.
- **A second click on the same radio no longer drops the link:** clicking the
  radio in the list and then pressing Connect closed and rebuilt the
  connection, DAX streams included. A request for the radio it is already
  connected to is now ignored.
- Everything in 1.0.1019 is included. The previously reported Hound/SuperFox
  RR73 issue remains open.

## Italiano

La release 1.0.1020 è la build del fork iu8lmc della 1.0.1019 con correzioni al
collegamento nativo con i FlexRadio, trovate nei registri di una seconda prova
su una FLEX-8600 vera.

- **Cambi di banda con il FlexRadio:** Decodium sintonizzava la slice con
  `autopan=0`. Cambiando banda (da 20 a 80 m) la frequenza usciva dal
  panadapter, la radio rispondeva solo `detached=1` e non riportava più la
  frequenza, e una slice staccata smette di dare audio DAX. Risultato:
  Decodium rimetteva sul quadrante la frequenza vecchia (il CAT non seguiva),
  e in una sessione l'audio di ricezione è rimasto morto per 25 minuti
  (nessuna decodifica, waterfall fermo, il controllo dell'audio che riavviava
  in continuazione). Ora la slice si sintonizza con `autopan=1`, così il
  panadapter la segue.
- **La frequenza richiesta vale subito:** si considera quella corrente senza
  aspettare la radio, e si ripristina solo se la radio rifiuta il comando.
  Questo toglie anche il caso in cui un vecchio rapporto di frequenza
  arrivava fra il comando e la risposta della radio e riportava indietro il
  quadrante. Il secondo comando di sintonia identico, mandato pochi
  millisecondi dopo il primo, non parte più.
- **Un secondo clic sulla stessa radio non fa più cadere il collegamento:**
  cliccare la radio nell'elenco e poi premere Connetti chiudeva e rifaceva il
  collegamento, flussi DAX compresi. Una richiesta per la radio a cui si è già
  collegati viene ora ignorata.
- Tutto ciò che c'è nella 1.0.1019 è incluso. Il problema Hound/SuperFox RR73
  precedentemente segnalato rimane aperto.
