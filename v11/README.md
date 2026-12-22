# IU8LMC PrimeSync V11
Estrarre in una cartella separata. Usare Python 3.14.4 senza -O e conservare PLAN.md byte per byte.
In un ambiente virtuale installare le dipendenze e verificare i risultati distribuiti.

    python -m pip install -r requirements.txt
    python verify.py

Per ripetere la simulazione eseguire in una copia:

    python study.py
    python verify.py
    python -c "import hashlib,pathlib; p=pathlib.Path; assert all(hashlib.sha256(p(r[66:]).read_bytes()).hexdigest()==r[:64] for r in p('SHA256SUMS').read_text().splitlines() if r.endswith('.csv'))"
    python package.py

study.py sovrascrive i tre CSV. I valori in virgola mobile possono variare tra piattaforme. batches.csv contiene conteggi e soglie, summary.csv riporta probabilità e differenze V11 meno ciascun metodo in scala 0–1. models.csv riporta i tre pesi posteriori medi, la stima media di ampiezza e il suo errore quadratico medio per lotto e scenario a −6 dB. package.py rigenera grafico, tabelle, HTML, manifest e ZIP. Il commento scientifico si riferisce ai risultati distribuiti.


