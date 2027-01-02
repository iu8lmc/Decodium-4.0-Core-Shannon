# Decodium 4 FT2 1.0.1026

## English (UK)

Release 1.0.1026 is the iu8lmc fork build of 1.0.1025 with the Power Genius XL
amplifier in the FlexRadio control panel.

- **Power Genius XL card** in the FlexRadio controls window, shown only when the
  radio reports an amplifier: the state (Standby, Operate, Transmitting, Fault,
  Starting) and **STBY / OPER** buttons. Operate/standby goes through the radio
  (`amplifier set <handle> operate=1|0`), as SmartSDR does. The requested state
  shows at once; if the radio refuses the command the previous state comes back
  and the reason is written in the panel.
- **Not verified on a real amplifier yet:** the subscription command and the state
  names come from the SmartSDR API documentation and from other programs, not from
  a capture on a radio with a Power Genius XL. If the card does not appear or the
  buttons do nothing, the log of the dialogue with the radio (`decodium-flex*.log`)
  shows what the radio sent and answered.
- **Not in the panel:** the amplifier's meters (forward power, temperature,
  current) and the telemetry of its own network port.
- Everything in 1.0.1025 is included: the Tuner Genius XL card (STBY / OPER, BYP,
  TUNE, power, SWR), the FLEX button in the header toolbar and the FlexRadio
  controls window.
- The previously reported Hound/SuperFox RR73 issue remains open.

## Italiano

La release 1.0.1026 è la build del fork iu8lmc della 1.0.1025 con l'amplificatore
Power Genius XL nel pannello di controllo del FlexRadio.

- **Scheda Power Genius XL** nella finestra dei controlli del FlexRadio, visibile
  solo quando la radio riporta un amplificatore: lo stato (Standby, Operate, In
  trasmissione, Guasto, Avvio) e i pulsanti **STBY / OPER**. Operate/standby passa
  dalla radio (`amplifier set <handle> operate=1|0`), come fa SmartSDR. Lo stato
  richiesto si vede subito; se la radio rifiuta il comando torna lo stato di prima
  e il motivo è scritto nel pannello.
- **Non ancora verificato su un amplificatore vero:** il comando di sottoscrizione
  e i nomi degli stati vengono dalla documentazione dell'API SmartSDR e da altri
  programmi, non da una cattura su una radio con un Power Genius XL. Se la scheda
  non compare o i pulsanti non fanno nulla, il registro del dialogo con la radio
  (`decodium-flex*.log`) mostra cosa ha mandato e risposto la radio.
- **Non nel pannello:** i meter dell'amplificatore (potenza diretta, temperatura,
  corrente) e la telemetria della sua porta di rete.
- Tutto ciò che c'è nella 1.0.1025 è incluso: la scheda del Tuner Genius XL (STBY /
  OPER, BYP, TUNE, potenza, SWR), il pulsante FLEX nella barra in alto e la finestra
  dei controlli del FlexRadio.
- Il problema Hound/SuperFox RR73 precedentemente segnalato rimane aperto.
