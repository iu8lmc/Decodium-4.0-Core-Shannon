"""Run from any directory. The CSVs are written next to this file."""
from pathlib import Path
from scipy.special import i0e
import numpy as np
from scipy.stats import t
import csv,hashlib
D=Path(__file__).parent.resolve()
B,N=20,10000
methods=['Energy','Coherent','Fixed','V5','V6','Max','V7','V8','V9']
cases=[('noise',None)]+[(r,s) for r in ['0','0.25','0.5','0.9','uniform','independent','random'] for s in range(-12,1,2)]

def v6(p,s):
    return np.logaddexp(s/2-np.log(2),p/8-7*np.log(8/7))-np.log(2)

slopes=np.arange(-4,5)/4
bank=np.exp(-1j*np.outer(np.arange(7),slopes))/np.sqrt(7)
grid=np.linspace(-1,1,17)
fine=np.exp(-1j*np.outer(np.arange(7),grid))
prior=np.full(17,.60/17)
prior[[0,8,16]]+=[.08,.24,.08]
A=10**(-6/20)

def posterior(logs,points):
    w=np.exp(logs-logs.max(axis=1,keepdims=True))
    return (w*points).sum(1)/w.sum(1)

def scores(z,truth=None,errors=None):
    p=(abs(z)**2).sum(-1)
    s=abs(z.sum(-1))**2/7
    w=.5+.5*s/(s+np.maximum(0,p-s)/6+1e-30)
    energy=(abs(z@bank)**2).sum(axis=1)
    peak=energy.max(axis=1)
    loglr=peak/2+np.log(np.exp((energy-peak[:,None])/2).mean(axis=1))-3*np.log(2)
    simple=[a.sum(1) for a in [p,s,(p+s)/2,(1-w)*p+w*s,v6(p,s)]]
    hybrid=np.logaddexp(simple[-1]+np.log(.4),loglr+np.log(.6))
    x=2*A*abs(z@fine)
    logs=(np.log(i0e(x))+x).sum(axis=1)+np.log(prior)
    if truth is not None:
        estimates=[slopes[energy.argmax(1)],posterior(energy/2,slopes),posterior(logs,grid)]
        errors.append([np.mean((e-truth)**2) for e in estimates])
    return np.column_stack(simple+[peak,loglr,hybrid,np.logaddexp.reduce(logs,axis=1)])

def draw(batch,index,n,errors=None):
    truth=None
    rng=np.random.default_rng(np.random.SeedSequence([921122026,batch,index]))
    def cn(k):
        x=rng.standard_normal((n,3,k,2))
        return (x[...,0]+1j*x[...,1])/np.sqrt(2)
    z=cn(7)
    if index:
        ramp,db=cases[index-1]
        if ramp!='noise':
            if ramp=='random':
                phi=rng.uniform(-np.pi,np.pi,z.shape)
            elif ramp in ('uniform','independent'):
                phi=rng.uniform(-1,1,(n,1 if ramp=='uniform' else 3,1))*np.arange(7)
            else:
                phi=float(ramp)*np.arange(7)
            if ramp=='uniform' and db==-6: truth=phi[:,0,1]
            z+=10**(db/20)*np.exp(1j*phi)
    return scores(z,truth,errors)

def summarize(a):
    rows=[]
    for i,(ramp,db) in enumerate(cases):
        for j,name in enumerate(methods):
            x=a[:,i,j]
            diff=a[:,i,-1]-x
            e=t.ppf(1-.05/6,B-1)*diff.std(ddof=1)/np.sqrt(B)
            rows.append([ramp,db,name,x.mean(),diff.mean(),diff.mean()-e,diff.mean()+e])
    with (D/'summary.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow('step snr_db method probability v9_delta lower upper'.split())
        w.writerows(rows)

def main():
    assert hashlib.sha256((D/'PLAN.md').read_bytes()).hexdigest()=='8c6dd453e8bebd0f3a2417ab6715c0311d883422f2bb47d0bb3b00b573043e77'
    errors=[]
    rates=np.empty((B,len(cases),len(methods)))
    with (D/'batches.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow('batch index step snr_db method threshold hits n'.split())
        for b in range(B):
            th=np.quantile(draw(b,0,50000),.99,axis=0,method='higher')
            for i,(ramp,db) in enumerate(cases):
                hits=(draw(b,i+1,N,errors)>th).sum(0)
                rates[b,i]=hits/N
                for j,name in enumerate(methods):
                    w.writerow([b,i+1,ramp,db,name,th[j],hits[j],N])
            f.flush()
    summarize(rates)
    np.savetxt(D/'mse.csv',errors,delimiter=',',header='Max,V7,V9',comments='')
if __name__=='__main__':main()

