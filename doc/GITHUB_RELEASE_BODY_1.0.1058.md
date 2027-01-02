## English

### FT8 reception
- Preserve complete audio during the early and final decoding passes, preventing zero padding from replacing valid received samples.
- Preserve continuous TCI audio across FT8 period boundaries and reset partial buffers when the stream or configuration changes.
- Reserve time for deep decoding, avoid unnecessary multi-period suppression after a late pass, and calculate embedded decoder deadlines from the correct captured period.
- Add regression coverage for FT8 timing, weak-signal decoding and TCI continuity.

### CW and digital voice
- Improve Morse timing accuracy by retaining fractional dot durations and correct the rig transmission tail estimate.
- Update the default CW macros and improve the CW interface.
- Show a dedicated RADE SNR indicator while synchronised and select V2 as the default RADE mode.
- Extend CW, SSB and RADE regression coverage.

These changes were tested locally. FT8 reception over an actual FlexRadio/TCI connection and RADE radio interoperability still require on-air verification.

## Italiano

### Ricezione FT8
- Conservato l'audio completo tra la decodifica anticipata e quella finale, evitando che il riempimento con zeri sovrascriva campioni validi.
- Conservata la continuità audio TCI al cambio di periodo FT8, con azzeramento dei blocchi parziali quando cambiano flusso o configurazione.
- Riservato tempo alla decodifica profonda, evitata la sospensione non necessaria per più periodi dopo una passata tardiva e corretti i tempi del decoder integrato rispetto al periodo ricevuto.
- Aggiunti test di regressione per tempi FT8, segnali deboli e continuità TCI.

### CW e voce digitale
- Migliorata la precisione della temporizzazione Morse mantenendo le frazioni della durata del punto e corretta la stima della coda di trasmissione della radio.
- Aggiornate le macro CW predefinite e migliorata l'interfaccia CW.
- Aggiunto un indicatore SNR RADE dedicato durante la sincronizzazione e selezionato V2 come modalità RADE predefinita.
- Ampliati i test di regressione per CW, SSB e RADE.

Le modifiche sono state verificate localmente. La ricezione FT8 con FlexRadio/TCI e l'interoperabilità RADE richiedono ancora una verifica via radio.
