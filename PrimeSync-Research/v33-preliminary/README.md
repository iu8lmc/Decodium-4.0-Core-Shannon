# PrimeSync V33 — studio preliminare

## Risultato

Confronto appaiato tra decoder standard (`-1`), V26 e V31 su 72 messaggi FT8 sovrapposti a sei slot di ricezione archiviati, 12 messaggi per slot. Le SNR nominali sono bilanciate tra −12 e −32 dB. Per ogni messaggio il simulatore ha ricevuto uno scarto di frequenza uniforme in [−5, +5] Hz e un ritardo DT uniforme in [−0,3, +0,3] s, generati con NumPy seed 33001.

| SNR | Standard | V26 | V31 |
|---:|---:|---:|---:|
| −12 dB | 12/12 | 12/12 | 12/12 |
| −16 dB | 12/12 | 12/12 | 12/12 |
| −20 dB | 12/12 | 12/12 | 12/12 |
| −24 dB | 11/12 | 11/12 | 11/12 |
| −28 dB | 7/12 | 7/12 | 7/12 |
| −32 dB | 4/12 | 4/12 | 4/12 |
| **Totale** | **58/72 (80,6%)** | **58/72 (80,6%)** | **58/72 (80,6%)** |

Le 72 decisioni appaiate sono identiche tra le tre configurazioni: nessun guadagno o perdita di V26/V31 rispetto al decoder standard in questo campione. Timeout PrimeSync: zero in ciascuna esecuzione. Il risultato non dimostra equivalenza generale; il campione è piccolo e usa sei slot di fondo.

## Controlli

Sono stati inclusi un ulteriore slot radio senza iniezioni e due slot di rumore sintetico. Nelle esecuzioni sequenziali compaiono righe `a7` nei controlli dopo slot con segnali noti; i replay a freddo V33, avviati separatamente per ciascuna configurazione sui due slot di rumore, danno zero righe in tutti i casi. Le `a7` sono quindi escluse dalle rilevazioni primarie e non costituiscono recuperi validi. I log caldi e freddi completi sono conservati qui.

Il test varia DT e scarto di frequenza, che cambia l’evoluzione di fase durante la trasmissione. **Non randomizza la fase iniziale del simulatore**. La validazione di fase iniziale, più repliche indipendenti e registrazioni on-air con verità a terra restano aperte. `DECODIUM_FT8_PRIMESYNC_RIEMANN=0`: questa prova non valuta il contributo Riemann.

## Riproduzione nel clone locale

Dal clone isolato `output/work-1049`, con Python 3 e NumPy installati, avviare dalla directory `build_1049_release`:

```powershell
$env:PATH = 'C:\decodium-4.0\build_mingw64;' + $env:PATH
python ..\PrimeSync-Research\v33-preliminary\run.py
```

Il runner usa `prime31.exe`, `ft8sim.exe` e i campioni sorgente `prime27\*.pcm` presenti nel clone di lavoro. Riscrive i file in `build_1049_release\prime33`. Il manifest contiene SHA-256 dei nove PCM generati; `truth.csv` registra SNR, frequenza simulata e DT per ciascun messaggio. I log salvati sono gli output grezzi delle tre configurazioni.

## Artefatti

- `run.py`: runner del banco
- `manifest.csv`: hash e metadati dei PCM risultanti
- `truth.csv`: tabella dei 72 segnali iniettati
- `results.csv`: esito appaiato per ciascun decoder
- `-1.log`, `26.log`, `31.log`: log grezzi delle esecuzioni sequenziali
- `cold-standard.log`, `cold-26.log`, `cold-31.log`: replay a freddo dei due slot di rumore
