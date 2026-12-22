"""Run from any directory. The CSVs are written next to this file."""
from pathlib import Path
from scipy.special import i0e
import numpy as np
from scipy.stats import t
import csv,hashlib
D=Path(__file__).parent.resolve()
B,N=30,10000
methods=['Energy','Coherent','Fixed','V5','V6','Max','V7','V8','V9','V10','V11','V12','V13','V14','V15','V16','V17','V18','Pooled','V19']
cases=[('noise',None)]+[(r,s) for r in ['0','0.25','0.5','0.9','uniform','independent','random'] for s in range(-12,1,2)]

steps=[format(i/20,'g') for i in range(-20,21)]
cases.extend([(r,-6) for r in steps if (r,-6) not in cases])

partial_steps=['keep25','keep50','keep75']
cases.extend((r,-6) for r in partial_steps)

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

amplitudes=10.**(np.array([-9.,-6.,-3.])/20)
shared=np.full(17,.8/17)
shared[[0,-1]]+=.1

def evidence_for(radius):
    # Positive likelihoods for the bounded dynamic range of this simulation.
    from scipy.special import i0
    evidence=[]
    for a,p in zip(amplitudes,[.25,.5,.25]):
        f=i0(2*a*radius)
        prod=f.prod(1)
        aligned=prod[:,8]
        common=(prod*shared).sum(1)
        means=(f*weights).sum(2)
        independent=means.prod(1)
        # Sum over the four persistence/reset histories at rho = 1/2.
        pair01=(f[:,0]*f[:,1]*weights).sum(1)
        pair12=(f[:,1]*f[:,2]*weights).sum(1)
        both=(prod*weights).sum(1)
        one=pair01*means[:,2]+means[:,0]*pair12
        partial=(both+one+independent)/4
        high=prod[:,[0,1,15,16]].mean(1)
        evidence.append(p*np.exp(-21*a*a)*np.column_stack([aligned,common,independent,partial,high,both,one]))
    return np.stack(evidence,axis=1)

def markov(parts,rho):
    return rho**2*parts[...,5]+rho*(1-rho)*parts[...,6]+(1-rho)**2*parts[...,2]

def adaptive(radius,prior_model=(.24,.40,.36),rho=None):
    evidence=evidence_for(radius)
    if rho is not None: evidence[:,:,3]=markov(evidence,rho)
    joint=evidence[:,:,:len(prior_model)]*np.array(prior_model)
    total=joint.sum((1,2))
    model=joint.sum(1)/total[:,None]
    estimate=(joint.sum(2)*amplitudes).sum(1)/total
    return np.log(total),model,estimate,evidence.sum(1)

def scores(z,scenario=None,diagnostics=None,choice=None):
    p=(abs(z)**2).sum(-1)
    s=abs(z.sum(-1))**2/7
    w=.5+.5*s/(s+np.maximum(0,p-s)/6+1e-30)
    energy=(abs(z@bank)**2).sum(axis=1)
    peak=energy.max(axis=1)
    loglr=peak/2+np.log(np.exp((energy-peak[:,None])/2).mean(axis=1))-3*np.log(2)
    simple=[a.sum(1) for a in [p,s,(p+s)/2,(1-w)*p+w*s,v6(p,s)]]
    hybrid=np.logaddexp(simple[-1]+np.log(.4),loglr+np.log(.6))
    radius=abs(z@fine)
    x=2*A*radius
    score,model,estimate,components=adaptive(radius)
    common,mix,prob=combine(np.log(i0e(x))+x)
    base=np.column_stack(simple+[peak,loglr,hybrid,common,mix,score])
    score12=np.log((components[:,:3]*[.35,.30,.35]).sum(1))
    base=np.column_stack([base,score12])
    base=np.column_stack([base,np.log((components[:,[0,1,2,4]]*[.40,.05,.30,.25]).sum(1))])
    raw=components
    components=components[:,:4]
    base=np.column_stack([base,np.log((components*[.35,.60,.05,0]).sum(1))])
    base=np.column_stack([base,np.log((components*[.30,.30,.10,.30]).sum(1))])
    base=np.column_stack([base,np.log((components*[.30,.45,.20,.05]).sum(1))])
    base=np.column_stack([base,np.log((components*[.31,.47,.16,.06]).sum(1))])
    base=np.column_stack([base,np.log((components[:,:3]*[.31,.49,.17]).sum(1)+.03*markov(raw,.40))])
    if choice is None:
        return base,raw
    robust,pooled=choice
    w,rho=robust[:4],robust[4]
    control=np.log((components[:,:3]*pooled[:3]).sum(1)+pooled[3]*markov(raw,pooled[4]))
    score19=np.log((components[:,:3]*w[:3]).sum(1)+w[3]*markov(raw,rho))
    if scenario is not None and diagnostics is not None:
        _,model,estimate,_=adaptive(radius,w,rho)
        diagnostics.append([scenario,*model.mean(0),estimate.mean(),np.mean((estimate-A)**2)])
    return np.column_stack([base,control,score19])

def draw(batch,index,n,diagnostics=None,seed=192,choice=None):
    scenario=None
    rng=np.random.default_rng(np.random.SeedSequence([seed,batch,index]))
    def cn(k):
        x=rng.standard_normal((n,3,k,2))
        return (x[...,0]+1j*x[...,1])/np.sqrt(2)
    z=cn(7)
    if index:
        ramp,db=cases[index-1]
        if ramp!='noise':
            if ramp=='random':
                phi=rng.uniform(-np.pi,np.pi,z.shape)
            elif ramp in partial_steps:
                rho=int(ramp[4:])/100
                slopes_draw=rng.uniform(-1,1,(n,3,1))
                for b in (1,2):
                    keep=rng.random(n)<rho
                    slopes_draw[keep,b]=slopes_draw[keep,b-1]
                phi=slopes_draw*np.arange(7)
            elif ramp in ('uniform','independent'):
                phi=rng.uniform(-1,1,(n,1 if ramp=='uniform' else 3,1))*np.arange(7)
            else:
                phi=float(ramp)*np.arange(7)
            if ramp in ('0','0.9','uniform','independent',*partial_steps) and db==-6: scenario=ramp
            z+=10**(db/20)*np.exp(1j*phi)
    return scores(z,scenario,diagnostics,choice)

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
        w.writerow('step snr_db method probability v19_delta lower upper'.split())
        w.writerows(rows)

def main():
    assert hashlib.sha256((D/'PLAN.md').read_bytes()).hexdigest()=='c18895b573d99a762bdb308332a30200c854bd0511b2a2a1a3c62d11030984ed'
    from optimize import frozen
    choice=frozen()
    diagnostics=[]
    rates=np.empty((B,len(cases),len(methods)))
    with (D/'batches.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow('batch index step snr_db method threshold hits n'.split())
        for b in range(B):
            th=np.quantile(draw(b,0,50000,choice=choice),.99,axis=0,method='higher')
            for i,(ramp,db) in enumerate(cases):
                hits=(draw(b,i+1,N,diagnostics,choice=choice)>th).sum(0)
                rates[b,i]=hits/N
                for j,name in enumerate(methods):
                    w.writerow([b,i+1,ramp,db,name,th[j],hits[j],N])
            f.flush()
    summarize(rates)
    with (D/'models.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow(['batch','step','aligned','common','independent','partial','amplitude','mse'])
        for i,row in enumerate(diagnostics):
            w.writerow([i//7,*row])
if __name__=='__main__':main()
