import numpy as np,csv,math
from scipy.stats import ncx2,t
from study import D,cases,methods,B,N,scores,v6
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
    moment+=a*part.sum(1)
total=ref.sum(1)
_,models,estimate=adaptive(radii)
np.testing.assert_allclose(scores(z)[:,10],np.log(total),rtol=0,atol=1e-12)
np.testing.assert_allclose(models,ref/total[:,None],rtol=0,atol=1e-12)
np.testing.assert_allclose(estimate,moment/total,rtol=0,atol=1e-12)
diagnostics=list(csv.DictReader((D/'models.csv').open()))
assert len(diagnostics)==60
for i,r in enumerate(diagnostics):
    assert int(r['batch'])==i//3 and r['step']==('0','uniform','independent')[i%3]
    p=[float(r[k]) for k in ('aligned','common','independent')]
    assert min(p)>=0 and abs(sum(p)-1)<1e-12
    assert 10**(-9/20)<=float(r['amplitude'])<=10**(-3/20)
    assert (float(r['amplitude'])-10**(-6/20))**2<=float(r['mse'])<.05
rows=list(csv.DictReader((D/'batches.csv').open()))
summary=list(csv.DictReader((D/'summary.csv').open()))
assert len(rows)==11000 and len(summary)==550
zs=[]
for i,(step,db) in enumerate(cases):
    for j,m in enumerate(methods):
        v=rows[i*11+j::550]
        assert [int(r['batch']) for r in v]==list(range(B))
        assert all(r['method']==m and int(r['index'])==i+1 and int(r['n'])==N for r in v)
        x=np.array([int(r['hits'])/N for r in v])
        dif=np.array([int(r['hits'])/N for r in rows[i*11+10::550]])-x
        h=t.ppf(1-.05/6,19)*dif.std(ddof=1)/math.sqrt(20)
        line=summary[11*i+j]
        assert all((r['step'],r['snr_db'],r['method'])==(step,'' if db is None else str(db),m) for r in v+[line])
        assert all(0<=int(r['hits'])<=N for r in v)
        np.testing.assert_allclose([float(line[k]) for k in ['probability','v11_delta','lower','upper']],[x.mean(),dif.mean(),dif.mean()-h,dif.mean()+h],atol=1e-12)
        if j>1 or step in ['uniform','independent','random']:continue
        rho=0 if db is None else 10**(db/10)
        lam=42*rho if j==0 else 6*rho*abs(np.exp(1j*float(step if db!=None else 0)*np.arange(7)).sum())**2/7
        probs=ncx2.sf(2*np.array([float(r['threshold']) for r in v]),[42,6][j],lam)
        zs.append(abs((x-probs).sum())/np.sqrt((probs*(1-probs)).sum()/N))
assert max(zs)<5
print('500 matrix and phase integration checks, 550 summaries,',len(zs),'analytic checks. Max |Z|',max(zs))


