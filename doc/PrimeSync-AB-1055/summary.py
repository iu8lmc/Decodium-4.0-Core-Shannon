from pathlib import Path
import re,csv,os,statistics as st,sys,hashlib
os.chdir(Path(__file__).parent)
d=Path(sys.argv[1])
truth={r['message'] for r in csv.DictReader(open('crowded_band/ft8_full_band_truth.tsv'),delimiter='\t')}
assert len(truth)==104
rows=[];details=[];allrows=[];ex=[];tim=[];tags=[]
def read(f,m):
 s=(d/(f+'_'+m+'.txt')).read_text()
 assert 'END\t' in s and 'depth=4 nfa=50 nfb=3650' in s
 t=int(re.search(r'END\t(\d+)',s)[1])
 hits=set(re.findall(r'^P\t(.+)',s,re.M))
 dec={}
 for line in s.splitlines():
  if not line.startswith('D\t'):continue
  _,snr,hz,dt,q,msg=line.split('\t')
  msg=' '.join(msg.split())
  dec.setdefault(msg,[snr,hz,dt,q])
  allrows.append([f,m,msg,snr,hz,dt,q,int(msg in hits)])
 trace=re.search(r'PrimeSync attempts=(\d+) returned=(\d+) added=(\d+) ms=(\d+)',s)
 assert m=='ON' or (not trace and not hits)
 if trace:assert len(hits)==int(trace[3])
 return dec,hits,t,([int(x) for x in trace.groups()] if trace else [0,0,0,0]),int('[FT8 PrimeSync] timeout' in s)
for p in sorted(d.glob('*_ON.txt')):
 f=p.stem[:-3]
 if not (d/(f+'_OFF.txt')).exists():continue
 a,_,ta,_,_=read(f,'OFF'); b,h,tb,tr,to=read(f,'ON')
 A=set(a);B=set(b);x=B-A;y=A-B
 utc=f[-6:] if f.startswith('26') else 'crowded'
 if utc!='crowded':utc=utc[:2]+':'+utc[2:4]+':'+utc[4:]
 else:
  for mode,v in [('OFF',a),('ON',b)]:
   for msg in sorted(v.keys()-truth):ex.append([f,mode,msg,*v[msg]])
 for mode,ms,v in [('ON',x,b),('OFF',y,a)]:
  for msg in sorted(ms):details.append([f,utc,mode,msg,*v[msg],int(msg in h)])
 rows.append([f,utc,len(A),len(B),len(A&B),len(x),len(y),len(x)-len(y),ta,tb,*tr,to,len(h),len(x-h)])
def save(name,head,body):
 with (d/(name+'.csv')).open('w',newline='',encoding='utf-8-sig') as file:
  w=csv.writer(file,delimiter=';');w.writerow(head.split());w.writerows(body)
save('slot','file UTC OFF ON entrambe solo_ON solo_OFF netto ms_OFF ms_ON tentativi restituiti aggiunti ms_retry timeout marcati solo_ON_non_marcati',rows)
hd='file UTC solo messaggio SNR_dB Hz DT_s qualita PrimeSync'
save('differenze',hd,details);save('solo_ON',hd,[r for r in details if r[2]=='ON'])
save('decodifiche','file modo messaggio SNR_dB Hz DT_s qualita PrimeSync',allrows)
save('fuori_manifest','file modo messaggio SNR_dB Hz DT_s qualita',ex)
air=[r for r in rows if r[1]!='crowded']
for part in [air[:40],air,[r for r in rows if r[1]=='crowded']]:
 if part: print(len(part),[sum(r[j] for r in part) for j in [2,3,4,5,6,7,10,12,14,15,16]],'maxms',max(max(r[8:10]) for r in part),'retry',min(r[13] for r in part),max(r[13] for r in part))
print('outside',ex[:6],'raw',len(allrows),'distinct',sum(r[2]+r[3] for r in rows))
