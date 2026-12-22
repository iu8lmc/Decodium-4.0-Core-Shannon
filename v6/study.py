"""Run from any directory. The CSVs are written next to this file."""
from pathlib import Path
import numpy as np
from scipy.stats import t
import csv,hashlib
D=Path(__file__).parent.resolve()
B,N=20,20000
methods=['Energy','Coherent','Fixed','V5','V6']
cases=[('noise',None),('mixture',None)]+[(r,s) for r in ['0','0.25','0.5','0.9','random'] for s in range(-12,1,2)]

def v6(p,s):
    return np.logaddexp(s/2-np.log(2),p/8-7*np.log(8/7))-np.log(2)

def scores(z):
    p=(abs(z)**2).sum(-1)
    s=abs(z.sum(-1))**2/7
    w=.5+.5*s/(s+np.maximum(0,p-s)/6+1e-30)
    return np.column_stack([a.sum(1) for a in [p,s,(p+s)/2,(1-w)*p+w*s,v6(p,s)]])

def draw(batch,index,n):
    rng=np.random.default_rng(np.random.SeedSequence([621122026,batch,index]))
    def cn(k):
        x=rng.standard_normal((n,3,k,2))
        return (x[...,0]+1j*x[...,1])/np.sqrt(2)
    z=cn(7)
    if index:
        ramp,db=cases[index-1]
        if ramp=='mixture':
            z+=np.where(rng.random((n,3,1))<.5,cn(1),cn(7))/np.sqrt(7)
        elif ramp!='noise':
            phi=rng.uniform(-np.pi,np.pi,z.shape) if ramp=='random' else float(ramp)*np.arange(7)
            z+=10**(db/20)*np.exp(1j*phi)
    return scores(z)

def summarize(a):
    rows=[]
    for i,(ramp,db) in enumerate(cases):
        for j,name in enumerate(methods):
            x=a[:,i,j]
            diff=a[:,i,-1]-x
            e=t.ppf(.9875,B-1)*diff.std(ddof=1)/np.sqrt(B)
            rows.append([ramp,db,name,x.mean(),diff.mean(),diff.mean()-e,diff.mean()+e])
    with (D/'summary.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow('step snr_db method probability v6_delta lower upper'.split())
        w.writerows(rows)

def main():
    assert hashlib.sha256((D/'PLAN.md').read_bytes()).hexdigest()=='779eee21cc437043fe487403f1dc390c0c70c725ef985a6940bb15666def9b65'
    rates=np.empty((B,len(cases),5))
    with (D/'batches.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow('batch index step snr_db method threshold hits n'.split())
        for b in range(B):
            th=np.quantile(draw(b,0,100000),.99,axis=0,method='higher')
            for i,(ramp,db) in enumerate(cases):
                hits=(draw(b,i+1,N)>th).sum(0)
                rates[b,i]=hits/N
                for j,name in enumerate(methods):
                    w.writerow([b,i+1,ramp,db,name,th[j],hits[j],N])
            f.flush()
    summarize(rates)
if __name__=='__main__':main()
