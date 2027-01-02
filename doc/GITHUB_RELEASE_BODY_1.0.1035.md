# Decodium 4 FT2 1.0.1035

## English (UK)

Release 1.0.1035 is the iu8lmc fork build of 1.0.1034 with more options in the
DX-Pedition transmit panel.

### DX-Pedition transmit panel

A second row in the DX-PED TX panel, after the options of the MSHV multi-answer
settings:

- **QUEUE LIMIT** (1 to 50, default 20): how many callers can wait for a free
  slot. It used to be fixed at 20. Lowering it does not drop callers already
  queued: it applies to the next ones.
- **MAX PERIODS** (1 to 20): how many times Decodium answers a caller that does
  not reply. It is the existing per-caller retry limit, now reachable from the
  panel.
- **CQ TYPE**: one button that cycles CQ, CQ DX, CQ EU, CQ NA, CQ SA, CQ AS,
  CQ AF, CQ OC, CQ JA and CQ TEST.

The slot list now shrinks to one row when the panel is short, so the commands
below it stay visible.

### Not verified on the air

The queue limit has not been exercised with real callers, and the CQ type has
not been tried in transmission.

### From 1.0.1034

Everything in 1.0.1034 is included: the CAT transmit timing and recovery
changes for network rig control.

## Italiano

La release 1.0.1035 è la build del fork iu8lmc della 1.0.1034 con più opzioni nel
pannello di trasmissione della modalità DX-Pedition.

### Pannello di trasmissione DX-Pedition

Una seconda riga nel pannello DX-PED TX, sul modello delle impostazioni
multi-risposta di MSHV:

- **LIMITE CODA** (da 1 a 50, predefinito 20): quanti chiamanti possono aspettare
  uno slot libero. Prima era fisso a 20. Abbassarlo non butta fuori chi è già in
  coda: vale per i prossimi.
- **PERIODI MAX** (da 1 a 20): quante volte Decodium risponde a un chiamante che
  non replica. È il limite di tentativi per chiamante già esistente, ora
  regolabile dal pannello.
- **TIPO CQ**: un pulsante che passa tra CQ, CQ DX, CQ EU, CQ NA, CQ SA, CQ AS,
  CQ AF, CQ OC, CQ JA e CQ TEST.

La lista degli slot ora si riduce a una riga quando il pannello è basso, così i
comandi sotto restano visibili.

### Non verificato in aria

Il limite di coda non è stato provato con chiamanti veri, e il tipo di CQ non è
stato provato in trasmissione.

### Dalla 1.0.1034

Tutto ciò che c'è nella 1.0.1034 è incluso: le modifiche ai tempi di trasmissione
CAT e al recupero per il controllo radio di rete.
