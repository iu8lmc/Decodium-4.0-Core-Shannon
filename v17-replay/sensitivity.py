"""Exploratory sensitivity of margins to omission of each paired batch."""
from study import D,steps,methods,B,N
from design import results
import csv
import numpy as np

def leave_one_out():
    v=np.zeros((B,len(steps)+1,len(methods)),dtype=np.int64)
    labels=steps+['independent']
    with (D/'batches.csv').open() as f:
        for r in csv.DictReader(f):
            if r['snr_db']=='-6' and r['step'] in labels:
                v[int(r['batch']),labels.index(r['step']),methods.index(r['method'])]=int(r['hits'])
    def margins(t,n):
        rates=t*(100/(n*N))
        ref=rates[:-1,:15].max(1)
        gap=(ref[:,None]-rates[:-1]).max(0)
        span=np.ptp(rates[:-1],axis=0)
        a,b,c=map(methods.index,['V13','V14','V17'])
        return [rates[-1,c]-max(rates[-1,a],rates[-1,b]+1.78),
                gap[b]+.5-gap[c],span[b]+.5-span[c]]
    all_hits=v.sum(0)
    np.testing.assert_allclose(margins(all_hits,B),[r[3] for r in results()],rtol=0,atol=1e-10)
    return np.array([margins(all_hits-v[i],B-1) for i in range(B)])

if __name__=='__main__':
    data=leave_one_out()
    with (D/'sensitivity.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow(['omitted_batch','recovery_pp','gap_pp','range_pp'])
        for i,row in enumerate(data):
            w.writerow([i,*row])
    print('Min, max and nonnegative count',data.min(0),data.max(0),(data>=0).sum(0))
    print('All constraints met',np.all(data>=0,1).sum())
