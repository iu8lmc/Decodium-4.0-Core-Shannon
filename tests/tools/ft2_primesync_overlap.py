"""Paired FT2 overlap test. Pass the test_ftx_weak_decode executable and trial count."""
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from statistics import median

exe = sys.argv[1]
n = int(sys.argv[2]) if len(sys.argv) > 2 else 32
seed = int(sys.argv[3]) if len(sys.argv) > 3 else 321000


def run(case, flag):
    hz, ms, snr = case
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(('DECODIUM_', 'FT2_BENCH_'))}
    if flag is not None:
        env['DECODIUM_FT2_PRIMESYNC'] = str(flag)
    env.update(DECODIUM_WEAK_TEST_ACCEPT_MISS='1', DECODIUM_FT2_SYNC2D='1',
               DECODIUM_WEAK_TEST_MODE='FT2', DECODIUM_WEAK_TEST_BENCH='1',
               DECODIUM_WEAK_TEST_FT2_SNR='-15', DECODIUM_WEAK_TEST_TRIALS=str(n),
               FT2_BENCH_RADIUS_HZ=sys.argv[4] if len(sys.argv)>4 else '150', FT2_BENCH_REPEATS='1',
               FT2_BENCH_SEED_OFFSET=str(seed), FT2_BENCH_INTERFERER_HZ=str(hz),
               FT2_BENCH_INTERFERER_MS=str(ms), FT2_BENCH_INTERFERER_SNR=str(snr))
    proc = subprocess.run([exe], env=env, capture_output=True, text=True)
    stats = re.findall(r'decode_us=(\d+) hit=([01])', proc.stdout)
    if len(stats) != n or 'unexpected_rows=0' not in proc.stdout or proc.returncode:
        raise RuntimeError(proc.stderr + proc.stdout)
    other = {i for i, block in enumerate(proc.stdout.split('decode start')[1:])
             if 'CQ W9XYZ EN50' in block}
    return {i for i, (_, hit) in enumerate(stats) if hit == '1'}, other, median(int(t) for t, _ in stats)


def compare(case):
    a, x, t = run(case, 0)
    c, z, v = run(case, 1)
    b, y, u = run(case, None)
    return (case, len(a), len(c), len(b), len(b-a), len(a-b), len(b-c), len(c-b),
            len(x), len(z), len(y), len(y-x), len(x-y),
            round(t/1000, 1), round(v/1000, 1), round(u/1000, 1))


print('n', n, 'seed', seed, '(Hz,ms,dB) target off/pairs/native +/-off +/-pairs other off/pairs/native +/-off median ms off/pairs/native')
with ThreadPoolExecutor(3) as pool:
    for row in pool.map(compare, [(0, 0, -9), (0, 72, -9), (42, 24, -9),
                                  (-42, -24, -12), (12, 96, -12), (5, 48, -15)]):
        print(*row, flush=True)
