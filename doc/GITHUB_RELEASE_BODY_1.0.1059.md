## English

### CW and radio control
- Corrected transmission of `&`, `$`, `!`, `_` and `;` through the IC-7100 CAT keyer using Icom joined-character notation. The original text remains visible in the CW window.
- Protect joined sequences across Hamlib FIFO boundaries and pace CAT transmissions so long messages preserve character and word spacing. Shared CAT and split-radio paths retain the same behaviour.
- Improved the CW window layout and workspace controls, including compact layout selection and clearer operation in integrated and separate views.

### Voice and FreeDV
- Renamed the shared SSB and FreeDV workspace to **Voice** in the mode selector, window titles, menu and workspace controls. Existing settings and radio mode identifiers remain compatible. Updated the interface translations.
- Enlarged the RADE SNR readout, added a high-contrast frame and reserved a stable width. A reading is displayed only while receiving a synchronised signal with a valid estimate.

### Verification
The CW CAT path was exercised with a virtual IC-7100 serial connection. Voice and RADE interface checks and synthetic RADE V1/V2 loopbacks passed locally. Physical radio and on-air validation remain welcome.

## Italiano

### CW e controllo radio
- Corretta la trasmissione di `&`, `$`, `!`, `_` e `;` tramite il keyer CAT dell'IC-7100 usando la notazione Icom per i caratteri uniti. Il testo originale resta visibile nella finestra CW.
- Protette le sequenze ai confini della coda Hamlib e migliorata la temporizzazione CAT affinché i messaggi lunghi mantengano la spaziatura tra caratteri e parole. Il supporto comprende CAT condiviso e radio in split.
- Migliorata la disposizione della finestra CW e dei controlli dell'area di lavoro, con selettore compatto e visualizzazioni integrate e separate più chiare.

### Voice e FreeDV
- Rinominata **Voice** l'area condivisa da SSB e FreeDV nel selettore, nei titoli, nel menu e nei controlli dell'interfaccia. Le impostazioni e gli identificatori radio esistenti restano compatibili. Aggiornate le traduzioni.
- Ingrandito l'indicatore SNR RADE con riquadro a contrasto e larghezza stabile. Il valore appare durante la ricezione sincronizzata quando la stima è valida.

### Verifiche
Il percorso CW CAT è stato provato con una porta seriale virtuale che simula l'IC-7100. Sono passati i controlli locali dell'interfaccia Voice e RADE e i loopback sintetici RADE V1/V2. Rimane utile la verifica con radio fisica e in aria.
