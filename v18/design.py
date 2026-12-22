"""Evaluate the frozen design constraints using integer counts."""
import csv
from collections import Counter
from study import D, steps, methods, B, N

def results(method='V18'):
    hits=Counter()
    with (D/'batches.csv').open() as f:
        for r in csv.DictReader(f):
            if r['snr_db']=='-6':
                hits[r['step'],r['method']]+=int(r['hits'])
    def stats(m):
        samples=[hits[s,m] for s in steps]
        gap=max(max(hits[s,j] for j in methods[:15])-hits[s,m] for s in steps)
        return hits['independent',m],gap,max(samples)-min(samples)
    base,gap,span=stats('V14')
    unit=B*N//100
    limits=[max(hits['independent','V13'],base+round(1.78*unit)),gap+unit//2,span+unit//2]
    rows=[]
    for label,sign,value,limit in zip(['independent','worst_gap','range'],[1,-1,-1],stats(method),limits):
        margin=sign*(value-limit)
        rows.append([label,value/unit,limit/unit,margin/unit,int(margin>=0)])
    return rows

if __name__=='__main__':
    with (D/'validation.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow(['metric','observed_pct','limit_pct','margin_pp','passed'])
        for row in results():
            w.writerow(row)
            print(*row)
