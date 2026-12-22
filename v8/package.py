import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
import csv,base64,hashlib,zipfile
from pathlib import Path
d=Path(__file__).parent.resolve()
rows=list(csv.DictReader((d/'summary.csv').open()))
fig,axs=plt.subplots(2,4,figsize=(15,7),layout='constrained',sharex=True,sharey=True)
colors=['#66768b','#006d68','#793a93','#a47b28','#336ac0','#a22b68','#e45115','#092d50']
for ax,step in zip(axs.flat,['0','0.25','0.5','0.9','uniform','independent','random']):
 for j,m in enumerate(['Energy','Coherent','Fixed','V5','V6','Max','V7','V8']):
  data=[r for r in rows if r['step']==step and r['method']==m]
  ax.plot([int(r['snr_db']) for r in data],[float(r['probability']) for r in data],marker='os^xD+v*'[j],color=colors[j],label=m,ms=4,lw=2.4 if j==7 else 1.4)
 ax.set_title({'random':'Random phase per symbol','uniform':'One random slope','independent':'Random slope per block'}.get(step,'Phase step '+step+' rad/symbol'))
 ax.grid(alpha=.22)
ax=axs.flat[-1]
ax.axis('off')
ax.legend(*axs.flat[0].get_legend_handles_labels(),loc='center',frameon=False,fontsize=13)
fig.supxlabel('Correlator output SNR per symbol (dB)')
fig.supylabel('Detection probability')
fig.savefig(d/'curves.png',dpi=180)
html=(d/'note.html.in').read_text(encoding='utf-8-sig').replace('FIGURE','data:image/png;base64,'+base64.b64encode((d/'curves.png').read_bytes()).decode())
(d/'IU8LMC-V8.html').write_text(html,encoding='utf8')
files='PLAN.md README.md requirements.txt study.py verify.py package.py note.html.in IU8LMC-V8.html curves.png batches.csv summary.csv'.split()
(d/'SHA256SUMS').write_text(''.join(hashlib.sha256((d/f).read_bytes()).hexdigest()+'  '+f+'\n' for f in files))
with zipfile.ZipFile(d/'IU8LMC-V8.zip','w',zipfile.ZIP_DEFLATED) as z:
 for f in files+['SHA256SUMS']:z.write(d/f,f)
with zipfile.ZipFile(d/'IU8LMC-V8.zip') as z:assert z.testzip() is None

