# Decodium 4 FT2 1.0.1024

## English (UK)

Release 1.0.1024 is the iu8lmc fork build of 1.0.1023 with a quick-access
button for FlexRadio.

- **FLEX button in the header toolbar**, next to CAT: it opens the FlexRadio
  controls window (or the connection window while the link is not up yet).
  It exists only while a FlexRadio is connected, so nobody else sees it. It is
  green with the DAX audio flowing, orange with a warning and red while
  transmitting. It can be moved like the other toolbar buttons (long press)
  and hidden from Settings > buttons (**FlexRadio (when connected)**).
- Everything in 1.0.1023 is included, in particular the FlexRadio controls
  window: RF and tune power, forward/reflected power, SWR, ALC, antenna tuner,
  compander and speech processor, DAX TX gain, TX profile, filters, AGC, NB,
  WNB, NR, ANF, APF, squelch, RIT/XIT, audio and radio information. The
  command syntax comes from the SmartSDR API documentation and has not been
  tried on a real radio yet: if something does not respond, the log of the
  dialogue with the radio (`decodium-flex*.log`) says which commands were
  refused.
- The previously reported Hound/SuperFox RR73 issue remains open.

## Italiano

La release 1.0.1024 è la build del fork iu8lmc della 1.0.1023 con un pulsante
di accesso rapido al FlexRadio.

- **Pulsante FLEX nella barra in alto**, accanto a CAT: apre la finestra dei
  controlli del FlexRadio (o quella del collegamento finché il collegamento non
  è pronto). Esiste solo mentre un FlexRadio è collegato, quindi agli altri non
  compare. È verde con l'audio DAX che scorre, arancione con un avviso e rosso
  in trasmissione. Si sposta come gli altri pulsanti della barra (pressione
  lunga) e si nasconde da Impostazioni > pulsanti (**FlexRadio (quando
  collegato)**).
- Tutto ciò che c'è nella 1.0.1023 è incluso, in particolare la finestra dei
  controlli del FlexRadio: potenza RF e di tune, potenza diretta/riflessa, SWR,
  ALC, accordatore, compander e processore vocale, guadagno DAX TX, profilo TX,
  filtri, AGC, NB, WNB, NR, ANF, APF, squelch, RIT/XIT, audio e informazioni
  sulla radio. La sintassi dei comandi viene dalla documentazione dell'API
  SmartSDR e non è ancora provata su una radio vera: se qualcosa non risponde,
  il registro del dialogo con la radio (`decodium-flex*.log`) dice quali comandi
  sono stati rifiutati.
- Il problema Hound/SuperFox RR73 precedentemente segnalato rimane aperto.
