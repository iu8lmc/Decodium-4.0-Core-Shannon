import numpy as np,csv,math
from scipy.stats import ncx2,t
from study import D,cases,methods,B,N,scores,v6
rng=np.random.default_rng(814)
z=rng.normal(size=(500,3,7))+1j*rng.normal(size=(500,3,7))
def ratio(c):
    return np.einsum('...i,ij,...j->...',z.conj(),np.eye(7)-np.linalg.inv(c),z).real-np.linalg.slogdet(c)[1]
a=ratio(np.eye(7)+np.ones((7,7))/7)
b=ratio(np.eye(7)*8/7)
np.testing.assert_allclose(scores(z)[:,-1],(np.logaddexp(a,b)-np.log(2)).sum(1),atol=1e-12)
assert np.all(np.diff(v6(10000,np.linspace(0,10000,1001)))>=0)
for p in [.001,1,7,100]:
    assert np.all(np.diff(v6(p,np.linspace(0,p,1001)))>0)
rows=list(csv.DictReader((D/'batches.csv').open()))
summary=list(csv.DictReader((D/'summary.csv').open()))
assert len(rows)==3700 and len(summary)==185
zs=[]
for i,(step,db) in enumerate(cases):
    for j,m in enumerate(methods):
        v=rows[i*5+j::185]
        assert [int(r['batch']) for r in v]==list(range(B))
        assert all(r['method']==m and int(r['index'])==i+1 and int(r['n'])==N for r in v)
        x=np.array([int(r['hits'])/N for r in v])
        dif=np.array([int(r['hits'])/N for r in rows[i*5+4::185]])-x
        h=t.ppf(.9875,19)*dif.std(ddof=1)/math.sqrt(20)
        line=summary[5*i+j]
        np.testing.assert_allclose([float(line[k]) for k in ['probability','v6_delta','lower','upper']],[x.mean(),dif.mean(),dif.mean()-h,dif.mean()+h],atol=1e-12)
        if j>1 or step in ['mixture','random']:continue
        rho=0 if db is None else 10**(db/10)
        lam=42*rho if j==0 else 6*rho*abs(np.exp(1j*float(step if db!=None else 0)*np.arange(7)).sum())**2/7
        probs=ncx2.sf(2*np.array([float(r['threshold']) for r in v]),[42,6][j],lam)
        zs.append(abs((x-probs).sum())/np.sqrt((probs*(1-probs)).sum()/N))
assert max(zs)<5
print('500 direct matrix comparisons, 185 summaries,',len(zs),'analytic checks. Max |Z|',max(zs))

