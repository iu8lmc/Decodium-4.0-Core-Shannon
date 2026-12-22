import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
import csv,base64,hashlib,zipfile
from pathlib import Path
d=Path(__file__).parent.resolve()
rows=list(csv.DictReader((d/'summary.csv').open()))
fig,axs=plt.subplots(2,4,figsize=(15,7),layout='constrained',sharex=True,sharey=True)
colors=['#66768b','#006d68','#793a93','#a47b28','#336ac0','#a22b68','#e45115','#092d50','#c81835','#028568','#20114d','#de4d00']
for ax,step in zip(axs.flat,['0','0.25','0.5','0.9','uniform','independent','random']):
 for j,m in enumerate(['Energy','Coherent','Fixed','V5','V6','Max','V7','V8','V9','V10','V11','V12']):
  data=[r for r in rows if r['step']==step and r['method']==m]
  ax.plot([int(r['snr_db']) for r in data],[float(r['probability']) for r in data],marker='os^xD+v*pDhP'[j],color=colors[j],label=m,ms=4,lw=2.4 if j==11 else 1.4)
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
    table+='<tr><td>'+label+''.join('<td>'+fmt(get(step,m)['probability']) for m in ['V6','V7','V8','V9','V10','V11','V12'])+'<td>'+fmt(get(step,'V11')['v12_delta'])
tests=''
for step,m,margin in [('uniform','V6',0),('uniform','Fixed',0),('0','V6',-.10)]:
    r=get(step,m)
    tests+='<tr><td>'+('Uniforme' if step=='uniform' else 'Allineata')+' vs '+m+''.join('<td>'+fmt(r[k]) for k in ['v12_delta','lower','upper'])+'<td>&gt; '+fmt(margin)+'<td>'+('Sì' if float(r['lower'])>margin else 'No')
models=list(csv.DictReader((d/'models.csv').open()))
details=''
for step,label in [('0','Allineata'),('uniform','Comune'),('independent','Indipendente')]:
    subset=[r for r in models if r['step']==step]
    def average(k):
        return np.mean([float(r[k]) for r in subset])
    details+='<tr><td>'+label+''.join('<td>'+fmt(average(k)) for k in ['aligned','common','independent'])
    details+=''.join('<td>'+format(x,'.4f').replace('.',',') for x in [average('amplitude'),np.sqrt(average('mse'))])
targets=''
for step,label,m in [('0','Allineata','V6'),('uniform','Comune','V9'),('independent','Indipendente','V10')]:
    r=get(step,m)
    targets+='<tr><td>'+label+' vs '+m+''.join('<td>'+fmt(r[k]) for k in ['v12_delta','lower','upper'])+'<td>'+('Raggiunto' if float(r['v12_delta'])>=0 else 'Mancato')
search=np.loadtxt(d/'search.csv',delimiter=',',skiprows=1)
fig,ax=plt.subplots(figsize=(8,5.4),layout='constrained')
x=(search[:,2]+search[:,0]/2)/100
y=search[:,0]*np.sqrt(3)/200
loss=-search[:,3:6].min(1)/600
dots=ax.scatter(x,y,c=loss,cmap='viridis_r',s=82)
fig.colorbar(dots,ax=ax,label='Divario massimo (punti percentuali)')
for idx,label,offset in [(int(search[:,7].argmax()),'V12',(45,28)),(-1,'V11',(-74,-28))]:
    ax.scatter(x[idx],y[idx],s=150,facecolors='none',edgecolors='black')
    ax.annotate(label,(x[idx],y[idx]),xytext=offset,textcoords='offset points',bbox=dict(facecolor='white',edgecolor='none'),arrowprops=dict(arrowstyle='->'))
for a,b,t in [(.5,.93,'Allineata'),(0,-.07,'Comune'),(1,-.07,'Indipendente')]:
    ax.text(a,b,t,ha='center',weight='bold')
ax.set(xlim=(-.15,1.15),ylim=(-.11,1),aspect='equal')
ax.axis('off')
fig.savefig(d/'weights.png',dpi=180)
html=(d/'note.html.in').read_text(encoding='utf-8-sig').replace('TABLEDATA',table).replace('TESTDATA',tests).replace('MODELDATA',details).replace('TARGETDATA',targets).replace('WEIGHTMAP','data:image/png;base64,'+base64.b64encode((d/'weights.png').read_bytes()).decode()).replace('FIGURE','data:image/png;base64,'+base64.b64encode((d/'curves.png').read_bytes()).decode())
(d/'IU8LMC-V12.html').write_text(html,encoding='utf8')
files='PLAN.md README.md requirements.txt study.py verify.py package.py note.html.in IU8LMC-V12.html curves.png batches.csv summary.csv models.csv search.csv optimize.py weights.png'.split()
(d/'SHA256SUMS').write_text(''.join(hashlib.sha256((d/f).read_bytes()).hexdigest()+'  '+f+'\n' for f in files))
with zipfile.ZipFile(d/'IU8LMC-V12.zip','w',zipfile.ZIP_DEFLATED) as z:
 for f in files+['SHA256SUMS']:z.write(d/f,f)
with zipfile.ZipFile(d/'IU8LMC-V12.zip') as z:assert z.testzip() is None


