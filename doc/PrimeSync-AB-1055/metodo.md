# PrimeSync FT8 | A/B su WAV, 25 dicembre 2026

## Dati e versione
- https://ce3tsk.com/download/wav/ft8_onair_1h.zip e https://ce3tsk.com/download/wav/crowded_band.zip . Verificati 240 + 8 elementi contro SHA256SUMS. File FT8 PCM 16 bit mono, 12000 Hz, 180000 campioni. I WAV si scaricano alla fonte.
- Registrazioni a Santiago, 14.074 MHz, 27 agosto 2026, 16:57:00-17:56:45 UTC inclusi. I primi 40 slot sono inclusi nei 240. Il file crowded non ha orario reale assegnato nel test, nutc convenzionale 120000.
- Decodium 1.0.1055 IU8LMC, c395b9924d4d1751c8d72fc959d583369bfae89e, Release MinGW x64 -O3, Ryzen 9 5950X. Harness offline replay.cpp con oggetti del target test_ft8_mycall_ap (FT8DecodeWorker, decodedtext, librerie DSP). Un solo replay.exe in tutti i test, anche nel sottoprocesso --ft8-prime-retry. Nessuna modifica al decoder. La modifica QML locale non e' usata dal test. Non e' una misura della catena grafica multi-pass o del traffico live.
- Ogni WAV viene letto una sola volta per coppia e lo stesso PCM passato ai due processi nuovi, senza memoria degli slot precedenti. Alternanza OFF-ON sugli indici pari (da 0) e ON-OFF sui dispari, invertita nella replica. Unica variabile fra bracci DECODIUM_FT8_PRIMESYNC_V19=0/1. Nessuna normalizzazione del segnale.
- Depth 4, nfa 50, nfb 3650 Hz, RX e TX 1500 Hz, mycall IU8LMC, mygrid non usato (nessun campo mygrid in DecodeRequest), hiscall e hisgrid vuoti. AP e AP MyCall spenti. 1 thread per decode, 1 ciclo, nzhsym 50, ncandthin 30, subpass off, audio completo trattato come fresco, ldiskdat=0. Nessuna variabile del decoder modificata tra le coppie.
- Limite totale impostato 7000 ms, ON riserva 530 ms per il retry (500 ms massimi e 30 ms di margine) sottratti alla prima fase come previsto dalla build. Costas 3-1-4-0-6-5-2 invariata. Filtro 6..21 inclusi, fino a 48 tentativi. I tempi nei CSV sono quelli osservati, con piu' coppie eseguite in parallelo.
- Unita' di conteggio = testo del messaggio per singolo slot, spazi uniformati. Stesso testo su slot diversi conta piu' volte. Frequenza e SNR sono attributi. Il campo PrimeSync viene dal segnale primeRecovery, non dal confronto. Le parentesi <...> identificano nominativi irrisolti. La replica confronta insiemi (slot, modo, messaggio), non tempi o bit dei CSV.
- Per crowded confronto testuale con ft8_full_band_truth.tsv. Secondo https://ce3tsk.com/download/wav/bench/jtdxbench.py (truth_set), FT8 ha un riferimento corroborato, non esaustivo. Fuori elenco = potenziali phantom. Sui WAV reali nessun manifest. Il beneficio sul conteggio non prova la correttezza dei messaggi.
- https://ce3tsk.com/download/wav/README.md riporta prove pubbliche a 12 thread con parametri diversi. Non sono un controllo A/B con questa build.

## Riproduzione
Configurare la stessa revisione con CMake Release Ninja, compilare test_ft8_mycall_ap. In build/ab collocare questi script. build.cmd si esegue dalla directory build con lo stesso ambiente MinGW e i percorsi locali adattati al proprio checkout. Estrae le opzioni dalla build del test e sostituisce solo l'oggetto del main del test con replay.obj. Estrarre le cartelle dei WAV in build/ab, verificando SHA256SUMS prima del replay. Da build/ab con MinGW e Qt sul PATH eseguire in ordine:

    python run.py 0 40 main 6
    python run.py 240 241 main 1
    python run.py 40 240 main 9
    python run.py 0 241 repeat 8
    python summary.py main
    python summary.py repeat
    python report.py

La prima coppia crowded e' stata eseguita contemporaneamente ai primi 40 slot. SHA256.txt elenca anche gli hash locali dei due archivi originali e del binario replay.exe, non inclusi nel pacchetto. I file txt nelle due serie sono gli output grezzi. Gli orari di esecuzione locali nei log non indicano lo slot UTC.
