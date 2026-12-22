from study import D,cases,draw,methods,N,steps
import numpy as np,csv,hashlib
targets=steps[::2]+['uniform','independent']
grid=np.array([(h,c,k,100-h-c-k,r) for h in range(28,35) for c in range(44,51)
               for k in range(13,20) if 3<=100-h-c-k<=9 for r in (10,25,40,50,60,75,90)])
h,c,d,p,r=grid.T
rho=r/100
projection=np.column_stack([h,c,d+p*(1-rho)**2,p*rho**2,p*rho*(1-rho)])
def evaluate(x,cutoff=None):
    x=np.ascontiguousarray(x[:,[0,1,2,5,6]])
    out=[]
    for start in range(0,len(grid),64):
        g=projection[start:start+64]
        v=np.einsum('ij,kj->ik',g,x)
        if cutoff is None:
            idx=int(np.ceil(.99*(len(x)-1)))
            v.partition(idx,axis=1)
            out.append(v[:,idx].copy())
        else:
            out.append((v>cutoff[start:start+len(g),None]).sum(1))
    return np.concatenate(out)
def margins(d,refs,groups=1):
    top=refs[:,:15].max(1)
    baseline=refs[:,methods.index('V14')]
    recovery=max(refs[-1,methods.index('V13')],baseline[-1]+1068*groups)
    gap=(top[:21]-baseline[:21]).max()
    span=np.ptp(baseline[:21])
    return np.column_stack([d[:,-1]+top[-1]-recovery,
        gap+300*groups+d[:,:21].min(1),
        span+300*groups-np.ptp(d[:,:21]+top[:21],axis=1)])
def select(delta,ref,group_slack):
    slack=margins(delta,ref,4)
    worst=np.minimum(group_slack.min(axis=(0,2))*4,slack.min(1))
    def key(i):
        return min(slack[i]),slack[i,0],sum(delta[i]),*list(-grid[i,:3]),-grid[i,4]
    pooled=max(range(len(grid)),key=key)
    best=max(range(len(grid)),key=lambda i:(worst[i],*key(i)))
    return best,pooled,slack,worst

def frozen():
    a=np.loadtxt(D/'search.csv',delimiter=',',skiprows=1,dtype=int)
    assert np.array_equal(a[:,:5],grid)
    assert np.all(a[:,-2:].sum(0)==1)
    return grid[a[:,-2:].argmax(0)]/100

def group(g):
    delta=np.zeros((len(grid),len(targets)),dtype=int)
    refs=np.zeros((len(targets),len(methods)-2),dtype=int)
    for b in range(6):
        base,x=draw(b,0,50000,seed=1910+g)
        th=np.quantile(base,.99,axis=0,method='higher')
        cutoff=evaluate(x)
        for k,step in enumerate(targets):
            base,x=draw(b,cases.index((step,-6))+1,N,seed=1910+g)
            refs[k]+=(base>th).sum(0)
            delta[:,k]+=evaluate(x,cutoff)
    return delta,refs

def search():
    results=[group(g) for g in range(4)]
    counts,refs=map(np.stack,zip(*results))
    group_delta=counts-refs[:,:,:15].max(2)[:,None,:]
    group_slack=np.stack([margins(d,r) for d,r in zip(group_delta,refs)])
    ref=refs.sum(0)
    delta=counts.sum(0)-ref[:,:15].max(1)
    best,pooled,slack,worst=select(delta,ref,group_slack)
    with (D/'references.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow(['group','step',*methods[:-2]])
        for g,arr in enumerate(refs):
            for step,row in zip(targets,arr): w.writerow([g,step,*row])
    with (D/'groups.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow(['group','candidate',*targets,'recovery','gap','span'])
        for g,arr in enumerate(counts):
            for i,row in enumerate(arr): w.writerow([g,i,*row,*group_slack[g,i]])
    np.savetxt(D/'constraints.csv',np.column_stack([grid,slack,slack.min(1),worst]),delimiter=',',fmt='%d',header='H,C,D,P,rho_pct,recovery,gap,span,minimum,robust_min',comments='')
    with (D/'search.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow(['H','C','D','P','rho_pct',*targets,'selected','pooled'])
        for i,v in enumerate(delta): w.writerow([*grid[i],*v,int(i==best),int(i==pooled)])
    print('Feasible robust and pooled',sum(worst>=0),sum(slack.min(1)>=0))
    for i in [best,pooled]: print(i,grid[i],worst[i]/2400,slack[i]/2400,group_slack[:,i]/600)
    print(frozen(),hashlib.sha256((D/'search.csv').read_bytes()).hexdigest())
if __name__=='__main__':search()
