"""Offline proxy only. Re-synthesize near-frequency pairs from a local ALL.TXT.
No recorded audio is recovered. Report omits messages, calls and timestamps.
"""
from collections import defaultdict, Counter
from concurrent.futures import ThreadPoolExecutor
from itertools import combinations
from pathlib import Path
import csv
import os
import re
import subprocess
import sys
import tempfile
import wave

import numpy as np
from scipy.signal import hilbert

tools, log, report = map(Path, sys.argv[1:4])
env = {k:v for k,v in os.environ.items() if not k.startswith('DECODIUM_')}
env.update(DECODIUM_FT2_SYNC2D='1', DECODIUM_FT2_ACCUMULO='0', DECODIUM_FT2_LOCAL_NOISE='1')
groups = defaultdict(set)
with log.open(errors='replace') as source:
    for line in source:
        a = line.split()
        if len(a)<8 or a[2:4]!=['Rx','FT2'] or '?' in line:
            continue
        try:
            row = int(a[4]),int(a[6]),round(float(a[5])*1000),' '.join(a[7:])
        except ValueError:
            continue
        groups[a[0],a[1]].add(row)
pairs = [(a,b) for group in groups.values() for a,b in combinations(sorted(group),2)
         if a[3]!=b[3] and abs(a[1]-b[1])<=7]


def run(job):
    idx,(a,b) = job
    delta = b[2]-a[2]
    base = [idx,b[1]-a[1],delta,a[0],b[0]]
    if not (160<=a[1]<=2990) or abs(delta)>1100:
        return [base+['outside_frame_or_band']]
    with tempfile.TemporaryDirectory() as tmp:
        path=Path(tmp)/'slot.wav'
        signals=[]
        for snr,hz,dt,msg in (a,b):
            ms = 600 + (dt-(a[2]+b[2])/2)
            result=subprocess.run([tools/'ft2_make_test_wav.exe','--freq',str(hz),
                '--message',msg,'--offset-ms',str(ms),path],env=env,capture_output=True,timeout=10)
            if result.returncode or ('message: '+msg) not in result.stdout.decode(errors='replace').splitlines():
                return [base+['not_reencoded']]
            with wave.open(str(path)) as src:
                signal=np.frombuffer(src.readframes(45000),dtype='<i2').astype(float)
            # Normalize active burst power relative to unit-variance noise at 12 kHz.
            signals.append(signal / np.sqrt(signal@signal/30240) * np.sqrt(2500/6000)*10**(snr/20))
        rows=[]
        for trial in range(4):
            rng=np.random.default_rng(14000000+idx*4+trial)
            mix=signals[0]+(hilbert(signals[1])*np.exp(1j*rng.uniform(0,2*np.pi))).real+rng.normal(size=45000)
            with wave.open(str(path),'wb') as dst:
                dst.setparams((1,2,12000,0,'NONE',''))
                dst.writeframes(np.rint(mix*(30000/np.max(np.abs(mix)))).astype('<i2').tobytes())
            row=base+['simulated',trial]
            for native in (False,True):
                e=env.copy()
                if not native:e['DECODIUM_FT2_COCHANNEL_MS']='0'
                text=subprocess.run([tools/'ft2_stage_compare.exe','--stages','7','--ndepth','4',
                    '--nfqso',str(a[1]),'--nfa',str(a[1]-150),'--nfb',str(a[1]+150),path],
                    env=e,capture_output=True,check=True,timeout=30).stdout.decode(errors='replace')
                decoded=re.findall(r'freq=\s*(\d+).*?decoded="([^"]*)"',text)
                assert len(decoded)==int(re.search(r'stage 7: nout=(\d+)',text)[1])
                row.extend(int(any(msg==s[3] and abs(int(h)-s[1])<=6 for h,msg in decoded)) for s in (a,b))
                row.append(sum(msg not in (a[3],b[3]) for h,msg in decoded))
            rows.append(row)
        return rows


with report.open('x',newline='') as fp, ThreadPoolExecutor(6) as pool:
    w=csv.writer(fp)
    w.writerow('pair delta_hz delta_ms snr_a snr_b status trial a1 b1 unexpected1 a2 b2 unexpected2'.split())
    results=[]
    for batch in pool.map(run,enumerate(pairs)):
        w.writerows(batch)
        results.extend(batch)
    print('groups',len(groups),'pairs',len(pairs),Counter(r[5] for r in results))
    print('a1 b1 unexpected1 a2 b2 unexpected2',[sum(r[i] for r in results if r[5]=='simulated') for i in range(7,13)])
