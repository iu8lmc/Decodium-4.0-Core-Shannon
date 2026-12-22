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
diagnostics=list(csv.DictReader((D/'models.csv').open()))
assert len(diagnostics)==40
for i,r in enumerate(diagnostics):
    assert int(r['batch'])==i//2 and r['step']==('uniform','independent')[i%2]
    assert all(0<=float(r[k])<=1 for k in ['mean_independent','above_half'])
for step in ('uniform','independent'):
    print(step,np.mean([[float(r[k]) for k in ('mean_independent','above_half')] for r in diagnostics if r['step']==step],0))
rows=list(csv.DictReader((D/'batches.csv').open()))
summary=list(csv.DictReader((D/'summary.csv').open()))
assert len(rows)==10000 and len(summary)==500
zs=[]
for i,(step,db) in enumerate(cases):
    for j,m in enumerate(methods):
        v=rows[i*10+j::500]
        assert [int(r['batch']) for r in v]==list(range(B))
        assert all(r['method']==m and int(r['index'])==i+1 and int(r['n'])==N for r in v)
        x=np.array([int(r['hits'])/N for r in v])
        dif=np.array([int(r['hits'])/N for r in rows[i*10+9::500]])-x
        h=t.ppf(1-.05/6,19)*dif.std(ddof=1)/math.sqrt(20)
        line=summary[10*i+j]
        assert all((r['step'],r['snr_db'],r['method'])==(step,'' if db is None else str(db),m) for r in v+[line])
        assert all(0<=int(r['hits'])<=N for r in v)
        np.testing.assert_allclose([float(line[k]) for k in ['probability','v10_delta','lower','upper']],[x.mean(),dif.mean(),dif.mean()-h,dif.mean()+h],atol=1e-12)
        if j>1 or step in ['uniform','independent','random']:continue
        rho=0 if db is None else 10**(db/10)
        lam=42*rho if j==0 else 6*rho*abs(np.exp(1j*float(step if db!=None else 0)*np.arange(7)).sum())**2/7
        probs=ncx2.sf(2*np.array([float(r['threshold']) for r in v]),[42,6][j],lam)
        zs.append(abs((x-probs).sum())/np.sqrt((probs*(1-probs)).sum()/N))
assert max(zs)<5
print('500 matrix and phase integration checks, 500 summaries,',len(zs),'analytic checks. Max |Z|',max(zs))


