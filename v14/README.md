# IU8LMC PrimeSync V14
Estrarre in una cartella separata. Usare Python 3.14.4 senza -O e conservare PLAN.md byte per byte.
In un ambiente virtuale installare le dipendenze e verificare i risultati distribuiti.

    python -m pip install -r requirements.txt
    python verify.py

Per ripetere la simulazione eseguire in una copia:

    python optimize.py
    python study.py
    python verify.py

    python rotation.py
    python -c "import hashlib,pathlib; p=pathlib.Path; assert all(hashlib.sha256(p(r[66:]).read_bytes()).hexdigest()==r[:64] for r in p('SHA256SUMS').read_text().splitlines() if r.endswith('.csv'))"
    python package.py

optimize.py genera search.csv (H,C,D,R in percentuale, poi 23 differenze di conteggi rispetto al miglior riferimento e indicatori pareto e selected) e references.csv (conteggi di sviluppo per metodo). Dividere le differenze per 600 per ottenere punti percentuali. verify.py controlla anche lo SHA-256 di search.csv, conservare le terminazioni CRLF. study.py genera batches.csv (soglie e conteggi), summary.csv (probabilità e differenze V14 meno ciascun metodo in scala 0–1) e models.csv (pesi medi, ampiezza stimata media, errore quadratico medio). I risultati numerici possono variare tra piattaforme.

verify.py ricalcola le statistiche del profilo in memoria e controlla i divari sui conteggi originali. package.py utilizza rotation.py per generare profile.csv, con probabilità e divari riferimento meno metodo in scala 0–1, e rotation.png. I gruppi grid e intermediate contengono esclusivamente dati di validazione. Rigenera inoltre gli altri grafici, le tabelle, la nota HTML, il manifest e lo ZIP. Il testo interpretativo descrive la simulazione distribuita.



