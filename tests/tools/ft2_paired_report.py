"""Summarize paired FT2 results and plot target-message detection curves."""
import csv,sys
from pathlib import Path
import numpy as np
from matplotlib.figure import Figure
from ft2_paired_10k import levels
d=Path(sys.argv[1] if len(sys.argv)>1 else 'output/ft2-10k')
rows=list(csv.DictReader((d/'run.csv').open()))
assert len(rows)==len(set(r['seed'] for r in rows))==11000
labels={'clean':'Solo rumore di fondo','drift':'Deriva di 2 Hz','fade':'Fading di 12 dB',
        'qrm':'Seconda stazione a +65 Hz','overlap':'Stessa frequenza'}
fig=Figure(figsize=(13,8),layout='constrained')
axes=fig.subplots(2,3).flat
fig.suptitle('FT2   /   Probabilità di decodifica del messaggio cercato',fontsize=18)
def stats(rs):
 a,b,o,p,x,y,t,u=np.array([[int(r[k]) for k in 'a b other_a other_b extra_a extra_b us_a us_b'.split()] for r in rs]).T
 return [len(rs),a.sum(),b.sum(),sum(b>a),sum(a>b),o.sum(),p.sum(),sum(a*o),sum(b*p),x.sum(),y.sum(),
         *[round(np.percentile(z,q)/1000,2) for q in (50,95) for z in (t,u)]]
with (d/'summary.csv').open('w',newline='') as f:
 w=csv.writer(f)
 w.writerow('case snr n A B gained lost other_A other_B both_A both_B extra_A extra_B median_ms_A median_ms_B p95_ms_A p95_ms_B'.split())
 for c in [*labels,'noise','all_signal']:
  rs=[r for r in rows if r['case']==c or (c=='all_signal' and r['case']!='noise')]
  st=stats(rs)
  print(c,*st)
  w.writerow([c,'all',*st])
  if c not in labels: continue
  ax=next(axes)
  pts=[]
  for s in sorted(levels):
   vals=stats([r for r in rs if int(r['snr'])==s])
   assert vals[0]==100
   w.writerow([c,s,*vals])
   pts.append([s,*vals[1:3]])
  snr,a,b=np.array(pts).T
  # Paired resampling within each nominal SNR and phase for adjacent QRM.
  if c=='qrm':
   rng=np.random.default_rng(20261221)
   curves=[]
   for s in snr:
    counts=np.zeros((4000,2))
    for phase in range(0,360,90):
     pair=np.array([[int(r['a']),int(r['b'])] for r in rs
                    if int(r['snr'])==s and int(r['phase'])==phase])
     assert pair.shape==(25,2)
     counts+=pair[rng.integers(25,size=(4000,25))].sum(axis=1)
    curves.append(counts)
   curves=np.array(curves)
   def threshold(line):
    i=np.flatnonzero(line>=50)[0]
    assert i>0
    return snr[i-1]+(50-line[i-1])*(snr[i]-snr[i-1])/(line[i]-line[i-1])
   gains=[threshold(sample[:,0])-threshold(sample[:,1]) for sample in curves.transpose(1,0,2)]
   print('QRM paired bootstrap 95%',np.percentile(gains,[2.5,97.5]))
  for line,color,style,name in [(b,'#007868','o-','PrimeSync nativo'),(a,'#9b411d','x--','Base')]:
   ax.plot(snr,line,style,color=color,label=name,markersize=5)
   crossings=[round(snr[i]+(50-line[i])*(snr[i+1]-snr[i])/(line[i+1]-line[i]),2)
              for i in range(len(line)-1) if line[i]<50<=line[i+1]]
   print(name,*crossings)
  ax.set(title=labels[c],xlabel='SNR nominale (dB)',ylabel='Decodifiche (%)',ylim=(-4,104))
  ax.grid(alpha=.18)
  ax.axhline(50,color='#788899',lw=.8)
info=next(axes)
info.axis('off')
info.legend(*ax.get_legend_handles_labels(),loc='upper left',frameon=False,fontsize=12)
info.text(.03,.62,'100 prove per punto e scenario\n20 livelli da −30 a −5 dB\nStesso rumore per ciascuna coppia\n\nRX a 1500 Hz, ricerca ±150 Hz\nInterferente a −9 dB, quattro fasi\n\nLe curve coincidenti si sovrappongono.\nDati sintetici, profondità 4.',va='top',linespacing=1.5)
fig.savefig(d/'curve.png',dpi=145)
