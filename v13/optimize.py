from study import D,cases,draw,methods,N
import numpy as np,csv,hashlib
targets=[('0','V6'),('uniform','V9'),('independent','V10'),('0.9','Max')]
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
    return max(range(len(grid)),key=lambda i:(min(d[i]),sum(d[i]),-grid[i,0],-grid[i,1],-grid[i,2]))
def frozen():
    data=list(csv.DictReader((D/'search.csv').open()))
    d=np.array([[int(r[k]) for k in ['zero','common','independent','high']] for r in data])
    i=select(d)
    assert len(data)==len(grid) and data[i]['selected']=='1'
    return grid[i]/100
def search():
    delta=np.zeros((len(grid),4),dtype=int)
    for b in range(6):
        base,x=draw(b,0,50000,seed=131)
        th=np.quantile(base,.99,axis=0,method='higher')
        cutoff=evaluate(x)
        for k,(step,m) in enumerate(targets):
            base,x=draw(b,cases.index((step,-6))+1,N,seed=131)
            j=methods.index(m)
            delta[:,k]+=evaluate(x,cutoff)-(base[:,j]>th[j]).sum()
    best=select(delta)
    with (D/'search.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow('H C D R zero common independent high pareto selected'.split())
        for i,v in enumerate(delta):
            dominated=np.any(np.all(delta>=v,1)&np.any(delta>v,1))
            w.writerow([*grid[i],*v,int(not dominated),int(i==best)])
    print(frozen(),delta[best],hashlib.sha256((D/'search.csv').read_bytes()).hexdigest())
if __name__=='__main__':search()
