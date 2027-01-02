"""Summarize paired stress CSVs and verify decoded rows across builds."""
import csv
from pathlib import Path
from statistics import mean, median
import sys


def load(folder):
    with (folder/'slots.csv').open() as f:
        rows = list(csv.DictReader(f))
    data = {(int(r['slot']),int(r['native'])):r for r in rows}
    if len(rows)!=20000 or len(data)!=20000:
        raise ValueError('Expected 10000 complete pairs')
    for key,r in data.items():
        for k in ('hit','other','unexpected','duplicate','us','cpu_ms_per_slot_in_batch'):
            r[k]=float(r[k])
    return [[data[i,m] for i in range(10000)] for m in range(2)]


def report(folder):
    data = load(folder)
    with (folder/'summary.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow('kind radius native trials target other unexpected duplicates cpu_mean_ms wall_median_ms wall_p95_ms wall_p99_ms'.split())
        for kind in ('all','noise','bursts','single','pair'):
            for radius in ('all','150','1300'):
                for mode,rows in enumerate(data):
                    a=[r for r in rows if kind in ('all',r['kind']) and radius in ('all',r['radius'])]
                    times=sorted(r['us']/1000 for r in a)
                    line=[kind,radius,mode,len(a),*[int(sum(r[k] for r in a)) for k in ('hit','other','unexpected','duplicate')],
                          round(mean(r['cpu_ms_per_slot_in_batch'] for r in a),3),round(median(times),3),
                          times[len(a)*95//100-1],times[len(a)*99//100-1]]
                    w.writerow(line)
                    if radius=='all':print(*line)
    for k in ('hit','other'):
        print(k,'gained/lost',sum(a[k]<b[k] for a,b in zip(*data)),sum(a[k]>b[k] for a,b in zip(*data)))


def decoded(path):
    return [[r for r in block.splitlines() if r.startswith('FT2 row:')]
            for block in path.read_text(errors='replace').split('decode start')[1:]]


folders=list(map(Path,sys.argv[1:]))
for folder in folders:
    report(folder)
if len(folders)==2:
    for mode in (0,1):
        changed=0
        for i in range(100):
            a,b=[decoded(f/f'{i:03}-{mode}.log') for f in folders]
            if len(a)!=100 or len(b)!=100:raise ValueError(i)
            changed+=sum(x!=y for x,y in zip(a,b))
        print('changed slots',mode,changed)
