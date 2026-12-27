# Decodium 4 — 1.0.1060

## English

This release improves signal reports, the handling of strong received audio and CW keying. It contains all changes made since version 1.0.1059.

### FT8, FT4 and FT2 reception

- Improved SNR reporting for stronger FT8 signals by measuring accepted messages against the received audio before signal subtraction. The existing estimate remains in use where the new measurement is unsuitable, including weak signals and uncertain noise conditions.
- Corrected FT2 SNR calibration and the reports assigned to messages recovered through inter-slot accumulation and the legacy averaging path. The most recent received period is used for recovered-message reporting.
- Improved FT4 and FT2 reporting for recovered or forced candidates and narrow search ranges, where the noise estimate could follow the signal and yield an artificially low report such as −26 dB.
- Corrected FT8 validation of standard messages containing a `/R` callsign suffix.
- Corrected native decode logging when the two ALL.TXT destinations coincide, avoiding duplicate FT8 entries and preserving the decoded mode and canonical message format.

### TCI and audio processing

- Saturated TCI receive samples before conversion to 16-bit audio and handled non-finite samples. This prevents values outside the supported range from wrapping into distorted audio.
- Saturated the output of the receive downsampling filter when filtering produces values beyond the 16-bit range.

### CW and Icom CAT keying

- Added a delay after Icom joined-character sequences so that the following character is sent after the estimated end of the sequence and the normal inter-character gap. This addresses reports involving consecutive special characters and combinations such as `&H`.
- Preserved queued-transmission timing and ensured an expired timing deadline cannot produce a negative delay. The change has been tested with the software controller. Confirmation on a physical IC-7100 remains necessary.

### Verification and downloads

Local synthetic A/B comparisons cover FT8, FT4 and FT2 reports, narrow search ranges, weak signals, averaging, accumulation and noise-only input. CW controller and CAT encoding tests were also run. These tests do not replace on-air or physical-radio verification.

Packages are supplied for Windows x64, macOS Apple Silicon and Intel, and Linux x86_64 and aarch64. Packages and checksums appear here as their builds complete. GitHub also provides source code archives for this tag.

---

## Italiano

Questa versione migliora i rapporti dei segnali, la gestione dell'audio ricevuto forte e la manipolazione CW. Comprende tutte le modifiche successive alla versione 1.0.1059.

### Ricezione FT8, FT4 e FT2

- Migliorata la stima SNR dei segnali FT8 più forti, misurando i messaggi accettati sull'audio ricevuto prima della sottrazione del segnale. La stima precedente rimane disponibile quando la nuova misura non è affidabile, anche per segnali deboli e condizioni di rumore incerte.
- Corretta la calibrazione SNR FT2 e i rapporti dei messaggi recuperati tramite accumulo tra periodi e media tradizionale. Per i messaggi recuperati il rapporto considera il periodo ricevuto più recente.
- Migliorati i rapporti FT4 e FT2 dei candidati recuperati o forzati e con intervalli di ricerca stretti, nei quali il fondo stimato poteva seguire il segnale e produrre valori artificialmente bassi come −26 dB.
- Corretta la validazione FT8 dei messaggi standard contenenti un nominativo con suffisso `/R`.
- Corretta la registrazione delle decodifiche native quando le due destinazioni ALL.TXT coincidono, evitando righe FT8 duplicate e preservando il modo decodificato e il formato canonico del messaggio.

### TCI ed elaborazione audio

- Limitati i campioni ricevuti via TCI prima della conversione a 16 bit e gestiti i valori non finiti. I valori fuori intervallo non vengono più convertiti in audio distorto tramite ritorno a fondo scala.
- Limitata l'uscita del filtro di decimazione quando l'elaborazione produce valori oltre l'intervallo a 16 bit.

### CW e keyer CAT Icom

- Aggiunta un'attesa dopo le sequenze di caratteri uniti Icom. Il carattere successivo viene inviato dopo la fine stimata della sequenza e il normale intervallo tra lettere. La modifica affronta le segnalazioni relative a caratteri speciali consecutivi e combinazioni come `&H`.
- Preservata la temporizzazione della coda di trasmissione ed evitati ritardi negativi dopo la scadenza del timer. La modifica è stata verificata con il controller software. Rimane necessaria la conferma su un IC-7100 fisico.

### Verifiche e download

I confronti locali A/B con segnali sintetici comprendono i rapporti FT8, FT4 e FT2, le ricerche strette, i segnali deboli, la media, l'accumulo e il solo rumore. Sono stati eseguiti anche i test del controller CW e della codifica CAT. Queste prove non sostituiscono le verifiche via radio o con apparati fisici.

Sono previsti pacchetti per Windows x64, macOS Apple Silicon e Intel, Linux x86_64 e aarch64. Pacchetti e checksum compaiono qui al termine delle rispettive compilazioni. GitHub mette inoltre a disposizione gli archivi del codice sorgente per questo tag.
