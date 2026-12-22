# IU8LMC PrimeSync V13
Estrarre in una cartella separata. Usare Python 3.14.4 senza -O e conservare PLAN.md byte per byte.
In un ambiente virtuale installare le dipendenze e verificare i risultati distribuiti.

    python -m pip install -r requirements.txt
    python verify.py

Per ripetere la simulazione eseguire in una copia:

    python optimize.py
    python study.py
    python verify.py
    python -c "import hashlib,pathlib; p=pathlib.Path; assert all(hashlib.sha256(p(r[66:]).read_bytes()).hexdigest()==r[:64] for r in p('SHA256SUMS').read_text().splitlines() if r.endswith('.csv'))"
    python package.py

optimize.py rigenera search.csv. H, C, D e R sono percentuali iniziali. zero, common, independent e high sono differenze di conteggi su 60000 prove rispetto a V6, V9, V10 e Max. Dividere per 600 per ottenere punti percentuali. pareto e selected indicano appartenenza alla frontiera e scelta finale. verify.py controlla anche lo SHA-256 della ricerca originale (CSV CRLF). study.py sovrascrive i tre CSV. I valori in virgola mobile possono variare tra piattaforme. batches.csv contiene conteggi e soglie, summary.csv riporta probabilità e differenze V13 meno ciascun metodo in scala 0–1. models.csv riporta i quattro pesi posteriori medi, la stima media di ampiezza e il suo errore quadratico medio per lotto e scenario a −6 dB. package.py rigenera grafico, tabelle, HTML, manifest e ZIP. Il commento scientifico si riferisce ai risultati distribuiti.


