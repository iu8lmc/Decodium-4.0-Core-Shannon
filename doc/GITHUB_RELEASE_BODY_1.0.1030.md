# Decodium 4 FT2 1.0.1030

## English (UK)

Release 1.0.1030 is the iu8lmc fork build of 1.0.1029 (elisir80), with groundwork
for satellite uplink Doppler correction.

### From 1.0.1029

- Logbook map statistics optimised (elisir80's release 1.0.1029).

### Satellite Doppler (groundwork, not active)

- Added the calculation of the uplink transmit frequency that makes a satellite
  receive a chosen frequency, from its radial velocity. The satellite tracking
  service exposes it, and returns zero when the tracking data are older than
  10 seconds.
- Not used by transmission yet: nothing changes in how Decodium transmits.
- The calculation is checked by a standalone test (8 checks).

### Not in this release

- Automatic correction of the transmit frequency during a satellite pass.
- Control of satellite transponders, which needs measured radio data first.

## Italiano

La release 1.0.1030 è la build del fork iu8lmc della 1.0.1029 di elisir80, con la
base per la correzione Doppler in uplink dei satelliti.

### Dalla 1.0.1029

- Statistiche della mappa del log ottimizzate (release 1.0.1029 di elisir80).

### Doppler satellitare (base, non attiva)

- Aggiunto il calcolo della frequenza di trasmissione in uplink che fa ricevere a
  un satellite la frequenza voluta, dalla sua velocità radiale. Il servizio di
  tracciamento lo espone e restituisce zero se i dati di tracciamento hanno più di
  10 secondi.
- Non è ancora usato dalla trasmissione: il modo in cui Decodium trasmette non
  cambia.
- Il calcolo è verificato da un test a sé (8 controlli).

### Non in questa release

- Correzione automatica della frequenza di trasmissione durante un passaggio.
- Controllo dei transponder satellitari, che richiede prima dati misurati sulla radio.
