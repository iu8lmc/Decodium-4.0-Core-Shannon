"""Compare the frozen detectors over the validation grid. No fitting here."""
from pathlib import Path
import csv
import numpy as np
from study import steps,methods,D

def profile(write_csv=True):
    with (D/'summary.csv').open() as f:
        probs={(r['step'],r['method']):float(r['probability']) for r in csv.DictReader(f) if r['snr_db']=='-6'}
    labels=steps+['uniform','independent']
    panel=['V14','V17','V18']
    p=np.array([[probs[r,m] for m in methods] for r in labels])
    reference=p[:,:15].argmax(1)
    top=p[:,:15].max(1)
    values=p[:,[methods.index(m) for m in panel]]
    gaps=top[:,None]-values
    if write_csv:
        with (D/'profile.csv').open('w',newline='') as f:
            w=csv.writer(f)
            w.writerow(['step','group','reference','probability',*panel,*['gap_'+m for m in panel]])
            for i,r in enumerate(labels):
                group='uniform' if i>=41 else ('intermediate' if i%2 else 'grid')
                w.writerow([r,group,methods[reference[i]],top[i],*values[i],*gaps[i]])
    stats=[]
    for j,m in enumerate(panel):
        v=values[:41,j]
        g=gaps[:,j]
        worst=g[:41].argmax()
        stats.append([m,g[:41].max(),g[1:41:2].max(),g.max(),v.min(),v.max(),np.ptp(v),steps[worst]])
    return stats,values[:41],top[:41],gaps[:41]

def plot():
    import matplotlib.pyplot as plt
    stats,v,top,gaps=profile()
    x=np.array(steps,float)
    fig,axes=plt.subplots(2,1,sharex=True,figsize=(10,6.6),layout='constrained')
    axes[0].plot(x,100*top,'--',lw=1.6,color='#46576e',label='Migliore fino a V15')
    for j,(m,c) in enumerate(zip(['V14','V17','V18'],['#95742c','#b5474a','#00655f'])):
        for ax,series in zip(axes,[v,gaps]):
            ax.plot(x,100*series[:,j],label=m,color=c,lw=2.6 if j==2 else 1.6)
            ax.scatter(x[1::2],100*series[1::2,j],s=20,facecolors='white',edgecolors=c,zorder=4)
    for ax in axes:
        ax.grid(alpha=.21)
        ax.set_xlim(-1.025,1.025)
        ax.spines[['top','right']].set_visible(False)
    axes[0].legend(loc='upper center',bbox_to_anchor=(.5,1.20),ncol=4,frameon=False)
    axes[0].set_ylabel('Rilevamento (%)')
    axes[1].set_ylabel('Divario (punti percentuali)')
    axes[1].axhline(0,color='#687682',lw=.8)
    axes[1].set_xticks(np.arange(-10,11,2)/10)
    axes[1].set_xlabel('Rotazione di fase (rad/simbolo)')
    fig.savefig(D/'rotation.png',dpi=180)
    return stats

if __name__=='__main__':
    for row in profile()[0]: print(*row)
