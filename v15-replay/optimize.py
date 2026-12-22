from study import D,cases,draw,methods,N,steps
import numpy as np,csv,hashlib
targets=steps[::2]+['uniform','independent']
grid=np.array([(i,j,k,100-i-j-k) for i in range(0,101,5) for j in range(0,101-i,5) for k in range(0,101-i-j,5)])
def evaluate(x,cutoff=None):
    out=[]
    for start in range(0,len(grid),64):
        g=grid[start:start+64]
        v=np.einsum('ij,kj->ik',g,x)
        if cutoff is None:
            idx=int(np.ceil(.99*(len(x)-1)))
            v.partition(idx,axis=1)
            out.append(v[:,idx].copy())
        else:
            out.append((v>cutoff[start:start+len(g),None]).sum(1))
    return np.concatenate(out)
def select(d):
    worst=d[:,:21].min(1)
    floor=worst[np.flatnonzero((grid==[35,60,5,0]).all(1))[0]]-300
    return max(np.flatnonzero(grid[:,3]>0),key=lambda i:(
        min(0,worst[i]-floor),d[i,-1],worst[i],sum(d[i]),*list(-grid[i,:3])))
def frozen():
    data=list(csv.DictReader((D/'search.csv').open()))
    d=np.array([[int(r[k]) for k in targets] for r in data])
    i=select(d)
    assert len(data)==len(grid) and data[i]['selected']=='1'
    return grid[i]/100
def search():
    delta=np.zeros((len(grid),len(targets)),dtype=int)
    refs=np.zeros((len(targets),len(methods)-1),dtype=int)
    for b in range(6):
        base,x=draw(b,0,50000,seed=151)
        th=np.quantile(base,.99,axis=0,method='higher')
        cutoff=evaluate(x)
        for k,step in enumerate(targets):
            base,x=draw(b,cases.index((step,-6))+1,N,seed=151)
            refs[k]+=(base>th).sum(0)
            delta[:,k]+=evaluate(x,cutoff)
    delta-=refs.max(1)
    with (D/'references.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow(['step',*methods[:-1]])
        for step,row in zip(targets,refs): w.writerow([step,*row])
    best=select(delta)
    with (D/'search.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow(['H','C','D','P',*targets,'pareto','selected'])
        for i,v in enumerate(delta):
            dominated=np.any(np.all(delta>=v,1)&np.any(delta>v,1))
            w.writerow([*grid[i],*v,int(not dominated),int(i==best)])
    print(frozen(),delta[best],hashlib.sha256((D/'search.csv').read_bytes()).hexdigest())
if __name__=='__main__':search()
