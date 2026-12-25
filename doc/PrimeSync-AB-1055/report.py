from pathlib import Path
import csv,os,hashlib,zipfile,statistics as st,datetime,collections
os.chdir(Path(__file__).parent)
def read(d,name):
 with open(d+'/'+name+'.csv',encoding='utf-8-sig') as f:return list(csv.DictReader(f,delimiter=';'))
def save(file,header,rows):
 with open(file,'w',encoding='utf-8-sig',newline='') as f:
  w=csv.writer(f,delimiter=';');w.writerow(header.split());w.writerows(rows)
def sha(f):return hashlib.sha256(Path(f).read_bytes()).hexdigest()
rev='c395b9924d4d1751c8d72fc959d583369bfae89e'
t=[]; sets={}
for d in ['main','repeat']:
 r=read(d,'slot')
 assert len(r)==241
 assert [x['file'] for x in r[:240]]==[(datetime.datetime(2026,8,27,16,57)+datetime.timedelta(seconds=15*i)).strftime('%y%m%d_%H%M%S') for i in range(240)]
 sets[d]={(x['file'],x['modo'],x['messaggio']) for x in read(d,'decodifiche')}
 ex=read(d,'fuori_manifest')
 for name,p in [('40',r[:40]),('240',r[:240]),('crowded',r[240:])]:
  c=[sum(int(x[k]) for x in p) for k in 'OFF ON entrambe solo_ON solo_OFF netto'.split()]
  assert c[0]==c[2]+c[4] and c[1]==c[2]+c[3] and c[5]==c[3]-c[4]
  out=[sum(x['modo']==m for x in ex) for m in ['OFF','ON']] if name=='crowded' else ['ND','ND']
  stats=[sum(int(x[k]) for x in p) for k in 'tentativi timeout marcati solo_ON_non_marcati'.split()]
  ms=[int(x['ms_retry']) for x in p]
  t.append([d,name,len(p),*c,*out,500,rev,*stats,min(ms),st.median(ms),max(ms),max(int(x[k]) for x in p for k in ['ms_ON','ms_OFF'])])
  print(d,name,c,out,stats,min(ms),st.median(ms),max(ms),t[-1][-1])
save('risultati.csv','serie corpus slot OFF ON entrambe solo_ON solo_OFF netto fuori_OFF fuori_ON budget_ms commit tentativi timeout marcati solo_ON_non_marcati min_retry_ms mediana_retry_ms max_retry_ms max_totale_ms',t)
delta=sets['main']^sets['repeat']
print('differences',len(delta))
save('confronto_repliche.csv','file modo messaggio presente_solo_in',[[*x,'main' if x in sets['main'] else 'repeat'] for x in sorted(delta)])
extra=read('main','solo_ON')
print('extra',len(extra),'incomplete',sum('<...>' in x['messaggio'] for x in extra),'snr',collections.Counter(x['SNR_dB'] for x in extra),'slots',len(set(x['file'] for x in extra)))
for d in ['main','repeat']:
 print(d,'raw',len(read(d,'decodifiche')),'unique',len(sets[d]))
files=[Path(n) for n in ['risultati.csv','confronto_repliche.csv','metodo.md','replay.cpp','run.py','summary.py','report.py','build.cmd','ft8_onair_1h/SHA256SUMS','crowded_band/SHA256SUMS','crowded_band/ft8_full_band_truth.tsv']]
for d in ['main','repeat']:
 files+=sorted(Path(d).glob('*.csv'))+sorted(Path(d).glob('*.txt'))
import html
def tab(name,keys):
 rows=read('main',name)
 def row(vals,tag):
  return '<tr>'+''.join('<'+tag+'>'+html.escape(str(x))+'</'+tag+'>' for x in vals)+'</tr>'
 return '<div><table><thead>'+row(keys.split(),'th')+'</thead><tbody>'+''.join(row([r[k] for k in keys.split()],'td') for r in rows)+'</tbody></table></div>'
page="""<!doctype html><html lang="it"><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><title>PrimeSync FT8 | IU8LMC 1.0.1055</title>
<style>body{margin:3% auto;padding:0 16px;max-width:1080px;background:#101b28;color:#e3eff7;font:16px/1.5 system-ui}h1{font-size:clamp(25px,4vw,40px);margin:10px 0}h2{font-size:20px;margin-top:30px}b,a,small{color:#69e0c5}div{overflow:auto;max-height:68vh}table{width:100%;border-collapse:collapse;white-space:nowrap;font:14px/1.55 Consolas,monospace}th,td{text-align:left;padding:7px 10px}th{position:sticky;top:0;background:#28516b}tr:nth-child(even){background:#192c40}input{font:inherit;padding:5px 10px;margin-bottom:12px}</style>
<small>IU8LMC &nbsp; / &nbsp; DECODIUM 1.0.1055 &nbsp; / &nbsp; c395b992</small>
<h1>PrimeSync FT8 | 240 slot</h1>"""
off,on,both,gain,loss,net=t[1][3:9]
page+=f"<p><b>{off} OFF &rarr; {on} ON (netto {net:+d})</b> | {both} comuni, {gain} solo ON, {loss} solo OFF. La correttezza dei messaggi aggiuntivi resta da verificare.</p>"
page+="""<p><a href="https://ce3tsk.com/download/wav/">CE3TSK</a> &middot; 27 agosto 2026, 14,074 MHz &middot; PCM 12 kHz mono 16 bit &middot; 50-3650 Hz &middot; profondit&agrave; 4 &middot; 1 thread &middot; AP OFF &middot; IU8LMC, grid non usato &middot; Costas 6-21 match &middot; retry massimo 500 ms.</p>
<h2>Solo ON &middot; prima serie</h2><input placeholder="Cerca nominativo o UTC" aria-label="Filtra i recuperi" oninput="for(let r of document.querySelectorAll('div:first-of-type tbody tr'))r.hidden=!r.textContent.toUpperCase().includes(this.value.toUpperCase())">"""
page+=tab('solo_ON','UTC messaggio SNR_dB Hz DT_s qualita')
page+=f"<h2>Crowded FT8 | 104 messaggi di riferimento</h2><p>OFF {t[2][3]}, ON {t[2][4]}. Fuori manifest: OFF {t[2][9]}, ON {t[2][10]}. Possibili falsi positivi.</p>"
page+=tab('fuori_manifest','modo messaggio SNR_dB Hz DT_s')
page+='<h2>Singoli slot &middot; prima serie</h2>'+tab('slot','UTC OFF ON entrambe solo_ON solo_OFF netto ms_retry ms_OFF ms_ON')
page+='<p>Messaggi distinti per slot e testo. Verifica a ordine invertito: '+str(len(delta))+' differenze tra gli insiemi (slot, modo, testo).</p></html>'
Path('risultati.html').write_text(page,encoding='utf8')
files.append(Path('risultati.html'))
Path('SHA256.txt').write_text(''.join(sha(f)+'  '+str(f).replace(chr(92),'/')+'\n' for f in files+list(map(Path,['replay.exe','ft8_onair_1h.zip','crowded_band.zip']))))
with zipfile.ZipFile('PrimeSync-AB-1055.zip','w',zipfile.ZIP_DEFLATED) as z:
 for f in files+[Path('SHA256.txt')]:z.write(f)
with zipfile.ZipFile('PrimeSync-AB-1055.zip') as z:assert z.testzip() is None
