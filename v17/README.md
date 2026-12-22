# IU8LMC PrimeSync V17
Estrarre in una cartella separata. Usare Python 3.14.4 senza -O e conservare PLAN.md byte per byte.
In un ambiente virtuale installare le dipendenze e verificare i risultati distribuiti.

    python -m pip install -r requirements.txt
    python verify.py

Per ripetere la simulazione eseguire in una copia:

    python optimize.py
    python study.py
    python verify.py

    python rotation.py
    python design.py
    python sensitivity.py
    python -c "import hashlib,pathlib; p=pathlib.Path; assert all(hashlib.sha256(p(r[66:]).read_bytes()).hexdigest()==r[:64] for r in p('SHA256SUMS').read_text().splitlines() if r.endswith('.csv'))"
    python package.py

optimize.py genera search.csv (H,C,D,P in percentuale, poi 23 differenze di conteggi rispetto al miglior riferimento e indicatori pareto e selected) e references.csv (conteggi di sviluppo per metodo). Dividere le differenze per 600 per ottenere punti percentuali. verify.py controlla anche lo SHA-256 di search.csv, conservare le terminazioni CRLF. study.py genera batches.csv (soglie e conteggi), summary.csv (probabilità e differenze V17 meno ciascun metodo in scala 0–1) e models.csv (pesi medi, ampiezza stimata media, errore quadratico medio). I risultati numerici possono variare tra piattaforme.

verify.py ricalcola le statistiche del profilo in memoria e controlla i divari sui conteggi originali. package.py utilizza rotation.py per generare profile.csv, con probabilità e divari riferimento meno metodo in scala 0–1, e rotation.png. I gruppi grid e intermediate contengono esclusivamente dati di validazione. Rigenera inoltre gli altri grafici, le tabelle, la nota HTML, il manifest e lo ZIP. Il testo interpretativo descrive la simulazione distribuita.




Le condizioni keep25, keep50 e keep75 sono prove aggiuntive nella sola validazione a -6 dB. La probabilità di conservare la pendenza è 0,25, 0,50 e 0,75 rispettivamente. Le righe di models.csv con queste etichette descrivono il comportamento del modello V17 che mantiene fisso il suo parametro a 0,50. I dati sono in summary.csv e batches.csv. Il profilo rotation.py mantiene le 43 condizioni storiche.

constraints.csv contiene H,C,D,P in percentuale e i margini di sviluppo in conteggi (dividere per 600 per punti percentuali). Il minimo determina la scelta, con spareggi da PLAN.md. design.py ricalcola validation.csv dai conteggi di validazione. observed_pct e limit_pct sono percentuali per independent e punti percentuali per worst_gap e range. Il margine è sempre in punti percentuali. passed vale 1 se il vincolo è rispettato.

Il riferimento è il massimo fra i 15 metodi fino a V15. V16 e V17 sono misurate separatamente. La griglia è centrata sui pesi V16 (30,45,20,5) con raggio 5 punti per componente e passo 1. sensitivity.py omette un lotto alla volta senza cambiare i pesi e scrive i tre margini in punti percentuali in sensitivity.csv. Analisi esplorativa aggiuntiva, esclusa dalla selezione e dai criteri di accettazione.
