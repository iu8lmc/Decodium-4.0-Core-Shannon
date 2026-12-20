## English

### FT2 sequencing and asynchronous transmission

- Rechecks the selected partner, TX step and message when an asynchronous transmission timer expires. If the contact or message has changed, the stale transmission is discarded. Deferred automatic replies also check the current partner and manual hold state.
- Cancels a pending automatic reply after an FT2 audio playback failure instead of applying it as though transmission had completed successfully.
- Keeps the partner's slot reference aligned when a signal arrives slightly early. A change of DX callsign clears the previous partner's timing and deferred-parity state; timing is refreshed only for the current partner, without using uncertain recovered results as a timing reference.
- Applies a consistent same-slot collision policy to periodic and delayed FT2 transmissions. With adaptive TX gates enabled, an early collision check is permitted during the first two message steps when a recent, strong partner signal meets the stated conditions. Otherwise the established retry threshold remains in use. The tie-break policy coordinates which station yields a slot.
- Refines adaptive gate polling when audio is already quiet and the recent-decode quiet period is close to expiring. The audio, decode, safe-slot, retry and time-budget checks remain in force; retries do not restart an expired budget.
- A decode received during manual hold no longer consumes the duplicate-detection window before the sequencer can process it on resume. Partner-frequency tracking occurs after the admission and conflicting-report checks.
- Tightens resume-on-reply safeguards: FT2 requires a valid positive frequency, a recent armed reply and an acceptable directed decode; an uncertain rescued decode alone cannot restart a suspended contact. Stale or future-dated partner memory is rejected.

The FT2 period remains 3.75 seconds. Regression tests cover timer, collision, delayed-reply, duplicate and resume rules. The asynchronous ring test explicitly requests C++17 so full macOS builds can compile it. Benefits on the air have not been independently measured.

## Italiano

### Sequencer FT2 e trasmissione asincrona

- Quando scade un timer di trasmissione asincrona, ricontrolla corrispondente, fase TX e messaggio. Se il collegamento o il messaggio sono cambiati, la trasmissione non più valida viene scartata. Anche le risposte automatiche differite verificano il corrispondente attuale e la pausa manuale.
- Dopo un errore nella riproduzione audio FT2, annulla la risposta automatica pendente invece di applicarla come se la trasmissione fosse stata completata.
- Mantiene allineato il riferimento allo slot del corrispondente quando un segnale arriva leggermente in anticipo. Il cambio di nominativo DX azzera il precedente riferimento temporale e il differimento di parità; il riferimento viene aggiornato soltanto per il corrispondente corrente, senza usare risultati recuperati incerti come riferimento temporale.
- Applica la stessa politica di gestione delle collisioni nello stesso slot alle trasmissioni FT2 periodiche e differite. Con i controlli TX adattivi attivi, una verifica anticipata è consentita nei primi due passaggi del messaggio quando il segnale recente e forte del corrispondente soddisfa le condizioni previste. Negli altri casi rimane la soglia di tentativi esistente. Una regola di precedenza coordina quale stazione cede lo slot.
- Affina il controllo periodico dei gate adattivi quando l'audio è già silenzioso e il tempo di quiete dopo l'ultima decodifica sta per scadere. Restano attivi i controlli su audio, decodifiche, slot sicuro, tentativi e budget temporale; i nuovi tentativi non riavviano un budget già scaduto.
- Una decodifica ricevuta durante la pausa manuale non consuma più la finestra di rilevamento dei duplicati prima che il sequencer possa elaborarla alla ripresa. Il tracciamento della frequenza del corrispondente avviene dopo i controlli di ammissione e dei report contrastanti.
- Rafforza le condizioni per riprendere un QSO alla risposta: in FT2 servono una frequenza positiva valida, una richiesta armata recente e una decodifica diretta accettabile; una sola decodifica recuperata incerta non può riavviare un contatto sospeso. I dati del corrispondente scaduti o con data futura vengono scartati.

Il periodo FT2 rimane di 3,75 secondi. I test di regressione coprono timer, collisioni, risposte differite, duplicati e regole di ripresa. Il test del buffer asincrono richiede esplicitamente C++17 per consentire le build complete macOS. I benefici in aria non sono stati misurati indipendentemente.
