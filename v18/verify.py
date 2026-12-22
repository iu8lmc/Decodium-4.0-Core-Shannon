import numpy as np,csv,math
from scipy.stats import ncx2,t
from study import D,cases,methods,B,N,scores as compute,v6
from optimize import frozen
import hashlib
assert hashlib.sha256((D/'search.csv').read_bytes()).hexdigest()=='434b2a57c7292e2a90f0a535754530119658899a68f33e345a92cfc99c52e8d3'
search=np.loadtxt(D/'search.csv',delimiter=',',skiprows=1,dtype=int)
from itertools import product
expected_grid={(31+h,47+c,16+d,6+p,r) for h,c,d,p in product(range(-3,4),repeat=4) if h+c+d+p==0 for r in (10,25,40,50,60,75,90)}
assert search.shape==(len(expected_grid),30)
assert set(map(tuple,search[:,:5]))==expected_grid
for row in search:
    gaps=search[:,5:28]-row[5:28]
    assert row[28]==int(not np.any((gaps.min(1)>=0)&(gaps.max(1)>0)))
from study import steps
from optimize import targets
assert len(steps)==41 and len(set(cases))==90
assert len(targets)==23 and not set(steps[1::2]).intersection(targets)
refs=list(csv.DictReader((D/'references.csv').open()))
assert [r['step'] for r in refs]==targets
for weights0,m in [([31,47,16,6,50],'V17')]:
    v=search[(search[:,:5]==weights0).all(1)][0,5:28]
    np.testing.assert_equal(v,[int(r[m])-max(int(r[j]) for j in methods[:15]) for r in refs])
slacks=np.loadtxt(D/'constraints.csv',delimiter=',',dtype=int,skiprows=1)
assert slacks.shape==(len(expected_grid),9)
top=[max(int(r[j]) for j in methods[:15]) for r in refs]
v14=[int(r['V14']) for r in refs]
def span(values): return max(values)-min(values)
def gap(values): return max(a-b for a,b in zip(top[:21],values))
def check(row):
    counts=[int(a+b) for a,b in zip(top,row[5:28])]
    a=min(counts[-1]-int(refs[-1]['V13']),counts[-1]-v14[-1]-1068)
    b=gap(v14)+300-gap(counts)
    c=span(v14[:21])+300-span(counts[:21])
    return [*row[:5],a,b,c,min(a,b,c)]
np.testing.assert_equal(slacks,[check(r) for r in search])
winner=sorted(search,key=lambda r:(-check(r)[8],-check(r)[5],-sum(r[5:28]),r[0],r[1],r[2],r[4]))[0]
assert winner[29]==1 and search[:,29].sum()==1
choice=frozen()
np.testing.assert_equal(choice,winner[:5]/100)
def scores(z):
    return compute(z,choice=choice)
rng=np.random.default_rng(814)
z=rng.normal(size=(500,3,7))+1j*rng.normal(size=(500,3,7))
def ratio(c):
    return np.einsum('...i,ij,...j->...',z.conj(),np.eye(7)-np.linalg.inv(c),z).real-np.linalg.slogdet(c)[1]
ratios=[]
for omega in np.linspace(-1,1,9):
    u=np.exp(1j*omega*np.arange(7))/np.sqrt(7)
    ratios.append(ratio(np.eye(7)+np.outer(u,u.conj())).sum(1))
ref=np.logaddexp.reduce(ratios,axis=0)-np.log(9)
np.testing.assert_allclose(scores(z)[:,6],ref,rtol=0,atol=1e-12)
u0=np.ones(7)/np.sqrt(7)
a=ratio(np.eye(7)+np.outer(u0,u0))
b=ratio(np.eye(7)*8/7)
r6=(np.logaddexp(a,b)-np.log(2)).sum(1)
np.testing.assert_allclose(scores(z)[:,4],r6,rtol=0,atol=1e-12)
np.testing.assert_allclose(scores(z)[:,7],np.log(.4*np.exp(r6)+.6*np.exp(ref)),rtol=0,atol=1e-12)
np.testing.assert_allclose(scores(z.conj()),scores(z),atol=1e-12)
np.testing.assert_allclose(scores(z*np.exp(1j*rng.normal(size=(500,3,1)))),scores(z),atol=1e-12)
# Independent evaluation via angular integration on the complex plane
from study import combine
phases=np.exp(2j*np.pi*np.arange(128)/128)
points=np.arange(-8,9)/8
terms=[]
blocks=[]
for k,w in enumerate(points):
    projection=np.einsum('ijk,k->ij',z,np.exp(-1j*np.arange(7)*w))
    integral=np.exp(2*10**(-.3)*(projection[:,:,None]*phases).real).mean(2)
    blocks.append(integral)
    terms.append(integral.prod(1)*(.6/17+(.24 if k==8 else .08 if k in (0,16) else 0)))
terms=np.array(terms).T
np.testing.assert_allclose(scores(z)[:,8],np.log(terms.sum(1)),rtol=0,atol=1e-12)
blocks=np.stack(blocks,axis=2)
independent=np.trapezoid(blocks,points,axis=2).prod(1)/8
total=.55*terms.sum(1)+.45*independent
np.testing.assert_allclose(scores(z)[:,9],np.log(total),rtol=0,atol=1e-12)
np.testing.assert_allclose(combine(np.log(blocks))[2],.45*independent/total,rtol=0,atol=1e-12)
# Independent integration, with a different order of marginalization.
from study import adaptive
radii=abs(np.einsum('ijk,kw->ijw',z,np.exp(-1j*np.outer(np.arange(7),points))))
ref=np.zeros((len(z),3))
moment12=np.zeros(len(z))
ref13=np.zeros((len(z),4))
moment13=np.zeros(len(z))
ref14=np.zeros((len(z),4))
moment14=np.zeros(len(z))
ref15=np.zeros((len(z),4))
moment15=np.zeros(len(z))
ref16=np.zeros((len(z),4))
moment16=np.zeros(len(z))
ref17=np.zeros((len(z),4))
moment17=np.zeros(len(z))
ref18=np.zeros((len(z),4))
moment18=np.zeros(len(z))
fixed50=np.zeros(len(z))
moment=np.zeros(len(z))
for db,weight in [(-9,.25),(-6,.5),(-3,.25)]:
    a=10**(db/20)
    f=np.exp(2*a*radii[...,None]*phases.real-7*a*a).mean(-1)
    product=f.prod(1)
    aligned=product[:,8]
    common=.8*product.mean(1)+.1*(product[:,0]+product[:,-1])
    independent=np.trapezoid(f,points,axis=2).prod(1)/8
    part=weight*np.column_stack([.24*aligned,.40*common,.36*independent])
    ref+=part
    high=product[:,np.abs(points)>=.875].mean(1)
    terms14=weight*np.column_stack([aligned,common,independent,high])
    part13=terms14*[.40,.05,.30,.25]
    ref14+=terms14*[.35,.60,.05,0]
    moment14+=a*(terms14*[.35,.60,.05,0]).sum(1)
    # Forward recursion with explicit transition matrix.
    q=np.array([1]+[2]*15+[1])/32
    transition=.5*np.eye(17)+.5*q[None,:]
    forward=f[:,0]*q
    for b in (1,2):
        forward=(forward@transition)*f[:,b]
    terms16=weight*np.column_stack([aligned,common,independent,forward.sum(1)])
    part15=terms16*[.30,.30,.10,.30]
    ref16+=terms16*[.30,.45,.20,.05]
    moment16+=a*(terms16*[.30,.45,.20,.05]).sum(1)
    ref17+=terms16*[.31,.47,.16,.06]
    moment17+=a*(terms16*[.31,.47,.16,.06]).sum(1)
    fixed50+=(terms16*choice[:4]).sum(1)
    trans18=choice[4]*np.eye(17)+(1-choice[4])*q[None,:]
    forward=f[:,0]*q
    for b in (1,2):
        forward=(forward@trans18)*f[:,b]
    part18=weight*np.column_stack([aligned,common,independent,forward.sum(1)])*choice[:4]
    ref18+=part18
    moment18+=a*part18.sum(1)
    ref15+=part15
    moment15+=a*part15.sum(1)
    ref13+=part13
    moment13+=a*part13.sum(1)
    moment12+=a*(part/[.24,.40,.36]*[.35,.30,.35]).sum(1)
    moment+=a*part.sum(1)
total=ref.sum(1)
_,models,estimate,_=adaptive(radii)
np.testing.assert_allclose(scores(z)[:,10],np.log(total),rtol=0,atol=1e-12)
np.testing.assert_allclose(models,ref/total[:,None],rtol=0,atol=1e-12)
np.testing.assert_allclose(estimate,moment/total,rtol=0,atol=1e-12)
ref12=ref/[.24,.40,.36]*[.35,.30,.35]
total12=ref12.sum(1)
np.testing.assert_allclose(scores(z)[:,11],np.log(total12),rtol=0,atol=1e-12)
_,m12,a12,_=adaptive(radii,[.35,.30,.35])
np.testing.assert_allclose(m12,ref12/total12[:,None],rtol=0,atol=1e-12)
np.testing.assert_allclose(a12,moment12/total12,rtol=0,atol=1e-12)
total13=ref13.sum(1)
np.testing.assert_allclose(scores(z)[:,12],np.log(total13),rtol=0,atol=1e-12)
_,m13,a13,_=adaptive(radii,[.40,.05,.30,0,.25])
np.testing.assert_allclose(m13[:,[0,1,2,4]],ref13/total13[:,None],rtol=0,atol=1e-12)
np.testing.assert_allclose(a13,moment13/total13,rtol=0,atol=1e-12)
total14=ref14.sum(1)
np.testing.assert_allclose(scores(z)[:,13],np.log(total14),rtol=0,atol=1e-12)
_,m14,a14,_=adaptive(radii,[.35,.60,.05,0])
np.testing.assert_allclose(m14,ref14/total14[:,None],rtol=0,atol=1e-12)
np.testing.assert_allclose(a14,moment14/total14,rtol=0,atol=1e-12)
total15=ref15.sum(1)
np.testing.assert_allclose(scores(z)[:,14],np.log(total15),rtol=0,atol=1e-12)
_,m15,a15,_=adaptive(radii,[.30,.30,.10,.30])
np.testing.assert_allclose(m15,ref15/total15[:,None],rtol=0,atol=1e-12)
np.testing.assert_allclose(a15,moment15/total15,rtol=0,atol=1e-12)
total16=ref16.sum(1)
np.testing.assert_allclose(scores(z)[:,15],np.log(total16),rtol=0,atol=1e-12)
_,m16,a16,_=adaptive(radii,[.30,.45,.20,.05])
np.testing.assert_allclose(m16,ref16/total16[:,None],rtol=0,atol=1e-12)
np.testing.assert_allclose(a16,moment16/total16,rtol=0,atol=1e-12)
total17=ref17.sum(1)
np.testing.assert_allclose(scores(z)[:,16],np.log(total17),rtol=0,atol=1e-12)
_,m17,a17,_=adaptive(radii,[.31,.47,.16,.06])
np.testing.assert_allclose(m17,ref17/total17[:,None],rtol=0,atol=1e-12)
np.testing.assert_allclose(a17,moment17/total17,rtol=0,atol=1e-12)
total18=ref18.sum(1)
np.testing.assert_allclose(scores(z)[:,17],np.log(fixed50),rtol=0,atol=1e-12)
np.testing.assert_allclose(scores(z)[:,18],np.log(total18),rtol=0,atol=1e-12)
_,m18,a18,_=adaptive(radii,choice[:4],choice[4])
np.testing.assert_allclose(m18,ref18/total18[:,None],rtol=0,atol=1e-12)
np.testing.assert_allclose(a18,moment18/total18,rtol=0,atol=1e-12)
from optimize import projection,grid
_,raw=compute(z[:20])
for rho in np.unique(grid[:,4]):
    mask=grid[:,4]==rho
    direct=adaptive(radii[:20],choice[:4],rho/100)[3][:,:4]@grid[mask,:4].T
    test=raw[:20,[0,1,2,5,6]]@projection[mask].T
    np.testing.assert_allclose(direct,test,rtol=1e-11,atol=1e-12)
diagnostics=list(csv.DictReader((D/'models.csv').open()))
assert len(diagnostics)==210
for i,r in enumerate(diagnostics):
    assert int(r['batch'])==i//7 and r['step']==('0','0.9','uniform','independent','keep25','keep50','keep75')[i%7]
    p=[float(r[k]) for k in ('aligned','common','independent','partial')]
    assert min(p)>=0 and abs(sum(p)-1)<1e-12
    assert 10**(-9/20)<=float(r['amplitude'])<=10**(-3/20)
    assert (float(r['amplitude'])-10**(-6/20))**2<=float(r['mse'])<.05
rows=list(csv.DictReader((D/'batches.csv').open()))
summary=list(csv.DictReader((D/'summary.csv').open()))
assert len(rows)==51300 and len(summary)==1710
zs=[]
for i,(step,db) in enumerate(cases):
    for j,m in enumerate(methods):
        v=rows[i*19+j::1710]
        assert [int(r['batch']) for r in v]==list(range(B))
        assert all(r['method']==m and int(r['index'])==i+1 and int(r['n'])==N for r in v)
        x=np.array([int(r['hits'])/N for r in v])
        dif=np.array([int(r['hits'])/N for r in rows[i*19+18::1710]])-x
        h=t.ppf(1-.05/6,29)*dif.std(ddof=1)/math.sqrt(30)
        line=summary[19*i+j]
        assert all((r['step'],r['snr_db'],r['method'])==(step,'' if db is None else str(db),m) for r in v+[line])
        assert all(0<=int(r['hits'])<=N for r in v)
        np.testing.assert_allclose([float(line[k]) for k in ['probability','v18_delta','lower','upper']],[x.mean(),dif.mean(),dif.mean()-h,dif.mean()+h],atol=1e-12)
        if j>1 or step.startswith('keep') or step in ['uniform','independent','random']:continue
        rho=0 if db is None else 10**(db/10)
        lam=42*rho if j==0 else 6*rho*abs(np.exp(1j*float(step if db!=None else 0)*np.arange(7)).sum())**2/7
        probs=ncx2.sf(2*np.array([float(r['threshold']) for r in v]),[42,6][j],lam)
        zs.append(abs((x-probs).sum())/np.sqrt((probs*(1-probs)).sum()/N))
assert max(zs)<5
print('500 matrix and phase integration checks, 1710 summaries,',len(zs),'analytic checks. Max |Z|',max(zs))




# Recompute the rotation profile directly from integer counts.
from collections import Counter
counts=Counter()
for r in rows:
    if r['snr_db']=='-6':
        counts[r['step'],r['method']]+=int(r['hits'])
from rotation import profile
stats,values,top,gaps=profile(write_csv=False)
for i,step in enumerate(steps+['uniform','independent']):
    best=max(counts[step,m] for m in methods[:15])
    if i<41:
        assert abs(top[i]-best/(N*B))<1e-12
        for j,m in enumerate(['V14','V17','V18']):
            assert abs(gaps[i,j]-(best-counts[step,m])/(N*B))<1e-12
for m,g41,g20,g43,low,high,span,worst in stats:
    def gap(r):
        return max(counts[r,k] for k in methods[:15])-counts[r,m]
    raw=[counts[r,m] for r in steps]
    wanted=[max(map(gap,group)) for group in [steps,steps[1::2],steps+['uniform','independent']]]
    assert gap(worst)==wanted[0]
    wanted.extend([min(raw),max(raw),max(raw)-min(raw)])
    np.testing.assert_allclose([g41,g20,g43,low,high,span],np.array(wanted)/(N*B),rtol=0,atol=1e-12)
print('Rotation statistics verified against integer counts')



# Recover slopes from the simulated complex signal before scoring.
# Use an independent test seed, reconstruct only the additive noise.
from unittest.mock import patch
import study
def check_correlations():
    with patch.object(study,'scores',side_effect=lambda samples,*args: samples):
        for step in study.partial_steps:
            k=cases.index((step,-6))+1
            rho=int(step[4:])/100
            size=50000
            raw=study.draw(0,k,size,seed=153)
            rand=np.random.default_rng(np.random.SeedSequence([153,0,k]))
            noise=rand.standard_normal((size,3,7,2))
            signal=raw-(noise[...,0]+1j*noise[...,1])/np.sqrt(2)
            slope=np.angle(signal[:,:,1])
            assert np.max(abs(slope))<=1
            np.testing.assert_allclose(signal,study.A*np.exp(1j*slope[:,:,None]*np.arange(7)),atol=1e-12,rtol=0)
            corr=np.corrcoef(slope.T)
            target=rho**np.abs(np.subtract.outer(np.arange(3),np.arange(3)))
            np.testing.assert_allclose(corr,target,rtol=0,atol=.025)
            np.testing.assert_allclose(slope.var(0),1/3,rtol=0,atol=.012)
            print(step,'observed correlations 12, 23, 13:',corr[0,1],corr[1,2],corr[0,2])
check_correlations()


from design import results
metrics=results()
ind=lambda m: counts['independent',m]/(N*B)
expected=[ind('V18')-max(ind('V13'),ind('V14')+.0178),
          stats[0][1]+.005-stats[2][1],stats[0][6]+.005-stats[2][6]]
np.testing.assert_allclose([r[3] for r in metrics],np.array(expected)*100,rtol=0,atol=1e-10)
print('Validation margins checked',metrics)



fixed=results('Fixed50')
fixed_rates=[counts[k,'Fixed50']/(B*N) for k in steps]
fixed_gap=max(max(counts[k,m] for m in methods[:15])/(B*N)-x for k,x in zip(steps,fixed_rates))
np.testing.assert_allclose([r[1] for r in fixed],100*np.array([ind('Fixed50'),fixed_gap,np.ptp(fixed_rates)]),rtol=0,atol=1e-10)
print('Fixed50 control',fixed)
