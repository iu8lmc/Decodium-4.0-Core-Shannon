# Decodium 1.0.1056 IU8LMC

## Italiano

**Correzione della finestra PrimeSync FT8.** Nella 1.0.1055 la barra superiore poteva occupare quasi tutta la finestra e nascondere le righe anche se il contatore indicava recuperi. Ora le intestazioni restano in alto e la lista usa lo spazio disponibile. Apri il monitor dal menu principale o con **Ctrl+Maiusc+P**. Il decoder FT8 resta invariato.

**Windows x64**. Scarica `Decodium_1.0.1056_Setup_x64.exe` e chiudi Decodium prima di installare. Windows 10 1809 o successivo. Supporto OmniRig disabilitato in questa build.

**Prova A/B allegata, eseguita sulla 1.0.1055**. Sui 240 WAV FT8 di [CE3TSK](https://ce3tsk.com/download/wav/) il decoder offline ha prodotto 4.382 messaggi OFF e 4.430 ON. I 48 messaggi aggiuntivi (+1,10%) si sono ripetuti invertendo l'ordine, senza perdite. Sul file affollato entrambi i modi hanno prodotto 83 messaggi, di cui gli stessi quattro fuori dall'elenco di riferimento. La prova misura i messaggi per slot. La correttezza dei recuperi e il guadagno in ricezione dal vivo restano da verificare.

## English

**PrimeSync FT8 window fix.** The top bar could hide recovered rows in 1.0.1055 even when the counter increased. Column headers now stay at the top and the list uses the remaining space. Open the monitor from the main menu or press **Ctrl+Shift+P**. The FT8 decoder is unchanged.

**Windows x64**. Close Decodium before running `Decodium_1.0.1056_Setup_x64.exe`. Requires Windows 10 1809 or later. OmniRig support is disabled in this build.

**Attached A/B benchmark run on 1.0.1055**. The offline worker decoded 4,382 messages with PrimeSync OFF and 4,430 ON across 240 CE3TSK FT8 recordings. Reversing the order reproduced all 48 additions (+1.10%) with no losses. On the crowded file both modes decoded 83 messages, including the same four outside the reference list. These are counts per slot. Message validity and live gains still need independent verification.

[Protocol and results / Protocollo e risultati](https://github.com/iu8lmc/Decodium-4.0-Core-Shannon/tree/v1.0.1056/doc/PrimeSync-AB-1055)
