"""PrimeSync V5 reduced, fixed-cell experiment. No Decodium dependencies."""
import csv
from pathlib import Path
import numpy as np
from scipy.stats import gamma, binomtest
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt

OUT=Path(__file__).resolve().parent
N=200_000
SEED=2107125
ALPHA=.01
LABELS=['Energy','Coherent','Fixed','V5']
def v5(p,s):
    i=np.maximum(p-s,0)/6
    w=.5+.5*s/(s+i+1e-30)
    return (1-w)*p+w*s

def scores(z):
    p=np.sum(abs(z)**2,axis=-1)
    s=abs(z.sum(axis=-1))**2/7
    return np.column_stack([x.sum(axis=1) for x in (p,s,(p+s)/2,v5(p,s))])

def sample(stream,db=None,ramp=0):
    rng=np.random.Generator(np.random.PCG64(np.random.SeedSequence([SEED,stream])))
    signal=0 if db is None else 10**(db/20)*np.exp(1j*ramp*np.arange(7))
    chunks=[]
    for _ in range(N//5000):
        x=rng.standard_normal((5000,3,7,2))
        chunks.append(scores((x[...,0]+1j*x[...,1])/np.sqrt(2)+signal))
    return np.vstack(chunks)

def main():
    c=np.linspace(0,1,1001)
    f=c+(1-c)**2/(2*(1+5*c))
    np.testing.assert_allclose(v5(np.ones_like(c),c),f)
    root=(np.sqrt(396)-11)/55
    assert abs(c[f.argmin()]-root)<.001
    np.testing.assert_allclose(scores(np.ones((1,3,7))),21)
    assert np.all(scores(np.zeros((1,3,7)))==0)
    cal=sample(0)
    th=np.quantile(cal,1-ALPHA,axis=0,method='higher')
    np.testing.assert_allclose(th[:2],gamma.ppf(.99,[21,3]),rtol=.015)
    rows=[]
    def evaluate(stream,db=None,ramp=0):
        hits=(sample(stream,db,ramp)>th).astype(int)
        for j,label in enumerate(LABELS):
            k=int(hits[:,j].sum())
            ci=binomtest(k,N).proportion_ci()
            diff=hits[:,3]-hits[:,j]
            delta=diff.mean()
            e=1.96*diff.std(ddof=1)/np.sqrt(N)
            rows.append([stream,db,ramp,label,th[j],k,N,k/N,ci.low,ci.high,
                         int((diff>0).sum()),int((diff<0).sum()),delta,delta-e,delta+e])
        return hits.mean(axis=0)
    fa=evaluate(1)
    assert np.all(abs(fa-ALPHA)<.0015)
    dbs=np.arange(-12,1,2)
    fig,axes=plt.subplots(1,3,figsize=(13,4),layout='constrained')
    axes[0].plot(c,f,color='#006b65',lw=2.5)
    axes[0].scatter([root],[v5(1,root)],color='#ce5327',zorder=3)
    axes[0].set(xlabel='Coherence fraction C',ylabel='Score / energy',title='A    Reduced V5 at fixed energy')
    for idx,ramp in enumerate([0,.5]):
        y=np.array([evaluate(2+idx*len(dbs)+i,int(db),ramp) for i,db in enumerate(dbs)])
        ax=axes[idx+1]
        for j,color in enumerate(['#475569','#006b65','#8246aa','#ce5327']):
            ax.plot(dbs,y[:,j],marker='os^D'[j],color=color,label=LABELS[j],ms=4)
        ax.set(xlabel='Per-symbol correlator SNR (dB)',ylabel='Detection probability',ylim=(0,1.02),
               title=['B    Aligned phase','C    Phase step 0.5 rad'][idx])
    for ax in axes: ax.grid(alpha=.22)
    axes[1].legend(frameon=False,fontsize=8)
    fig.savefig(OUT/'figure.png',dpi=190)
    with (OUT/'results.csv').open('w',newline='') as fp:
        w=csv.writer(fp)
        w.writerow('stream snr_db step_rad method threshold hits trials probability lo hi v5_only comparator_only v5_minus_method delta_lo delta_hi'.split())
        w.writerows(rows)
    print(root,v5(1,root),th,fa)
    for r in rows:
        if r[1]==-6:print(r[2:4],r[7],r[12:])
if __name__=='__main__':main()
