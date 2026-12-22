from study import D,cases,draw,methods,N
import numpy as np,csv,hashlib
targets=[('0','V6'),('uniform','V9'),('independent','V10')]
grid=np.array([(i,j,100-i-j) for i in range(0,101,5) for j in range(0,101-i,5)]+[(24,40,36)])
def project(x):
    return x[:,0,None]*grid[:,0]+x[:,1,None]*grid[:,1]+x[:,2,None]*grid[:,2]
def select(d):
    return max(range(len(grid)),key=lambda i:(min(d[i]),sum(d[i]),-grid[i,0],-grid[i,1]))
def frozen():
    data=list(csv.DictReader((D/'search.csv').open()))
    d=np.array([[int(r[k]) for k in ['zero','common','independent']] for r in data])
    i=select(d)
    assert len(data)==len(grid) and data[i]['selected']=='1'
    return grid[i]/100
def search():
    delta=np.zeros((len(grid),3),dtype=int)
    for b in range(6):
        base,x=draw(b,0,50000,seed=121)
        th=np.quantile(base,.99,axis=0,method='higher')
        cutoff=np.quantile(project(x),.99,axis=0,method='higher')
        for k,(step,m) in enumerate(targets):
            base,x=draw(b,cases.index((step,-6))+1,N,seed=121)
            j=methods.index(m)
            delta[:,k]+=(project(x)>cutoff).sum(0)-(base[:,j]>th[j]).sum()
    best=select(delta)
    with (D/'search.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow('H C D zero common independent pareto selected'.split())
        for i,v in enumerate(delta):
            dominated=np.any(np.all(delta>=v,1)&np.any(delta>v,1))
            w.writerow([*grid[i],*v,int(not dominated),int(i==best)])
    print(frozen(),delta[best],hashlib.sha256((D/'search.csv').read_bytes()).hexdigest())
if __name__=='__main__':search()
