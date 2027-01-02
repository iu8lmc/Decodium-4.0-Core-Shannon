"""Windows FT2 paired bench: executable, new report folder, workers [--v2]."""
import csv
import ctypes
import os
from pathlib import Path
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

exe, folder = map(Path, sys.argv[1:3])
workers = int(sys.argv[3])
v2 = '--v2' in sys.argv[4:]
seed = int(os.getenv('FT2_STRESS_SEED', '8300000'))
folder.mkdir()
n = 100
# Ten disjoint 1000-slot strata, including single signals that leave noise
# after subtraction. Paired arms use identical noise and signal parameters.
cases = [
    ('noise', -15, 0, 0), ('bursts', -15, 0, 0),
    ('single', -9, 0, 0), ('single', -9, 42, 0), ('single', -13, -42, 0),
    ('single', -15, 0, 0), ('pair', -9, 0, 72), ('pair', -12, 12, 96),
    ('pair', -9, 42, 24), ('pair', -12, -42, -24)]
get_times = ctypes.WinDLL('kernel32', use_last_error=True).GetProcessTimes
get_times.argtypes = [ctypes.c_void_p] + [ctypes.POINTER(ctypes.c_ulonglong)] * 4


def arm(index, native):
    kind, snr, hz, ms = cases[index % 10]
    radius = 150 if (index//10)%2 == 0 else 1300
    env = {k:v for k,v in os.environ.items() if not k.startswith(('DECODIUM_', 'FT2_BENCH_'))}
    env.update(DECODIUM_FT2_SYNC2D='1', DECODIUM_WEAK_TEST_MODE='FT2',
               DECODIUM_WEAK_TEST_BENCH='1', DECODIUM_WEAK_TEST_TRIALS=str(n),
               DECODIUM_WEAK_TEST_FT2_SNR=str(-15 if kind=='pair' else snr),
               DECODIUM_WEAK_TEST_ACCEPT_MISS='1', FT2_BENCH_RADIUS_HZ=str(radius),
               FT2_BENCH_SEED_OFFSET=str(seed + index*n), FT2_BENCH_REPEATS='1')
    if v2:
        if not native:
            env['DECODIUM_FT2_COCHANNEL_MS'] = '0'
        if kind == 'pair':
            hz, ms = [(0,0),(.37,0),(-2.13,3),(1.2,-5)][index%10-6]
            env['FT2_BENCH_INTERFERER_PHASE_DEG'] = str(45*((index//10)%8))
    elif not native:
        env['DECODIUM_FT2_PRIMESYNC'] = '0'
    if not v2:
        env['DECODIUM_FT2_COCHANNEL_MS'] = '0'
    if kind in ('noise','bursts'):
        env.update(FT2_BENCH_NOISE_ONLY='1', FT2_BENCH_VARIABLE_NOISE=str(int(kind=='bursts')))
    if kind == 'pair':
        env.update(FT2_BENCH_INTERFERER_HZ=str(hz), FT2_BENCH_INTERFERER_MS=str(ms),
                   FT2_BENCH_INTERFERER_SNR=str(snr))
    if kind == 'single':
        env['FT2_BENCH_OFFSET_HZ'] = str(hz)
    path = folder / f'{index:03}-{native}.log'
    with path.open('w') as log:
        proc = subprocess.Popen([exe], env=env, stdout=log, stderr=subprocess.STDOUT)
        try:
            code = proc.wait(timeout=300)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            raise
        times = [ctypes.c_ulonglong() for _ in range(4)]
        if not get_times(int(proc._handle), *map(ctypes.byref,times)):
            raise ctypes.WinError(ctypes.get_last_error())
    cpu = sum(t.value for t in times[2:])/10000
    text = path.read_text(errors='replace')
    trials = text.split('decode start')[1:]
    if len(trials)!=n or 'unexpected_rows=' not in text:
        raise RuntimeError(path)
    rows = []
    for i,block in enumerate(trials):
        us,hit = map(int,re.search(r'decode_us=(\d+) hit=(\d)',block).groups())
        msgs = re.findall(r'FT2 row: .*?text="([^"]*)"',block)
        allowed = {'CQ K1ABC FN42'} if kind=='single' else {'CQ K1ABC FN42','CQ W9XYZ EN50'} if kind=='pair' else set()
        if len(msgs) != block.count('FT2 row:'):
            raise ValueError(f'Unexpected row syntax in {path}')
        bad = sum(m not in allowed for m in msgs)
        rows.append([index*n+i,kind,radius,native,hit,int('CQ W9XYZ EN50' in msgs),
                     bad,len(msgs)-len(set(msgs)),us,cpu/n])
    if code and not any(r[6] for r in rows):
        raise RuntimeError(path)
    return rows


def pair(i):
    first = (i//20+i)%2
    return arm(i,first)+arm(i,1-first)


with (folder/'slots.csv').open('w',newline='') as f, ThreadPoolExecutor(workers) as pool:
    w = csv.writer(f)
    w.writerow('slot kind radius native hit other unexpected duplicate us cpu_ms_per_slot_in_batch'.split())
    for i, rows in enumerate(pool.map(pair, range(100)),1):
        w.writerows(rows)
        f.flush()
        if i%10==0:
            print(i*n, 'paired slots', flush=True)
