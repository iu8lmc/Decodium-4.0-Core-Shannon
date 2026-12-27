"""Paired Windows benchmark for V2, V3 and V4. Pass an unused CSV path."""
import csv
import ctypes as ct
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from ft2_paired_10k import base, exe, cases

def measure(job):
    case, snr, seed, message, phase, version, offset, delay = job
    env = dict(base, DECODIUM_WEAK_TEST_FT2_SNR=str(snr), DECODIUM_WEAK_TEST_TRIALS='25',
               FT2_BENCH_SEED_OFFSET=str(seed), DECODIUM_WEAK_TEST_MESSAGE=message,
               FT2_BENCH_OFFSET_HZ=str(offset), FT2_BENCH_OFFSET_MS=str(delay),
               FT2_BENCH_INTERFERER_PHASE_DEG=str(phase), FT2_BENCH_INTERFERER_SNR='-9',
               DECODIUM_FT2_PRIMESYNC_V3=str(int(version == 3)),
               DECODIUM_FT2_PRIMESYNC_V4=str(int(version == 4)))
    env.update({'FT2_BENCH_'+k:str(v) for k,v in cases[case].items()})
    with subprocess.Popen([exe], env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True) as p:
        stdout, stderr = p.communicate(timeout=180)
        times = [ct.c_ulonglong() for _ in range(4)]
        if not ct.windll.kernel32.GetProcessTimes(ct.c_void_p(int(p._handle)), *[ct.byref(t) for t in times]):
            raise ct.WinError()
        cpu = sum(t.value for t in times[2:])/250000
        blocks = stdout.split('decode start')[1:]
        if len(blocks)!=25 or (p.returncode and not re.search('unexpected_rows=[1-9]|noise-only rows=[1-9]',stdout)):
            raise RuntimeError((job, stdout[-500:], stderr[-200:]))
        rows = []
        for j, b in enumerate(blocks):
            texts = [t.strip() for t in re.findall(r'FT2 row:.*?text="([^"]*)"',b)]
            assert len(texts)==b.count('FT2 row:')
            hit = int(case!='noise' and message in texts)
            other = int(case in ('overlap','qrm') and 'CQ W9XYZ EN50' in texts)
            us = int(re.search(r'decode_us=(\d+)', b)[1])
            rows.append([case,snr,seed+j,message,phase,version,hit,other,len(texts)-hit-other,
                         us,round(cpu,3),'|'.join(texts),offset,delay])
        return rows

if __name__ == '__main__':
    jobs = []
    cq = ['CQ K1ABC FN42','CQ W1AW FN31']
    direct = ['K1ABC W9XYZ -12','W1AW K1ABC R-15']
    scenarios = [('clean',-17,cq),('clean',-18,cq),('clean',-16,direct),
                          ('clean',-17,direct),('drift',-16,cq),('fade',-15,cq),
                          ('overlap',-15,cq),('overlap',-12,cq),('qrm',-15,cq),('noise',-15,cq)]
    holdout = '--holdout' in sys.argv
    if holdout:
        cq = ['CQ G4ABC IO91','CQ JA1ABC PM95']
        direct = ['G4ABC JA1ABC -09','JA1ABC G4ABC RR73']
        scenarios = [('clean',-17,cq),('clean',-18,cq),('clean',-17,direct),('noise',-15,cq)]
    for case,snr,msgs in scenarios:
        for i in range(16 if holdout else 12):
            idx = len(jobs)//3
            start = 7300000 if holdout else 6200000
            offset = [-3,-1,1,3][i%4] if holdout else 0
            delay = [-90,-30,30,90][i//4] if holdout else 0
            for k in range(3):
                jobs.append((case,snr,start+25*idx,msgs[(i//4+i)%2],90*(i%4),2+(idx+k)%3,offset,delay))
    with open(sys.argv[1],'x',newline='') as f, ThreadPoolExecutor(12) as pool:
        w = csv.writer(f)
        w.writerow('case snr seed message phase v hit other extra us cpu_ms texts hz ms'.split())
        for batch in pool.map(measure,jobs):
            w.writerows(batch)
            f.flush()
