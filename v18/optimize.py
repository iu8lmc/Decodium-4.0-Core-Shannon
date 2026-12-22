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
def margins(d,refs):
    top=refs[:,:15].max(1)
    baseline=refs[:,methods.index('V14')]
    recovery=max(refs[-1,methods.index('V13')],baseline[-1]+1068)
    gap=(top[:21]-baseline[:21]).max()
    span=np.ptp(baseline[:21])
    return np.column_stack([d[:,-1]+top[-1]-recovery,
        gap+300+d[:,:21].min(1),
        span+300-np.ptp(d[:,:21]+top[:21],axis=1)])
def select(d,refs):
    slack=margins(d,refs)
    return max(range(len(grid)),key=lambda i:(
        min(slack[i]),slack[i,0],sum(d[i]),*list(-grid[i,:3]),-grid[i,4]))
def frozen():
    data=list(csv.DictReader((D/'search.csv').open()))
    d=np.array([[int(r[k]) for k in targets] for r in data])
    refs=np.array([[int(r[m]) for m in methods[:-2]] for r in csv.DictReader((D/'references.csv').open())])
    i=select(d,refs)
    assert len(data)==len(grid) and data[i]['selected']=='1'
    return grid[i]/100
def search():
    delta=np.zeros((len(grid),len(targets)),dtype=int)
    refs=np.zeros((len(targets),len(methods)-2),dtype=int)
    for b in range(6):
        base,x=draw(b,0,50000,seed=181)
        th=np.quantile(base,.99,axis=0,method='higher')
        cutoff=evaluate(x)
        for k,step in enumerate(targets):
            base,x=draw(b,cases.index((step,-6))+1,N,seed=181)
            refs[k]+=(base>th).sum(0)
            delta[:,k]+=evaluate(x,cutoff)
    delta-=refs[:,:15].max(1)
    with (D/'references.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow(['step',*methods[:-2]])
        for step,row in zip(targets,refs): w.writerow([step,*row])
    best=select(delta,refs)
    slack=margins(delta,refs)
    print('Feasible',sum(slack.min(1)>=0),'margins',slack[best]/600)
    np.savetxt(D/'constraints.csv',np.column_stack([grid,slack,slack.min(1)]),delimiter=',',fmt='%d',header='H,C,D,P,rho_pct,recovery,gap,span,minimum',comments='')
    with (D/'search.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow(['H','C','D','P','rho_pct',*targets,'pareto','selected'])
        for i,v in enumerate(delta):
            dominated=np.any(np.all(delta>=v,1)&np.any(delta>v,1))
            w.writerow([*grid[i],*v,int(not dominated),int(i==best)])
    print(frozen(),delta[best],hashlib.sha256((D/'search.csv').read_bytes()).hexdigest())
if __name__=='__main__':search()
