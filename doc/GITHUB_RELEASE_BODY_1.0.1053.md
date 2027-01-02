## Decodium 1.0.1053 IU8LMC

Basata su elisir80 1.0.1052 (74860c3e). In FT8 il pulsante PrimeSync accanto a LDPC attiva o disattiva il secondo tentativo senza riavvio. Lo stato iniziale e' ON salvo DECODIUM_FT8_PRIMESYNC_V19=0. Con OFF anche i 530 ms di riserva tornano disponibili per la decodifica ordinaria. La modifica si applica dalla richiesta successiva.

I recuperi sono registrati nel giornaliero UTC `%LOCALAPPDATA%\Decodium\Decodium\PrimeLive\YYYY-MM-DD.jsonl` con tipo `recovered`, messaggio, frequenza audio, SNR, DT e qualita'. Una riga indica un recupero del decoder e non certifica un QSO. Per confrontare ON e OFF usare FT8 a profondita' 4.

## English

Based on elisir80 1.0.1052. The FT8 PrimeSync switch next to LDPC controls retries and their time reservation from the next decode request. It defaults to ON unless the environment variable above is set to zero. The daily PrimeLive JSONL records individual recoveries, including UTC, message, audio frequency, SNR, DT and quality. These are decoder results, not independently confirmed contacts.
