# Decodium 4 FT2 1.0.1021

## English (UK)

Release 1.0.1021 is the iu8lmc fork build of 1.0.1020 with three more fixes to
the native FlexRadio connection, found in a third test on a real FLEX-8600.

- **Tune now works on the radio:** pressing Tune with a remote radio in use
  (FlexRadio, DecoPort, Decolink) took the local path: the PTT went up on the
  radio but the tone went to this computer's sound card, so the radio
  transmitted silence and the power did not rise. Tune now sends a 1500 Hz
  tone (the TX audio frequency) through the radio's own transmit path, for as
  long as the Tune time limit (at most 120 s); the Tune button, the time limit
  or switching the radio off stops it and drops the PTT.
- **Transmit DAX switched off from outside:** if the DAX button of SmartSDR was
  turned off while Decodium was connected, the next PTT opened the microphone.
  Decodium now switches the transmit DAX back on at the next PTT, before it
  keys.
- **No more full-scale transmit audio (the spikes):** the audio reached the
  radio at full scale: the output level slider of Decodium did not apply to a
  remote radio, and without SmartSDR DAX nothing lowered it. At 0 dBFS the ALC
  of the radio compresses the signal and it splatters. The slider now applies
  to remote radios like it does to the sound card, and the FlexRadio window has
  a new **DAX TX gain** (0-100, default 50, 100 = full scale): lower it until
  the ALC of the radio barely moves. With the defaults the audio leaves at
  0.45 of full scale instead of 1.0, and it can never exceed full scale.
  The right value depends on the radio and the power setting.
- Everything in 1.0.1020 is included. The previously reported Hound/SuperFox
  RR73 issue remains open.

## Italiano

La release 1.0.1021 è la build del fork iu8lmc della 1.0.1020 con altre tre
correzioni al collegamento nativo con i FlexRadio, trovate in una terza prova
su una FLEX-8600 vera.

- **Il Tune ora funziona sulla radio:** premere Tune con una radio remota in
  uso (FlexRadio, DecoPort, Decolink) prendeva il percorso locale: il PTT
  saliva sulla radio ma il tono andava alla scheda audio di questo computer,
  quindi la radio trasmetteva silenzio e la potenza non saliva. Ora il Tune
  manda un tono a 1500 Hz (la frequenza audio di TX) dal percorso di
  trasmissione della radio, per quanto dura il limite di tempo del Tune (al
  massimo 120 s); il pulsante Tune, il limite di tempo o lo spegnimento della
  radio lo fermano e abbassano il PTT.
- **DAX di trasmissione spento da fuori:** se il tasto DAX di SmartSDR veniva
  spento mentre Decodium era collegato, il PTT successivo apriva il microfono.
  Ora Decodium rimette acceso il DAX di trasmissione al PTT successivo, prima
  di trasmettere.
- **Niente più audio di trasmissione a fondo scala (le spike):** l'audio
  arrivava alla radio a fondo scala: il cursore del livello di uscita di
  Decodium non valeva per una radio remota, e senza SmartSDR DAX nessuno lo
  abbassava. A 0 dBFS l'ALC della radio comprime il segnale e lo sporca. Ora
  il cursore vale per le radio remote come per la scheda audio, e la finestra
  FlexRadio ha un nuovo **Guadagno DAX TX** (0-100, di partenza 50, 100 =
  fondo scala): abbassalo finché l'ALC della radio si muove appena. Con i
  valori di partenza l'audio esce a 0,45 del fondo scala invece di 1,0, e non
  può mai superarlo. Il valore giusto dipende dalla radio e dalla potenza
  impostata.
- Tutto ciò che c'è nella 1.0.1020 è incluso. Il problema Hound/SuperFox RR73
  precedentemente segnalato rimane aperto.
