import csv, ctypes as ct, subprocess
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
from ft2_paired_10k import base,exe,cases
import sys
import re
def measure(job):
    mode,seed,c,s,n,msg,flag=job
    env=dict(base,DECODIUM_WEAK_TEST_FT2_SNR=str(s),DECODIUM_WEAK_TEST_TRIALS=str(n),
             FT2_BENCH_SEED_OFFSET=str(seed),DECODIUM_WEAK_TEST_MESSAGE=msg,
             FT2_BENCH_SINGLE_SLOT=str(int(mode!='replay')),DECODIUM_FT2_PRIMESYNC_V3=str(flag))
    env.update({'FT2_BENCH_'+k:str(v) for k,v in cases[c].items()})
    with subprocess.Popen([exe],env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True) as p:
        stdout,stderr=p.communicate(timeout=120)
        times=[ct.c_ulonglong() for _ in range(4)]
        if not ct.windll.kernel32.GetProcessTimes(ct.c_void_p(int(p._handle)),*[ct.byref(t) for t in times]):
            raise ct.WinError()
        cpu=sum(t.value for t in times[2:])/10000/n
        hits=re.findall(r'decode_us=\d+ hit=(\d)',stdout)
        assert len(hits)==n and (not p.returncode or re.search('unexpected_rows=[1-9]',stdout)),stderr[-200:]
        return [*job,hits.count('1'),re.search(r'unexpected_rows=(\d+)',stdout)[1],round(cpu,2)]
jobs=[('replay',seed,c,s,25,'CQ K1ABC FN42',v) for seed,c,s in [(2607150,'drift',-22),(2608750,'fade',-25)] for v in (0,1)]
for i in range(24):
    for v in (i%2,1-i%2):
        jobs.append(('holdout',4800000+i*25,'clean',-17-i%2,25,'CQ W9XYZ EN50' if i%4<2 else 'CQ K1ABC FN42',v))
with Path(sys.argv[1]).open('x',newline='') as f,ThreadPoolExecutor(6) as pool:
    w=csv.writer(f)
    w.writerow('mode seed case snr n msg v3 hits extra cpu_ms'.split())
    for row in pool.map(measure,jobs):
        w.writerow(row)
        f.flush()
