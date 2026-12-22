# IU8LMC PrimeSync V19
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

optimize.py salva i risultati dei quattro gruppi. references.csv contiene i conteggi dei metodi di confronto. groups.csv contiene i conteggi per scenario e i tre margini in conteggi per gruppo (dividere per 600 per punti percentuali). group e candidate partono da zero, candidate è l’indice di riga dei dati di search.csv. Le colonne degli scenari in search.csv sono differenze di conteggi aggregate rispetto al miglior metodo fino a V15. selected e pooled identificano rispettivamente V19 e controllo. constraints.csv contiene i pesi e rho_pct in percentuale e i margini in conteggi equivalenti sull’aggregato (dividere per 2400). minimum è il minimo aggregato, robust_min include anche i quattro gruppi. Conservare PLAN.md e search.csv con terminazioni CRLF per i controlli SHA-256.

study.py salva batches.csv (soglie e conteggi), summary.csv (probabilità e differenze V19 meno ciascun metodo in scala 0–1) e models.csv (pesi medi, ampiezza stimata media, errore quadratico medio). keep25, keep50 e keep75 indicano la probabilità di conservazione della pendenza del segnale simulato, indipendente dal parametro del ricevitore. I risultati numerici possono variare tra piattaforme.

rotation.py genera profile.csv con probabilità e divari riferimento meno metodo in scala 0–1. I gruppi grid e intermediate contengono solo dati di validazione. design.py produce validation.csv con margini di accettazione in punti percentuali. sensitivity.py omette un lotto alla volta e scrive i margini in sensitivity.csv. Questa analisi esplorativa non modifica la scelta. package.py rigenera grafici, tabelle, HTML, manifest e ZIP. Il testo interpretativo descrive la simulazione distribuita.

