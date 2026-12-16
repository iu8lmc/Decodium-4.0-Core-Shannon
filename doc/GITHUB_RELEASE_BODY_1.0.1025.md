# Decodium 4 FT2 1.0.1025

## English (UK)

Release 1.0.1025 is the iu8lmc fork build of 1.0.1024 with the 4O3A Tuner Genius
XL in the FlexRadio control panel.

- **Tuner Genius XL card** in the FlexRadio controls window: **STBY / OPER**,
  **BYP** (bypass) and **TUNE** (automatic tuning), forward power, SWR, the
  position of the relays (C1, L, C2) and the tuner's own messages. A new
  setting shows at once; if the tuner refuses the command the previous value
  comes back and the reason is written in the card.
- **How it connects:** the tuner has its own protocol (TCP 9010, UDP
  announcement on the same port), not the radio's. Decodium looks for it as
  soon as a FlexRadio is connected, tries the last address first, and keeps
  trying if the tuner goes away. If the tuner is on another network, write its
  address in the card and press Connect. A tuner that asks for an access code
  (connection from outside its network) is reported but the code cannot be
  entered yet.
- **Not verified on a real tuner yet:** the protocol comes from the
  manufacturer's document (TG.XL.API.Commands.pdf) and was tried against a
  simulated tuner. The SWR is converted from the return loss the tuner reports
  and shown only while there is power.
- **Not in this release:** the Power Genius XL amplifier (operate/standby); its
  documentation is still missing.
- Everything in 1.0.1024 is included: the FLEX button in the header toolbar
  (visible only with a FlexRadio connected) and the FlexRadio controls window.
- The previously reported Hound/SuperFox RR73 issue remains open.

## Italiano

La release 1.0.1025 è la build del fork iu8lmc della 1.0.1024 con il Tuner
Genius XL di 4O3A nel pannello di controllo del FlexRadio.

- **Scheda Tuner Genius XL** nella finestra dei controlli del FlexRadio:
  **STBY / OPER**, **BYP** (bypass) e **TUNE** (accordatura automatica),
  potenza diretta, SWR, posizione dei relay (C1, L, C2) e gli avvisi
  dell'accordatore. Un valore nuovo si vede subito; se l'accordatore rifiuta il
  comando torna il valore di prima e il motivo è scritto nella scheda.
- **Come si collega:** l'accordatore ha un suo protocollo (TCP 9010, annuncio
  UDP sulla stessa porta), non quello della radio. Decodium lo cerca appena un
  FlexRadio è collegato, prova prima l'ultimo indirizzo e continua a provare se
  l'accordatore sparisce. Se è su un'altra rete, scrivi il suo indirizzo nella
  scheda e premi Collega. Un accordatore che chiede un codice d'accesso
  (collegamento da fuori della sua rete) viene segnalato, ma il codice non si
  può ancora inserire.
- **Non ancora verificato su un accordatore vero:** il protocollo viene dal
  documento del costruttore (TG.XL.API.Commands.pdf) ed è stato provato contro
  un accordatore simulato. L'SWR è ricavato dalla perdita di ritorno che
  l'accordatore comunica e si vede solo con potenza.
- **Non in questa release:** l'amplificatore Power Genius XL
  (operate/standby); manca ancora la sua documentazione.
- Tutto ciò che c'è nella 1.0.1024 è incluso: il pulsante FLEX nella barra in
  alto (visibile solo con un FlexRadio collegato) e la finestra dei controlli
  del FlexRadio.
- Il problema Hound/SuperFox RR73 precedentemente segnalato rimane aperto.
