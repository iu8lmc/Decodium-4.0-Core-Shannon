## English

Decodium 4.0 1.0.1070 corrects FT2 reception for radios and receivers connected through TCI.

- **FT2 over TCI**: a piece of audio, up to a quarter of a second, was discarded every 3.75 seconds. It spoiled the messages being received at that moment, above all from stations that do not transmit at the start of the period. On 280 simulated transmissions sent at any time, 237 were decoded with the cuts and 277 with the whole audio. The fault was present in earlier versions too. Other audio connections are not affected.
- **CW**: on a slow computer, Hold tone no longer takes the time spent decoding for silence.
- **Tests**: several automatic checks no longer depend on the speed of the computer or on earlier runs.

First measurements on the air of the reception introduced with 1.0.1069, on the same recorded audio, against 1.0.1068:

| | 1.0.1068 | 1.0.1069 |
|---|---|---|
| FT8, 40 m, 60 periods: rows decoded directly | 1309 | 1557 |
| FT8, same recording: stations | 195 | 222 |
| FT4, 80 m, 84 periods: rows decoded directly | 146 | 205 |
| FT4, same recording: stations | 14 | 19 |

They come from one station, with one band for each mode. The FT2 correction was measured at the bench and has not been tried on the air yet: reports are welcome.

## Italiano

Decodium 4.0 1.0.1070 corregge la ricezione FT2 per le radio e i ricevitori collegati via TCI.

- **FT2 via TCI**: ogni 3,75 secondi veniva scartato un pezzetto di audio, lungo fino a un quarto di secondo. Rovinava i messaggi in arrivo in quel momento, soprattutto quelli delle stazioni che non trasmettono all'inizio del periodo. Su 280 trasmissioni simulate a istanti casuali ne venivano lette 237 con i tagli e 277 con l'audio intero. Il difetto era presente anche nelle versioni precedenti. Gli altri collegamenti audio non sono interessati.
- **CW**: su un PC lento il blocco del tono (Hold) non scambia più per silenzio il tempo di calcolo.
- **Test**: diversi controlli automatici non dipendono più dalla velocità del PC o dalle prove precedenti.

Prime misure in aria della ricezione introdotta con la 1.0.1069, sullo stesso audio registrato, contro la 1.0.1068:

| | 1.0.1068 | 1.0.1069 |
|---|---|---|
| FT8, 40 m, 60 periodi: righe decodificate direttamente | 1309 | 1557 |
| FT8, stessa registrazione: stazioni | 195 | 222 |
| FT4, 80 m, 84 periodi: righe decodificate direttamente | 146 | 205 |
| FT4, stessa registrazione: stazioni | 14 | 19 |

Vengono da una sola stazione, con una banda per modo. La correzione FT2 è stata misurata al banco e non è ancora stata provata in aria: le segnalazioni sono benvenute.
