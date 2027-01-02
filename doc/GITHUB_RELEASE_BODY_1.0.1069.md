## English

Decodium 4.0 1.0.1069 is about reception: more stations in FT8, FT4 and FT2, and far fewer invented rows in FT8.

| Measured at the bench against 1.0.1068 | 1.0.1068 | 1.0.1069 |
|---|---|---|
| FT8, right messages of 5503 simulated transmissions | 4863 | 5237 |
| FT8, rows that nobody transmitted, same test | 1298 | 4 |
| FT4, rows decoded directly in 210 recorded periods | 1326 | 2066 |
| FT2, right messages of 1289 simulated transmissions | 1012 | 1182 |

- **Second search**: once a period is decoded, the signals found are estimated again together, removed from the audio, and what is left is searched again.
- **Fading signals**: the FT8, FT4 and FT2 decoders follow the phase and the amplitude of a signal that fades.
- **Stations you already know**: weak signals are compared with the stations in your own logs and with what a station is likely to send next in its contact. It is an idea that Joe Taylor used in JT65 (Deep Search). Rows recognised only from your logs are marked **List only** and never start or close a contact; during a contact they only count as the repeat of a message already decoded.
- **One message per station**: two contradicting messages from the same station in the same period are no longer shown.
- **CW**: tones are decoded and marked up to 3000 Hz, and returning to Auto keeps the marker on the signal (#154, #155, #157).
- **Stability**: fixes for crashes when a thread ends with some Qt builds, for windows frozen by a slow clipboard owner, for the first word lost in RTTY and for SSTV on Windows. Long stalls of the interface are now recorded in the log.
- **Translations**: the new labels are available in the 15 languages.

Please note:

- These are bench results. The reception changes have not been tried on the air yet: reports are welcome, above all on FT2 automatic replies.
- The last FT8 rows of a period may appear later than before, because the search is longer.
- A wrong "CQ" row marked List only can still appear now and then, when another station calls on the same frequency.

## Italiano

Decodium 4.0 1.0.1069 è dedicata alla ricezione: più stazioni in FT8, FT4 e FT2, e molte meno righe inventate in FT8.

| Misure al banco contro la 1.0.1068 | 1.0.1068 | 1.0.1069 |
|---|---|---|
| FT8, messaggi giusti su 5503 trasmissioni simulate | 4863 | 5237 |
| FT8, righe che nessuno ha trasmesso, stessa prova | 1298 | 4 |
| FT4, righe decodificate direttamente in 210 periodi registrati | 1326 | 2066 |
| FT2, messaggi giusti su 1289 trasmissioni simulate | 1012 | 1182 |

- **Seconda ricerca**: decodificato un periodo, i segnali trovati vengono stimati di nuovo tutti insieme e tolti dall'audio, poi si cerca ancora in quello che resta.
- **Segnali con evanescenza**: i decoder FT8, FT4 e FT2 seguono la fase e l'ampiezza di un segnale che va e viene.
- **Stazioni già note**: i segnali deboli vengono confrontati con le stazioni presenti nei tuoi log e con quello che una stazione probabilmente trasmetterà nel seguito del collegamento. È un'idea usata da Joe Taylor nel JT65 (Deep Search). Le righe riconosciute solo grazie ai tuoi log portano la scritta **Solo lista** e non aprono né chiudono un collegamento; durante un collegamento valgono solo come ripetizione di un messaggio già decodificato.
- **Un messaggio per stazione**: non compaiono più due messaggi in contraddizione della stessa stazione nello stesso periodo.
- **CW**: i toni vengono decodificati e segnati fino a 3000 Hz, e tornando ad Auto l'indicatore resta sul segnale (#154, #155, #157).
- **Stabilità**: corretti gli arresti alla chiusura di un thread con alcune versioni di Qt, le finestre bloccate da un programma lento a cedere gli appunti, la prima parola persa in RTTY e alcuni difetti dell'SSTV su Windows. I blocchi lunghi dell'interfaccia vengono ora registrati nel log.
- **Traduzioni**: le nuove etichette sono disponibili nelle 15 lingue.

Da sapere:

- Sono risultati al banco. Le novità della ricezione non sono ancora state provate in aria: le segnalazioni sono benvenute, soprattutto sulle risposte automatiche in FT2.
- Le ultime righe FT8 di un periodo possono comparire più tardi di prima, perché la ricerca è più lunga.
- Ogni tanto può ancora comparire una riga "CQ" sbagliata, con la scritta Solo lista, quando un'altra stazione chiama sulla stessa frequenza.
