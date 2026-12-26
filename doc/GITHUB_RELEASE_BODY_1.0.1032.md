# Decodium 4 FT2 1.0.1032

## English (UK)

Release 1.0.1032 is the iu8lmc fork build of elisir80 1.0.1031, with the satellite
uplink Doppler groundwork from our 1.0.1030.

### Decoder reliability (from elisir80 1.0.1030 and 1.0.1031)

- FT8 and FT4 decoders: frequency recovery and signal subtraction improved, with
  the new recovery module (FtxFrequencyRecovery).
- Decoder worker changes for FT8 and FT4.
- The receive utility (decodium_rx) and the decode benchmark script were updated.

### Satellite Doppler (groundwork, not active)

- Calculation of the uplink transmit frequency that makes a satellite receive a
  chosen frequency, from its radial velocity. The satellite tracking service
  exposes it and returns zero when the tracking data are older than 10 seconds.
- Not used by transmission yet: the way Decodium transmits does not change.

### Not in this release

- Automatic transmit frequency correction during a satellite pass.
- Remote control of Decodium by an AI assistant (MCP): still in development.

## Italiano

La release 1.0.1032 è la build del fork iu8lmc di elisir80 1.0.1031, con la base
per la correzione Doppler in uplink dei satelliti introdotta con la nostra 1.0.1030.

### Affidabilità del decodificatore (da elisir80 1.0.1030 e 1.0.1031)

- Decodificatori FT8 e FT4: recupero della frequenza e sottrazione del segnale
  migliorati, con il nuovo modulo di recupero (FtxFrequencyRecovery).
- Modifiche al worker di decodifica per FT8 e FT4.
- Aggiornati l'utility di ricezione (decodium_rx) e lo script di misura della
  decodifica.

### Doppler satellitare (base, non attiva)

- Calcolo della frequenza di trasmissione in uplink che fa ricevere a un satellite
  la frequenza voluta, dalla sua velocità radiale. Il servizio di tracciamento lo
  espone e restituisce zero se i dati di tracciamento hanno più di 10 secondi.
- Non è ancora usato dalla trasmissione: il modo in cui Decodium trasmette non
  cambia.

### Non in questa release

- Correzione automatica della frequenza di trasmissione durante un passaggio.
- Controllo di Decodium da parte di un assistente IA (MCP): ancora in sviluppo.
