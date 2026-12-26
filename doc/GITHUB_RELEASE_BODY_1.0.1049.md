# Decodium 1.0.1049 — PrimeSync V19

## English

This IU8LMC release is based on the elisir80 1.0.1048 source line and carries
the intervening FT2-Link, DecoSync, CW, FreeDV/RADE and cross-platform build
changes documented in the [1.0.1048 release](https://github.com/elisir80/Decodium-4.0-Core-Shannon/releases/tag/v1.0.1048).

PrimeSync V19 is enabled by default for eligible full-slot FT8 decodes. It
retries selected rejected candidates in an isolated decoder process using the
existing FT8 FEC/CRC path. The standard Start Menu entry and the explicit
“Decodium PrimeSync V19” entry both use the same default-on behavior.

PrimeSync V19 is enabled by default for eligible full-slot FT8 decodes (depth
4 or greater, when the decoder is not under resource pressure). It does not
change the standard Costas sequence or replace the normal decoder.

An A/B study of 63 public real-world FT8 audio slots reported zero messages
added by the PrimeSync retry across 126 enabled runs. Decode-count differences
were attributed to nondeterminism in the primary decoder. That study used an
earlier retry configuration, so it does not validate this release's updated
candidate window and deadline reserve. Real-world validation of this exact
release and on-air use remain open; the simulation results are not a substitute.

## Italiano

Aggiornamento validazione: uno studio A/B su 63 slot audio FT8 reali pubblici
ha riportato zero messaggi aggiunti dal retry PrimeSync in 126 esecuzioni
abilitate. Lo studio usava una configurazione precedente del retry, quindi
non valida la finestra candidati e la riserva di tempo aggiornate di questa
release. La verifica di questa versione e l'uso in aria restano aperti.

Questa release IU8LMC parte dalla linea sorgente elisir80 1.0.1048 e include
le modifiche intermedie a FT2-Link, DecoSync, CW, FreeDV/RADE e compilazione
multi-piattaforma documentate nella [release 1.0.1048](https://github.com/elisir80/Decodium-4.0-Core-Shannon/releases/tag/v1.0.1048).

PrimeSync V19 è attivo per impostazione predefinita nelle decodifiche FT8
complete idonee. Ripete il tentativo su candidati selezionati in un processo
decoder isolato, usando il percorso FT8 FEC/CRC esistente. La voce standard e
quella esplicita “Decodium PrimeSync V19” del menu Start hanno lo stesso
comportamento predefinito.

I risultati PrimeSync derivano da simulazioni matematiche. La conferma su
registrazioni FT8 reali e in decodifica via radio è ancora in sospeso.
