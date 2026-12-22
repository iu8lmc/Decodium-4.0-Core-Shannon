import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
import csv,base64,hashlib,zipfile
from pathlib import Path
d=Path(__file__).parent.resolve()
rows=list(csv.DictReader((d/'summary.csv').open()))
fig,axs=plt.subplots(2,4,figsize=(15,7),layout='constrained',sharex=True,sharey=True)
colors=['#66768b','#006d68','#793a93','#a47b28','#336ac0','#a22b68','#e45115','#092d50','#c81835','#028568','#20114d','#de4d00','#006782','#aa1452']
for ax,step in zip(axs.flat,['0','0.25','0.5','0.9','uniform','independent','random']):
 for j,m in enumerate(['Energy','Coherent','Fixed','V5','V6','Max','V7','V8','V9','V10','V11','V12','V13','V14']):
  data=[r for r in rows if r['step']==step and r['method']==m]
  ax.plot([int(r['snr_db']) for r in data],[float(r['probability']) for r in data],marker='os^xD+v*pDhPX<'[j],color=colors[j],label=m,ms=4,lw=2.4 if j==13 else 1.4)
 ax.set_title({'random':'Random phase per symbol','uniform':'One random slope','independent':'Random slope per block'}.get(step,'Phase step '+step+' rad/symbol'))
 ax.grid(alpha=.22)
ax=axs.flat[-1]
ax.axis('off')
ax.legend(*axs.flat[0].get_legend_handles_labels(),loc='center',frameon=False,fontsize=13)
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
    table+='<tr><td>'+label+''.join('<td>'+fmt(get(step,m)['probability']) for m in ['V6','V7','V8','V9','V10','V11','V12','V13','V14'])+'<td>'+fmt(get(step,'V13')['v14_delta'])
tests=''
for step,m,margin in [('uniform','V6',0),('uniform','Fixed',0),('0','V6',-.10)]:
    r=get(step,m)
    tests+='<tr><td>'+('Uniforme' if step=='uniform' else 'Allineata')+' vs '+m+''.join('<td>'+fmt(r[k]) for k in ['v14_delta','lower','upper'])+'<td>&gt; '+fmt(margin)+'<td>'+('Sì' if float(r['lower'])>margin else 'No')
models=list(csv.DictReader((d/'models.csv').open()))
details=''
for step,label in [('0','Allineata'),('0.9','0,90'),('uniform','Comune'),('independent','Indipendente')]:
    subset=[r for r in models if r['step']==step]
    def average(k):
        return np.mean([float(r[k]) for r in subset])
    details+='<tr><td>'+label+''.join('<td>'+fmt(average(k)) for k in ['aligned','common','independent','high'])
    details+=''.join('<td>'+format(x,'.4f').replace('.',',') for x in [average('amplitude'),np.sqrt(average('mse'))])
from rotation import plot
targets=''
for m,*data,step in plot():
    targets+='<tr><td>'+m+''.join('<td>'+fmt(value) for value in data)+'<td>'+step.replace('.',',')
search=np.loadtxt(d/'search.csv',delimiter=',',skiprows=1)
fig,ax=plt.subplots(figsize=(9,4.4),layout='constrained')
x=search[:,3]
loss=-search[:,4:27].min(1)/600
best=[loss[x==p].min() for p in range(0,101,5)]
ax.scatter(x,loss,s=9,color='#98b0be',alpha=.4,label='Configurazioni')
ax.plot(range(0,101,5),best,'o-',color='#06655c',ms=4,label='Minimo per peso R')
for idx,label,offset in [(int(search[:,28].argmax()),'V14',(35,-8)),(np.flatnonzero((search[:,:4]==[40,5,30,25]).all(1))[0],'V13',(24,10))]:
    ax.scatter(x[idx],loss[idx],s=90,facecolors='none',edgecolors='#b43e00',lw=2,zorder=4)
    ax.annotate(label,(x[idx],loss[idx]),xytext=offset,textcoords='offset points',bbox=dict(facecolor='white',edgecolor='none'),arrowprops=dict(arrowstyle='->'))
ax.set(xlabel='Peso iniziale delle rotazioni elevate R (%)',ylabel='Divario massimo (punti percentuali)',xticks=range(0,101,10))
ax.grid(axis='y',alpha=.22)
ax.legend(loc='upper left',framealpha=.95)
fig.savefig(d/'weights.png',dpi=180)
html=(d/'note.html.in').read_text(encoding='utf-8-sig').replace('TABLEDATA',table).replace('TESTDATA',tests).replace('MODELDATA',details).replace('TARGETDATA',targets).replace('ROTATIONPLOT','data:image/png;base64,'+base64.b64encode((d/'rotation.png').read_bytes()).decode()).replace('WEIGHTMAP','data:image/png;base64,'+base64.b64encode((d/'weights.png').read_bytes()).decode()).replace('FIGURE','data:image/png;base64,'+base64.b64encode((d/'curves.png').read_bytes()).decode())
(d/'IU8LMC-V14.html').write_text(html,encoding='utf8')
files='PLAN.md README.md requirements.txt study.py verify.py package.py note.html.in IU8LMC-V14.html curves.png batches.csv summary.csv models.csv search.csv optimize.py weights.png rotation.py rotation.png references.csv profile.csv'.split()
(d/'SHA256SUMS').write_text(''.join(hashlib.sha256((d/f).read_bytes()).hexdigest()+'  '+f+'\n' for f in files))
with zipfile.ZipFile(d/'IU8LMC-V14.zip','w',zipfile.ZIP_DEFLATED) as z:
 for f in files+['SHA256SUMS']:z.write(d/f,f)
with zipfile.ZipFile(d/'IU8LMC-V14.zip') as z:assert z.testzip() is None


