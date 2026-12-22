import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
import csv,base64,hashlib,zipfile
from pathlib import Path
d=Path(__file__).parent.resolve()
rows=list(csv.DictReader((d/'summary.csv').open()))
fig,axs=plt.subplots(2,4,figsize=(15,7),layout='constrained',sharex=True,sharey=True)
colors=['#66768b','#006d68','#793a93','#a47b28','#336ac0','#a22b68','#e45115','#092d50','#c81835','#028568','#20114d','#de4d00','#006782','#aa1452','#054738','#6031a4','#054753','#667088','#8b243c']
for ax,step in zip(axs.flat,['0','0.25','0.5','0.9','uniform','independent','random']):
 for j,m in enumerate(['Energy','Coherent','Fixed','V5','V6','Max','V7','V8','V9','V10','V11','V12','V13','V14','V15','V16','V17','Fixed50','V18']):
  data=[r for r in rows if r['step']==step and r['method']==m]
  ax.plot([int(r['snr_db']) for r in data],[float(r['probability']) for r in data],marker='os^xD+v*pDhPX<>8s^D'[j],color=colors[j],label=m,ms=4,lw=2.4 if j==18 else 1.4)
 ax.set_title({'random':'Random phase per symbol','uniform':'One random slope','independent':'Random slope per block'}.get(step,'Phase step '+step+' rad/symbol'))
 ax.grid(alpha=.22)
ax=axs.flat[-1]
ax.axis('off')
ax.legend(*axs.flat[0].get_legend_handles_labels(),loc='center',frameon=False,fontsize=10,ncol=2)
fig.supxlabel('Correlator output SNR per symbol (dB)')
fig.supylabel('Detection probability')
fig.savefig(d/'curves.png',dpi=180)
import numpy as np
def fmt(x):
    return f'{100*float(x):.2f}'.replace('.',',')
def get(step,m):
    return next(r for r in rows if r['step']==step and r['method']==m and r['snr_db']=='-6')
table=''
for step,label in zip(['0','0.25','0.5','0.9','uniform','independent','random'],['0','0,25','0,50','0,90','Uniforme comune','Uniforme per blocco','Fasi casuali']):
    table+='<tr><td>'+label+''.join('<td>'+fmt(get(step,m)['probability']) for m in ['V13','V14','V15','V16','V17','Fixed50','V18'])+'<td>'+fmt(get(step,'V17')['v18_delta'])
tests=''
for step,m,margin in [('uniform','V6',0),('uniform','Fixed',0),('0','V6',-.10)]:
    r=get(step,m)
    tests+='<tr><td>'+('Uniforme' if step=='uniform' else 'Allineata')+' vs '+m+''.join('<td>'+fmt(r[k]) for k in ['v18_delta','lower','upper'])+'<td>&gt; '+fmt(margin)+'<td>'+('Sì' if float(r['lower'])>margin else 'No')
models=list(csv.DictReader((d/'models.csv').open()))
details=''
for step,label in [('0','Allineata'),('0.9','0,90'),('uniform','Comune'),('independent','Indipendente'),('keep25','ρ = 0,25'),('keep50','ρ = 0,50'),('keep75','ρ = 0,75')]:
    subset=[r for r in models if r['step']==step]
    def average(k):
        return np.mean([float(r[k]) for r in subset])
    details+='<tr><td>'+label+''.join('<td>'+fmt(average(k)) for k in ['aligned','common','independent','partial'])
    details+=''.join('<td>'+format(x,'.4f').replace('.',',') for x in [average('amplitude'),np.sqrt(average('mse'))])
from rotation import plot
targets=''
for m,*data,step in plot():
    targets+='<tr><td>'+m+''.join('<td>'+fmt(value) for value in data)+'<td>'+step.replace('.',',')
search=np.loadtxt(d/'search.csv',delimiter=',',skiprows=1)
from design import results
checktable=''
for label,sign,(_,value,limit,margin,ok) in zip(['Indipendenti (%)','Divario massimo','Escursione'],['≥','≤','≤'],results()):
    checktable+='<tr><td>'+label+'<td>'+format(value,'.4f').replace('.',',')+'<td>'+sign+' '+format(limit,'.4f').replace('.',',')+'<td>'+format(margin,'.4f').replace('.',',')+'<td>'+('Rispettato' if ok else 'Mancato')
constraints=np.loadtxt(d/'constraints.csv',delimiter=',',skiprows=1)
fig,ax=plt.subplots(figsize=(9,4.6),layout='constrained')
x=constraints[:,5]/600
y=constraints[:,6:8].min(1)/600
best=search[:,29].argmax()
ax.scatter(x,y,s=11,color='#8299ab',alpha=.5)
ax.axvline(0,ls='--',color='#933637',lw=1)
ax.axhline(0,ls='--',color='#933637',lw=1)
ax.set(xlim=(min(-.3,x.min()-.08),max(.5,x.max()+.08)),ylim=(min(-.3,y.min()-.1),max(.45,y.max()+.15)))
ax.fill_between([0,ax.get_xlim()[1]],0,ax.get_ylim()[1],color='#d2f3e5',zorder=-1)
ax.text(.36,.33,'Zona ammissibile',color='#004638',ha='center')
for name,w,off in [('V17',[31,47,16,6,50],(-55,18)),('V18',search[best,:5],(35,24))]:
    i=np.flatnonzero((search[:,:5]==w).all(1))[0]
    ax.scatter(x[i],y[i],s=75,color='#00655f',zorder=4)
    ax.annotate(name,(x[i],y[i]),xytext=off,textcoords='offset points',bbox=dict(facecolor='white',edgecolor='none'),arrowprops=dict(arrowstyle='->'))
ax.set(xlabel='Margine sul recupero (punti percentuali)',ylabel='Minore dei due margini di uniformità (punti)')
fig.savefig(d/'weights.png',dpi=180)
partial=''
for label,step in zip(['0','0,25','0,50','0,75','1'],['independent','keep25','keep50','keep75','uniform']):
    r=get(step,'V14')
    partial+='<tr><td>'+label+''.join('<td>'+fmt(get(step,m)['probability']) for m in ['V13','V14','V15','V16','V17','Fixed50','V18'])+''.join('<td>'+fmt(r[k]) for k in ['v18_delta','lower','upper'])
transition=[get(step,'V14') for step in ['independent','keep25','keep50','keep75','uniform']]
delta,lo,hi=np.array([[float(r[k])*100 for r in transition] for k in ['v18_delta','lower','upper']])
fig,ax=plt.subplots(figsize=(8,3.8),layout='constrained')
ax.axhline(0,color='#486078',lw=1)
ax.errorbar(range(5),delta,yerr=[delta-lo,hi-delta],fmt='o',color='#00655f',capsize=6,lw=2,ms=7)
ax.set_xticks(range(5),['0\nIndipendenti','0,25','0,50','0,75','1\nComune'])
ax.set(xlabel='Probabilità di conservare la pendenza tra blocchi',ylabel='V18 meno V14 (punti percentuali)',xlim=(-.48,4.48))
ax.grid(axis='y',alpha=.2)
fig.savefig(d/'persistence.png',dpi=180)
from sensitivity import leave_one_out
loo=leave_one_out()
np.testing.assert_allclose(loo,np.loadtxt(d/'sensitivity.csv',delimiter=',',skiprows=1)[:,1:],atol=1e-12,rtol=0)
fig,ax=plt.subplots(figsize=(8,3.2),layout='constrained')
ax.axvline(0,ls='--',color='#933637',lw=1)
for j,r in enumerate(results()):
    ax.scatter(loo[:,j],2-j+np.linspace(-.16,.16,30),s=18,color='#768ba2',label='29 lotti' if j==0 else None)
    ax.scatter(r[3],2-j,s=80,marker='D',color='#00655f',label='30 lotti' if j==0 else None)
ax.set_yticks([0,1,2],['Escursione','Divario massimo','Recupero'])
ax.set_ylim(-.48,2.48)
ax.set_xlabel('Margine rispetto al limite (punti percentuali)')
ax.grid(axis='y',alpha=.2)
ax.legend(loc='lower center',bbox_to_anchor=(.5,1.005),ncol=2,frameon=False)
fig.savefig(d/'sensitivity.png',dpi=180)
controls=''
for label,r1,r2 in zip(['Indipendenti','Divario massimo','Escursione'],results('Fixed50'),results()):
    controls+='<tr><td>'+label+''.join('<td>'+format(v,'.4f').replace('.',',') for v in [r1[3],r2[3]])
fixed=''
for label,step in [('Allineata','0'),('0,50 rad/simbolo','0.5'),('0,90 rad/simbolo','0.9'),('Indipendente','independent'),('ρ = 0,50','keep50'),('Comune','uniform')]:
    r=get(step,'Fixed50')
    fixed+='<tr><td>'+label+''.join('<td>'+format(100*float(r[k]),'.4f').replace('.',',') for k in ['v18_delta','lower','upper'])
html=(d/'note.html.in').read_text(encoding='utf-8-sig').replace('PERSISTPLOT','data:image/png;base64,'+base64.b64encode((d/'persistence.png').read_bytes()).decode()).replace('LEAVEOUTPLOT','data:image/png;base64,'+base64.b64encode((d/'sensitivity.png').read_bytes()).decode()).replace('CONTROLRESULTS',controls).replace('FIXEDDATA',fixed).replace('CHECKTABLE',checktable).replace('PARTIALDATA',partial).replace('TABLEDATA',table).replace('TESTDATA',tests).replace('MODELDATA',details).replace('TARGETDATA',targets).replace('ROTATIONPLOT','data:image/png;base64,'+base64.b64encode((d/'rotation.png').read_bytes()).decode()).replace('WEIGHTMAP','data:image/png;base64,'+base64.b64encode((d/'weights.png').read_bytes()).decode()).replace('FIGURE','data:image/png;base64,'+base64.b64encode((d/'curves.png').read_bytes()).decode())
(d/'IU8LMC-V18.html').write_text(html,encoding='utf8')
files='PLAN.md README.md requirements.txt study.py verify.py package.py note.html.in IU8LMC-V18.html curves.png batches.csv summary.csv models.csv search.csv optimize.py weights.png rotation.py rotation.png persistence.png references.csv profile.csv design.py constraints.csv validation.csv sensitivity.py sensitivity.csv sensitivity.png'.split()
(d/'SHA256SUMS').write_text(''.join(hashlib.sha256((d/f).read_bytes()).hexdigest()+'  '+f+'\n' for f in files))
with zipfile.ZipFile(d/'IU8LMC-V18.zip','w',zipfile.ZIP_DEFLATED) as z:
 for f in files+['SHA256SUMS']:z.write(d/f,f)
with zipfile.ZipFile(d/'IU8LMC-V18.zip') as z:assert z.testzip() is None


