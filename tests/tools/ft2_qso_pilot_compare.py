"""Compare V4 with the QSO pilot, or compare pilot timing retries with --fast."""
import csv
import ctypes
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from ft2_paired_10k import base, exe

def run(job):
    case, msg, progress, snr, seed, my, dx, hz, delay = job
    env = dict(base, DECODIUM_WEAK_TEST_MESSAGE=msg, DECODIUM_WEAK_TEST_TRIALS='25',
               FT2_BENCH_SEED_OFFSET=str(seed), FT2_BENCH_MYCALL=my, FT2_BENCH_DXCALL=dx,
               FT2_BENCH_PROGRESS=str(progress), FT2_BENCH_NOISE_ONLY=str(int(case=='noise')),
               DECODIUM_WEAK_TEST_FT2_SNR=str(snr), DECODIUM_FT2_PRIMESYNC_V4='1',
               FT2_BENCH_OFFSET_MS=str(delay), FT2_BENCH_OFFSET_HZ=str(hz))
    if case=='overlap':
        env.update(FT2_BENCH_INTERFERER_HZ='0', FT2_BENCH_INTERFERER_SNR=str(hz),
                   FT2_BENCH_INTERFERER_PHASE_DEG=str(delay),
                   FT2_BENCH_OFFSET_HZ='0', FT2_BENCH_OFFSET_MS='0')
    results = {}
    for flag in (seed%2,1-seed%2):
        fast = '--fast' in sys.argv
        env['DECODIUM_FT2_QSO_PILOT'] = '1' if fast else str(flag)
        reference = next((arg.split('=',1)[1] for arg in sys.argv if arg.startswith('--reference=')),None)
        env['DECODIUM_FT2_QSO_FAST'] = str(int(fast)) if reference else (str(flag) if fast else '0')
        if reference:
            env['DECODIUM_FT2_QSO_PILOT'] = '1'
        cpu = ''
        with subprocess.Popen([reference if reference and not flag else exe],env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True) as proc:
            stdout, stderr = proc.communicate(timeout=120)
            if sys.platform == 'win32':
                times = [ctypes.c_ulonglong() for _ in range(4)]
                if not ctypes.windll.kernel32.GetProcessTimes(ctypes.c_void_p(int(proc._handle)),
                                                             *[ctypes.byref(t) for t in times]):
                    raise ctypes.WinError()
                cpu = round(sum(t.value for t in times[2:])/250000, 3)
            p = subprocess.CompletedProcess(proc.args,proc.returncode,stdout,stderr)
        blocks = p.stdout.split('decode start')[1:]
        if len(blocks)!=25 or (p.returncode and not re.search('unexpected_rows=[1-9]|noise-only rows=[1-9]',p.stdout)):
            raise RuntimeError((job,p.stdout[-400:],p.stderr[-200:]))
        results[flag] = []
        for b in blocks:
            texts = [t.strip() for t in re.findall(r'FT2 row:.*?text="([^"]*)"',b)]
            assert len(texts)==b.count('FT2 row:')
            hit = int(case!='noise' and msg in texts)
            us = int(re.search(r'decode_us=(\d+)',b)[1])
            other = int(case=='overlap' and 'CQ W9XYZ EN50' in texts)
            results[flag].append([hit,len(texts)-hit-other,us,'|'.join(texts),cpu,other])
    offsets = [0,0,hz,delay] if case=='overlap' else [hz,delay,'','']
    return [[case,msg,progress,snr,seed+i,my,dx,*offsets,*a,*b]
            for i,(a,b) in enumerate(zip(results[0],results[1]))]

if __name__=='__main__':
    check = '--holdout' in sys.argv
    jobs = []
    for case,tail,progress in [('report','-12',1),('reply','R-15',2),('RR73','RR73',3),
                                ('73','73',4),('wrong','R-08',2),('local','-09',0),
                                ('cq','FN31',0),('noise','RR73',3)]:
        for i in range(12 if check else 6):
            my,dx = (('G4ABC','JA1ABC') if i%2 else ('W1AW','N0ABC')) if check else ('K1ABC','W9XYZ')
            msg = f'{my} {dx} {tail}' if case!='cq' else f'CQ {dx} {tail}'
            if case=='wrong': dx='K9ABC'
            if case in ('local','cq'): dx=''
            snr = -17-(i//2)%2 if check else -17
            seed = (8400000 if check else 8100000)+25*len(jobs)
            jobs.append((case,msg,progress,snr,seed,my,dx,[-2,0,2][i%3] if check else 0,
                         [-60,60][(i//3)%2] if check else 0))
    if '--challenge' in sys.argv:
        jobs = []
        for case,msg in [('late_report','K1ABC W9XYZ -07'),('late_reply','K1ABC W9XYZ R-11'),
                         ('other_rx','N0ABC W9XYZ RR73'),('other_tx','K1ABC N0ABC 73'),
                         ('other_pair','G4ABC JA1ABC RR73'),('noise','K1ABC W9XYZ 73')]:
            for i in range(12 if case!='noise' else 40):
                jobs.append((case,msg,3+i%2,[-14,-17,-19][i%3],9100000+25*len(jobs),
                             'K1ABC','W9XYZ',0,0))
    if '--overlap' in sys.argv:
        jobs = [('overlap','K1ABC G4ABC R-11',2,snr,9600000+25*(16*i+j),
                 'K1ABC','G4ABC',other,45*(j%8))
                for i,(snr,other) in enumerate([(-15,-9),(-9,-15),(-12,-12)])
                for j in range(16)]
    with open(sys.argv[1],'x',newline='') as f,ThreadPoolExecutor(12) as pool:
        w=csv.writer(f)
        w.writerow('case message progress snr seed my dx hz ms other_snr phase_deg a extra_a us_a texts_a cpu_a other_a b extra_b us_b texts_b cpu_b other_b'.split())
        for batch in pool.map(run,jobs):
            w.writerows(batch)
            f.flush()
