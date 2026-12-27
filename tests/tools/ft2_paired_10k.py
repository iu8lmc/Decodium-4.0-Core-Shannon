"""Run from repository root with Python 3. Uses native FT2 weak decode test."""
import csv,os,re,subprocess,sys,hashlib
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
exe=Path('build_mingw64_1006/tests/test_ftx_weak_decode.exe').resolve()
base={k:v for k,v in os.environ.items() if not k.startswith(('DECODIUM_', 'FT2_BENCH_'))}
base.update(PATH='C:/msys64/mingw64/bin;'+os.environ['PATH'],DECODIUM_WEAK_TEST_MODE='FT2',
    DECODIUM_WEAK_TEST_BENCH='1',DECODIUM_WEAK_TEST_ACCEPT_MISS='1',DECODIUM_FT2_SYNC2D='1',
    DECODIUM_FT2_ACCUMULO='0',DECODIUM_FT2_LOCAL_NOISE='1',FT2_BENCH_RADIUS_HZ='150',
    FT2_BENCH_REPEATS='1',FT2_BENCH_SINGLE_SLOT='1',DECODIUM_WEAK_TEST_MESSAGE='CQ K1ABC FN42')
levels=[-5,-8,-10,*range(-11,-26,-1),-27,-30]
cases={'clean':{},'drift':{'INTRA_DRIFT_HZ':2},'fade':{'FADE_DB':12},
 'qrm':{'INTERFERER_HZ':65},'overlap':{'INTERFERER_HZ':0},'noise':{'NOISE_ONLY':1}}
def run(job, compare_v3=False):
 i,c,s,p=job
 seed=2600000+i*25
 env=dict(base,DECODIUM_WEAK_TEST_FT2_SNR=str(s),DECODIUM_WEAK_TEST_TRIALS='25',FT2_BENCH_SEED_OFFSET=str(seed))
 env.update({'FT2_BENCH_'+k:str(v) for k,v in cases[c].items()})
 if c in ('qrm','overlap'):
  env.update(FT2_BENCH_INTERFERER_SNR='-9',FT2_BENCH_INTERFERER_MS='0',FT2_BENCH_INTERFERER_PHASE_DEG=str(p*90))
 results={}
 for v in (i%2,1-i%2):
  e=env.copy()
  if compare_v3:
   e.update(DECODIUM_FT2_PRIMESYNC_V3=str(v))
  elif not v:e.update(DECODIUM_FT2_PRIMESYNC='0',DECODIUM_FT2_COCHANNEL_MS='0')
  r=subprocess.run([exe],env=e,capture_output=True,text=True,timeout=180)
  blocks=r.stdout.split('decode start')[1:]
  if len(blocks)!=25 or (r.returncode and not re.search('unexpected_rows=[1-9]|noise-only rows=[1-9]',r.stdout)):
   raise RuntimeError((job,r.stdout[-500:],r.stderr[-300:]))
  rows=[]
  for b in blocks:
   us=int(re.search(r'decode_us=(\d+)',b)[1])
   texts=[x.strip() for x in re.findall(r'FT2 row:.*?text="([^"]*)"',b)]
   assert len(texts)==b.count('FT2 row:')
   hit=int(c!='noise' and 'CQ K1ABC FN42' in texts)
   other=int(c in ('qrm','overlap') and 'CQ W9XYZ EN50' in texts)
   rows.append([hit,other,len(texts)-hit-other,us,'|'.join(texts)])
  results[v]=rows
 return [[c,s if c!='noise' else '',p*90,seed+j,*a,*b] for j,(a,b) in enumerate(zip(results[0],results[1]))]
if __name__=='__main__':
 jobs=[(c,s,p) for s in levels for c in cases if c!='noise' for p in range(4)]+[('noise',-15,0)]*40
 out=Path(sys.argv[1] if len(sys.argv)>1 else 'output/ft2-10k')
 out.mkdir(parents=True,exist_ok=True)
 with (out/'run.csv').open('x',newline='') as f,ThreadPoolExecutor(12) as pool:
  (out/'decoder.sha256').write_text(hashlib.sha256(exe.read_bytes()).hexdigest()+'  '+exe.name+'\n')
  w=csv.writer(f)
  w.writerow('case snr phase seed a other_a extra_a us_a texts_a b other_b extra_b us_b texts_b'.split())
  for rows in pool.map(run,[(i,*job) for i,job in enumerate(jobs)]):
   w.writerows(rows)
   f.flush()
