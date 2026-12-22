"""Run from any directory. The CSVs are written next to this file."""
from pathlib import Path
from scipy.special import i0e
import numpy as np
from scipy.stats import t
import csv,hashlib
D=Path(__file__).parent.resolve()
B,N=20,10000
methods=['Energy','Coherent','Fixed','V5','V6','Max','V7','V8','V9','V10']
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

weights=np.ones(17)/16
weights[[0,-1]]*=.5

def combine(block):
    common=np.logaddexp.reduce(block.sum(1)+np.log(prior),axis=1)
    peak=block.max(axis=2)
    separate=(peak+np.log((np.exp(block-peak[:,:,None])*weights).sum(2))).sum(1)
    mix=np.logaddexp(common+np.log(.55),separate+np.log(.45))
    return common,mix,np.exp(separate+np.log(.45)-mix)

def scores(z,scenario=None,diagnostics=None):
    p=(abs(z)**2).sum(-1)
    s=abs(z.sum(-1))**2/7
    w=.5+.5*s/(s+np.maximum(0,p-s)/6+1e-30)
    energy=(abs(z@bank)**2).sum(axis=1)
    peak=energy.max(axis=1)
    loglr=peak/2+np.log(np.exp((energy-peak[:,None])/2).mean(axis=1))-3*np.log(2)
    simple=[a.sum(1) for a in [p,s,(p+s)/2,(1-w)*p+w*s,v6(p,s)]]
    hybrid=np.logaddexp(simple[-1]+np.log(.4),loglr+np.log(.6))
    x=2*A*abs(z@fine)
    common,mix,prob=combine(np.log(i0e(x))+x)
    if scenario is not None and diagnostics is not None:
        diagnostics.append([scenario,prob.mean(),(prob>.5).mean()])
    return np.column_stack(simple+[peak,loglr,hybrid,common,mix])

def draw(batch,index,n,diagnostics=None):
    scenario=None
    rng=np.random.default_rng(np.random.SeedSequence([1021122026,batch,index]))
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
            if ramp in ('uniform','independent') and db==-6: scenario=ramp
            z+=10**(db/20)*np.exp(1j*phi)
    return scores(z,scenario,diagnostics)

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
        w.writerow('step snr_db method probability v10_delta lower upper'.split())
        w.writerows(rows)

def main():
    assert hashlib.sha256((D/'PLAN.md').read_bytes()).hexdigest()=='ff7d6232a553f35d4d870ab2cc3c8f8cb94076223b5a9b1fa3d504c0a54c2067'
    diagnostics=[]
    rates=np.empty((B,len(cases),len(methods)))
    with (D/'batches.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow('batch index step snr_db method threshold hits n'.split())
        for b in range(B):
            th=np.quantile(draw(b,0,50000),.99,axis=0,method='higher')
            for i,(ramp,db) in enumerate(cases):
                hits=(draw(b,i+1,N,diagnostics)>th).sum(0)
                rates[b,i]=hits/N
                for j,name in enumerate(methods):
                    w.writerow([b,i+1,ramp,db,name,th[j],hits[j],N])
            f.flush()
    summarize(rates)
    with (D/'models.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow(['batch','step','mean_independent','above_half'])
        for i,row in enumerate(diagnostics):
            w.writerow([i//2,*row])
if __name__=='__main__':main()
