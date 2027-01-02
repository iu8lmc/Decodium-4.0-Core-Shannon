# Decodium waterfall e panadapter, prove A/B

A usa il commit `f2cc187fc` di Decodium 1.0.1027. B parte dalla stessa base e ottimizza la FFT diretta e il ripiego a texture colorata. Le prove grafiche usano i medesimi dati e controlli in A e B. I due ambienti di prova sono Apple M4 con Qt 6.11.2 su macOS e Intel HD 4000 con Qt 6.11.0 su Ubuntu.

Lo shader calcola la finestra Blackman–Harris una volta per gruppo di lavoro e riusa i campioni pesati per tutti i bin del gruppo. Il ripiego a texture colorata riutilizza la texture mentre immagine, riga di scrittura e dimensioni restano identiche, anche quando si aggiornano cursori ed etichette. Un nuovo frame, un cambio di palette o la ricostruzione della scena riattivano il caricamento quando i dati cambiano.

| Prova | A | B | Osservazione |
|---|---:|---:|---|
| FFT diretta, Apple M4 / Metal, mediana GPU | 0,6562 ms | 0,4212 ms | −35,8%, mediana di cinque sessioni |
| FFT diretta, Intel HD 4000 / Vulkan, mediana GPU | 1,9486 ms | 1,6326 ms | −16,2%, 144 frame per variante |
| FFT diretta, app Linux / Vulkan, intervallo medio tra frame | 19,42 ms | 19,36 ms | 917 blocchi PCM per sessione, desktop sbloccato |
| FFT diretta, app Linux / Vulkan, CPU cumulativa | 34,84 s | 34,97 s | Cadenza e CPU comparabili, sessioni di 66 secondi |
| Ripiego a texture colorata Vulkan, disegno medio | 6,436 ms | 5,395 ms | −16,2%, desktop Ubuntu |
| Ripiego a texture colorata Vulkan, ricaricamenti completi | 3.099 | 833 | −73,1%, su 3.099 operazioni di disegno per variante |
| Ripiego a texture colorata Vulkan, CPU cumulativa | 44,47 s | 37,56 s | −15,5%, sessioni di 66 secondi |
| Ripiego a texture colorata Vulkan, intervallo medio tra frame | 19,36 ms | 19,36 ms | Cadenza invariata |
| Ripiego software Linux, disegno medio | 2,995 ms | 2,101 ms | −29,8%, offscreen |
| Ripiego software Linux, ricaricamenti completi | 3.091 | 832 | −73,1%, per finestra di misura |
| Ripiego software Linux, CPU cumulativa | 18,00 s | 13,84 s | −23,1%, sessioni di 66 secondi |
| Ripiego software Linux, intervallo medio tra frame | 19,40 ms | 19,37 ms | Cadenza comparabile |
| Ripiego a texture colorata Metal, disegno medio | 3,026 ms | 2,613 ms | −14%, una coppia A/B desktop |
| Ripiego a texture colorata Metal, ricaricamenti completi | 2.815 | 832 | −70%, per finestra di misura |
| Ripiego a texture colorata Metal, CPU cumulativa | 23,15 s | 19,58 s | −15%, sessioni di 66 secondi |
| Ripiego a texture colorata Metal, intervallo medio tra frame | 21,30 ms | 21,42 ms | Cadenza comparabile |
| Ripiego software Mac, disegno medio | 1,524 ms | 1,229 ms | −19%, sequenza A–B–B–A offscreen |
| Ripiego software Mac, preparazione immagine | 0,502 ms | 0,143 ms | −72% |
| Ripiego software Mac, ricaricamenti completi | 3.043 | 832 | −73%, per finestra di misura |
| Ripiego software Mac, CPU cumulativa | 8,32 s | 7,11 s | −15%, sessioni di 66 secondi |
| Ripiego software Mac, memoria residente di picco | 168,54 MiB | 168,48 MiB | Sostanzialmente stabile |
| Ripiego software Mac, intervallo medio tra frame | 19,71 ms | 19,70 ms | Cadenza invariata |

Il tempo GPU è quello del banco dedicato, con aggiornamento del buffer e invio dei comandi. L'intervallo tra frame dell'app è misurato separatamente. Le misure di consumo riportano tempo CPU e memoria residente. I contatori delle texture riportano richieste al renderer. Due ripetizioni desktop Mac prive di metriche di disegno sono state scartate, poi il confronto è stato ripetuto offscreen. Su Linux i tempi dell'app si basano su una coppia A/B per percorso.

## Trasferimenti e tempi di disegno

Nel ripiego a texture colorata la superficie del waterfall è 1.200 × 480 pixel RGBA8. Ogni caricamento completo accoda a Qt 2.304.000 byte. Moltiplicando `texture_full_uploads` nei log `PANMETRIC paint` per questa dimensione si ricava il volume logico richiesto in ciascuna finestra di circa 60 secondi.

| Ripiego a texture colorata | Dati waterfall A | Dati waterfall B | Sincronizzazione Qt media A → B | Fase di disegno Qt media A → B |
|---|---:|---:|---:|---:|
| Metal | 6,04 GiB | 1,79 GiB | 3,04 → 2,62 ms | 1,26 → 0,98 ms |
| Vulkan | 6,65 GiB | 1,79 GiB | 6,46 → 5,42 ms | 1,01 → 0,59 ms |

I volumi riguardano il solo waterfall colorato e precedono l'accorpamento delle richieste nel renderer e nel driver. Le durate delle fasi provengono dai log `PANMETRIC qsg_phase` e sono misurate sul lato CPU. Nel percorso FFT diretto la quantità accodata per ogni elaborazione resta di 16.448 byte in entrambe le versioni, composta da 4.096 campioni `float` e 64 byte di parametri. Il log conferma il readback disattivato nel percorso normale. La somma esclude l'inizializzazione delle texture e non rappresenta una misura del traffico fisico CPU–GPU.

Nei test del ripiego colorato, gli intervalli osservati fra frame di almeno 80 ms sono due per variante su Metal e uno per variante su Vulkan. I massimi sono rispettivamente circa 1,35 s e 1,70 s e i massimi delle fasi mostrano un intervallo inattivo della stessa scala. I log aggregati preservano questi valori ma non consentono di ricavare i percentili o di attribuire i singoli intervalli alla modifica.

## Verifica su macOS e Linux

Con i binari finali su macOS coincidono 22 catture, fra Metal con FFT diretta (5), Metal con righe inviate dalla CPU (5), ripiego colorato Metal (5) e software offscreen (7, con avvolgimento dello storico e ripristino della scena). Il primo confronto Metal diretto era stato alterato dallo zoom e da un diverso numero di righe elaborate. Nel confronto ripetuto i controlli manuali del panadapter erano disabilitati, il test registrava per ogni cattura zoom e area visibile e i blocchi PCM erano distanziati di 160 ms. La cattura del cursore contiene 34 righe di waterfall per variante. In entrambi i binari l'immagine Metal diretta è rimasta identica dopo il comando di reset a ingresso fermo. Il banco shader verifica il reset della texture direttamente.

Il ricevitore legacy ha decodificato `CQ K1ABC FN42` a 14.075.500 Hz nei tre slot FT8 da BlackHole in entrambe le versioni, sia con Metal sia con il ripiego grafico software e FFT su CPU. La prova usa i binari finali e i cavi virtuali BlackHole. Il confronto verifica messaggio e frequenza per slot. Le stime di SNR variavano fra 1 e 3 dB.

I risultati della FFT coincidono nei test numerici su Metal e sulla GPU Intel via Vulkan, comprese le texture di spettro, storico, parametri e picco dopo avvolgimento e reset. Il percorso Vulkan software llvmpipe su Linux ha passato le stesse verifiche; il suo tempo non entra nel confronto hardware.

Su Linux le due build hanno superato i quattro CTest mirati a ripresa grafica, selezione del segnale e autoregolazione. Coincidono 33 catture dell'app, fra FFT diretta Vulkan (7), shader Vulkan con righe inviate dalla CPU (7), ripiego colorato Vulkan (7), rendering Qt software (7) e ripiego colorato OpenGL su GPU Intel (5). Il primo confronto Vulkan diretto aveva condizioni di esposizione diverse fra A e B. Ripetuto a desktop sbloccato, ha accettato gli stessi 153 blocchi PCM in entrambe le sessioni e dato sette immagini identiche.

## Verifica su Windows

Per Windows lo shader è stato generato anche in HLSL 5. Il banco di confronto è stato compilato e linkato come eseguibile Windows x86-64 da Linux con MinGW e Qt 6.11.0. `PanadapterItem.cpp` ha superato la compilazione sintattica MinGW sia nella versione A sia nella B, con gli header Qt Windows e i percorsi RHI/GPU abilitati. Il QSB candidato coincide byte per byte con quello incorporato nell'app. [Log e binario del banco](../build/visual-ab-evidence/windows-cross/).

I test Direct3D 11 e Direct3D 12 con WARP su Windows Server 2022 hanno selezionato Microsoft Basic Render Driver (`1414:008c`). Ciascuno ha verificato 16.855 bin con differenza A/B pari a 0,00000 dB. Le quattro texture coincidono a larghezze di 2.048 e 1.001 bin dopo l'avvolgimento dello storico e il reset del picco. Su 144 misure per variante, il tempo mediano del banco è sceso da 31,25 a 15,63 ms con Direct3D 11 e da 47,19 a 15,02 ms con Direct3D 12. Sono misure del banco eseguito sul renderer software. [Confronti Direct3D 11 e 12 WARP](https://github.com/elisir80/Decodium-4.0-Core-Shannon/actions/runs/47575296718).

Il branch `codex/panadapter-ab-windows` produce entrambe le versioni dell'app con lo stesso Qt, compilatore e librerie. La procedura riusa il pacchetto portatile per entrambe e archivia gli SHA-256. La build Windows ha recuperato Qt 6.11 dalla cache, ha superato la verifica dell'installazione e delle DLL e ha caricato il pacchetto A/B come artefatto di test. [Build e pacchetto A/B](https://github.com/elisir80/Decodium-4.0-Core-Shannon/actions/runs/47574999511/artifacts/15957537086).

Il laboratorio dell'app verifica l'API e l'adattatore effettivi nei test Direct3D 12, Direct3D 11 e WARP e raccoglie tempo CPU e picco di memoria residente del worker Windows. Le prove dell'app con una GPU Windows dedicata restano da eseguire.

Sul runner Windows Server 2022 l'app ha passato i confronti con WARP, WARP con texture colorata e Qt Software. Tutte le 21 catture coincidono, sette per percorso. I test WARP hanno selezionato Microsoft Basic Render Driver (`1414:008c`) e Qt Software ha usato il proprio renderer. I conteggi seguono due sessioni da 66 secondi per variante, in ordine A–B–B–A, con gli stessi segnali. [Prove dell'app Windows](https://github.com/elisir80/Decodium-4.0-Core-Shannon/actions/runs/47578460159).

| Percorso sul runner Windows | CPU cumulativa media A → B | Caricamenti completi medi A → B | Intervallo medio tra frame A → B |
|---|---:|---:|---:|
| WARP, shader palette predefinito | 84,36 → 86,61 s (+2,7%) | 6,5 → 4,0 | 18,88 → 18,88 ms |
| WARP, ripiego a texture colorata | 52,67 → 41,52 s (−21,2%) | 3.180,0 → 831,5 (−73,9%) | 18,82 → 18,79 ms |
| Qt Software | 6,89 → 4,43 s (−35,7%) | 3.185,0 → 830,5 (−73,9%) | 18,84 → 18,84 ms |

Nel percorso WARP con shader palette la CPU è risultata leggermente più alta, con tempi di disegno medi di 2,12 e 2,13 ms. Con texture colorata o Qt Software la CPU e il costo medio di disegno sono scesi. Il percorso dell'app con WARP disabilita la FFT GPU. I risultati numerici della FFT descritti sopra provengono dal banco separato.

## Evidenze e riproduzione

Le prove macOS sono in `build/visual-ab-baseline` e `build/visual-ab-candidate`. Le sessioni Metal del banco shader sono in `build/performance/panadapter-kernel-ab`. Le prove Linux, con hash dei binari e immagini, sono in `build/panadapter-linux-ab`. Il pacchetto, i log e le immagini Windows sono in `build/visual-ab-evidence/windows-warp`. [Comandi di riproduzione dell'app](../tests/tools/panadapter_render_lab.md) e [banco shader](../tests/tools/panadapter_shader_ab/README.md).
