"""FT2 cochannel lab: executable, CSV, seed, trials/phase, fractions.

Prefix a fraction with s for separate sync estimation or t for the same
estimator with a timestamp-limited second pass. Set V2_TARGET
to select a different target message. The other station sends CQ W9XYZ EN50.
"""
from concurrent.futures import ThreadPoolExecutor
import csv
import os
import re
from statistics import median
import subprocess
import sys

def simulate(exe, seed, n, deg, fraction, channel=None):
    native = fraction == 'native'
    if native:
        fraction = '0'
    env = {k:v for k,v in os.environ.items() if not k.startswith(('FT2_BENCH_', 'DECODIUM_'))}
    env.update(DECODIUM_WEAK_TEST_MODE='FT2', DECODIUM_WEAK_TEST_BENCH='1',
               DECODIUM_WEAK_TEST_MESSAGE=os.getenv('V2_TARGET','CQ K1ABC FN42'),
               DECODIUM_FT2_SYNC2D='1', DECODIUM_WEAK_TEST_ACCEPT_MISS='1',
               DECODIUM_WEAK_TEST_FT2_SNR='-15', DECODIUM_WEAK_TEST_TRIALS=str(n),
               FT2_BENCH_SEED_OFFSET=str(int(seed)+deg//45*n), FT2_BENCH_RADIUS_HZ='150',
               FT2_BENCH_REPEATS='1', FT2_BENCH_INTERFERER_HZ='0',
               FT2_BENCH_INTERFERER_SNR='-9', FT2_BENCH_INTERFERER_MS='0',
               FT2_BENCH_INTERFERER_PHASE_DEG=str(deg), FT2_BENCH_CANCEL_FRACTION=fraction.lstrip('st'),
               FT2_BENCH_SEPARATE_SYNC=str(int(fraction.startswith(('s','t')))),
               FT2_BENCH_COCHANNEL='2' if fraction.startswith('t') else str(int(float(fraction.lstrip('s'))>0)))
    if channel:
        env.update({'FT2_BENCH_'+key: str(value) for key,value in channel.items()})
    if not native:
        env['DECODIUM_FT2_COCHANNEL_MS'] = '0'
    p = subprocess.run([exe], env=env, capture_output=True, text=True, timeout=180)
    blocks = p.stdout.split('decode start')[1:]
    if p.returncode or len(blocks)!=n or 'unexpected_rows=0' not in p.stdout:
        raise RuntimeError(p.stderr + p.stdout)
    rows=[]
    for i, block in enumerate(blocks):
        us,hit = map(int,re.search(r'decode_us=(\d+) hit=(\d)',block).groups())
        if block.count('FT2 row:') != hit + int('CQ W9XYZ EN50' in block):
            raise RuntimeError(block)
        rows.append((deg, 'native' if native else fraction, i, hit, int('CQ W9XYZ EN50' in block), us))
    return rows


if __name__ == '__main__':
    exe, report, seed, n, *fractions = sys.argv[1:]
    jobs = [(d,f) for d in range(0,360,45) for f in ['0',*fractions]]
    with ThreadPoolExecutor(8) as pool, open(report,'x',newline='') as fp:
        writer=csv.writer(fp)
        writer.writerow('phase fraction trial weak strong us'.split())
        for batch in pool.map(lambda job: simulate(exe, seed, int(n), *job),jobs):
            writer.writerows(batch)
            fp.flush()
            print(*batch[0][:2],sum(r[3] for r in batch),sum(r[4] for r in batch),
                  round(median(r[5] for r in batch)/1000,1),flush=True)
