# Decodium 4.0 — 1.0.1063

This release carries forward all fixes included in 1.0.1062 and updates Prime Monitor to show what each Prime technology contributed during the current session.

## Prime Monitor

- Adds a unified, filterable history for PrimeSync, PrimeSIC, PrimeLens, PrimeCooler and PrimeSNR. Select a technology from its dashboard row or the history buttons, then choose **Tutte** to return to all events.
- Records the decoded text, UTC slot, FT mode, SNR, DT, audio frequency and quality score for each applicable recovery. PrimeSNR entries show the report before and after the correction.
- Shows whether an FT8 message appeared in the receive list, was already present from the base pass, or has no matching entry yet. Receipt status can update when a late decode arrives.
- Includes FT2 and FT4 in PrimeSync history. Retains the latest 5,000 session events and does not import history from earlier runs.
- Makes Prime Monitor rows in the dashboard selectable to apply their corresponding history filter.

## Main toolbar

- Moves PrimeSync and Prime Advanced to their own row directly below ATU ON/OFF and PWR ON/OFF. Restores the full PrimeSync label while retaining the existing compact control styling.

## Verification

- Built and ran locally on Apple Silicon with Qt 6.11.3. Focused Prime Monitor C++ tests passed, including history filtering, event limits and receive reconciliation. The dashboard QML tests passed with all four supported Qt Quick control styles at 1x and 2x scaling.
- Exercised the toolbar placement in FT8, FT4 and FT2 and confirmed the toggles remain hidden in RTTY. The application UI was checked with an isolated synthetic receive signal. This does not substitute for on-air testing.
- Windows, macOS Apple Silicon, macOS Intel, Linux x86_64 and Linux aarch64 release builds are being produced by GitHub Actions. Their installers, images and checksums will appear as each runner completes.

---

# Decodium 4.0 — 1.0.1063

La versione include le correzioni della 1.0.1062 e aggiorna Prime Monitor per mostrare il contributo di ciascuna tecnologia Prime nella sessione corrente.

## Prime Monitor

- Aggiunge uno storico unico e filtrabile per PrimeSync, PrimeSIC, PrimeLens, PrimeCooler e PrimeSNR. Seleziona una tecnologia dalla relativa riga del riepilogo o dai pulsanti dello storico. **Tutte** ripristina la visualizzazione completa.
- Registra testo decodificato, slot UTC, modo FT, SNR, DT, frequenza audio e qualità per ogni recupero applicabile. Le righe PrimeSNR mostrano il rapporto prima e dopo la correzione.
- Indica se un messaggio FT8 è comparso nella lista RX, era già presente nel passaggio base oppure è ancora senza corrispondenza. Lo stato RX può aggiornarsi quando arriva una decodifica tardiva.
- Include FT2 e FT4 nello storico PrimeSync. Conserva gli ultimi 5.000 eventi della sessione e non importa lo storico delle sessioni precedenti.
- Rende selezionabili le righe Prime nel riepilogo, così da filtrare lo storico sulla tecnologia scelta.

## Barra principale

- Sposta PrimeSync e Prime Advanced su una riga dedicata sotto ATU ON/OFF e PWR ON/OFF. Ripristina la scritta PrimeSync completa mantenendo lo stile compatto dei controlli.

## Verifiche

- Compilazione ed esecuzione locali su Apple Silicon con Qt 6.11.3. Superati i test C++ mirati di Prime Monitor, compresi filtri dello storico, limite eventi e riconciliazione RX. Superati i test QML del riepilogo con tutti e quattro gli stili supportati da Qt Quick Controls a scala 1x e 2x.
- Verificata la posizione dei controlli in FT8, FT4 e FT2 e la loro assenza in RTTY. L'interfaccia è stata provata con un segnale RX sintetico isolato. Questa prova non sostituisce le verifiche via radio.
- GitHub Actions sta preparando le build Windows, macOS Apple Silicon, macOS Intel, Linux x86_64 e Linux aarch64. Installer, immagini e checksum saranno aggiunti al completamento dei rispettivi runner.
