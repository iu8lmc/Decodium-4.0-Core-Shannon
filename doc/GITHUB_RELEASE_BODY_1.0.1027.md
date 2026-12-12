# Decodium 4 FT2 1.0.1027

## English (UK)

Release 1.0.1027 is the iu8lmc fork build of 1.0.1026 with the DECOMETER working
when the radio is used as a native FlexRadio.

- **DECOMETER with a native FlexRadio:** with the radio used over the network there
  is no CAT, and the DECOMETER, which read only from the CAT, stayed mute ("NO CAT
  LINK"). It now reads forward and reflected power, SWR, ALC and the signal level
  from the radio's own meters, and the status line shows "FLEX: <radio>". The ALC
  of the radio (in dB) is mapped on the 0-100 scale of the face (-30 dB = 0,
  0 dB = 100) and S9 is taken as -73 dBm; both are our choice and still to be
  compared with a real radio. The CAT telemetry option is not touched.
- The radio only sends its meters to whoever asks: the FlexRadio controls window
  and the DECOMETER can now both be open, and closing one does not switch the
  other off.
- Everything in 1.0.1026 is included: the Power Genius XL and Tuner Genius XL
  cards, the FLEX button in the header toolbar and the FlexRadio controls window.
- The previously reported Hound/SuperFox RR73 issue remains open.

## Italiano

La release 1.0.1027 è la build del fork iu8lmc della 1.0.1026 con il DECOMETER che
funziona quando la radio è usata come FlexRadio nativo.

- **DECOMETER con il FlexRadio nativo:** con la radio usata in rete non c'è il CAT,
  e il DECOMETER, che leggeva solo dal CAT, restava muto ("NO CAT LINK"). Ora legge
  potenza diretta e riflessa, ROS, ALC e livello del segnale dai meter della radio,
  e la riga di stato mostra "FLEX: <radio>". L'ALC della radio (in dB) è riportato
  sulla scala 0-100 del frontalino (-30 dB = 0, 0 dB = 100) e S9 è preso come
  -73 dBm; sono scelte nostre, ancora da confrontare con una radio vera. L'opzione
  di telemetria del CAT non viene toccata.
- La radio manda i meter solo a chi li chiede: la finestra dei controlli del
  FlexRadio e il DECOMETER possono ora stare aperti insieme, e chiuderne uno non
  spegne l'altro.
- Tutto ciò che c'è nella 1.0.1026 è incluso: le schede Power Genius XL e Tuner
  Genius XL, il pulsante FLEX nella barra in alto e la finestra dei controlli del
  FlexRadio.
- Il problema Hound/SuperFox RR73 precedentemente segnalato rimane aperto.
