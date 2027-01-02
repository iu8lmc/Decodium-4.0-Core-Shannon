"""Run paired FT2 channel cases: executable, CSV, seed, trials/phase [--track|--hybrid]."""
import argparse
import csv
from concurrent.futures import ThreadPoolExecutor
from statistics import median
from ft2_cochannel import simulate

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('exe')
parser.add_argument('report')
parser.add_argument('seed',type=int)
parser.add_argument('trials',type=int)
parser.add_argument('--validation',action='store_true',help='Use intermediate offsets and combined impairments')
mode = parser.add_mutually_exclusive_group()
mode.add_argument('--track',action='store_true')
mode.add_argument('--hybrid',action='store_true')
mode.add_argument('--native',action='store_true',help='Use production recovery without bench retries')
args = parser.parse_args()
exe,report,seed,n = args.exe,args.report,args.seed,args.trials
cases = {'aligned': {}}
for param, levels in [
        ('INTERFERER_HZ', [-5,-2,-1,-.5,-.25,-.1,.1,.25,.5,1,2,5]),
        ('INTERFERER_MS', [-24,-9,-3,3,9,24,48]),
        ('INTERFERER_DRIFT_HZ', [-2,-.5,.1,.5,1,2]),
        ('INTRA_DRIFT_HZ', [.5,2]),
        ('INTERFERER_FADE_DB', [6,12]), ('FADE_DB', [6,12])]:
    for level in levels:
        cases[f'{param}_{level}'] = {param:level}
cases['mixed_low'] = dict(INTERFERER_HZ=.1, INTERFERER_MS=3,
                          INTERFERER_DRIFT_HZ=.1, FADE_DB=6)
cases['mixed_high'] = dict(INTERFERER_HZ=-2, INTERFERER_MS=-9,
                           INTERFERER_DRIFT_HZ=1, INTERFERER_FADE_DB=12)
if args.validation:
    cases = {'aligned': {}}
    for hz in (-4.73,-1.37,-.33,.17,.83,3.57):
        cases[f'offset_{hz}'] = dict(INTERFERER_HZ=hz)
    for drift in (-1.63,.37,1.27):
        cases[f'drift_{drift}'] = dict(INTERFERER_DRIFT_HZ=drift)
    for delay in (-15,-5,5,15):
        cases[f'delay_{delay}'] = dict(INTERFERER_MS=delay)
    cases['fading'] = dict(FADE_DB=8, INTERFERER_FADE_DB=9)
    cases['mixed'] = dict(INTERFERER_HZ=.43, INTERFERER_MS=5,
                          INTERFERER_DRIFT_HZ=-.73, FADE_DB=8, INTERFERER_FADE_DB=9)


def run(job):
    case, phase = job
    # Common noise across channel cases, different seeds per phase and trial.
    options = dict(cases[case], TRACK_PHASE=2 if args.hybrid else int(args.track))
    a,b = [simulate(exe, seed, n, phase, f, options) for f in ('0','native' if args.native else 't1')]
    return [(case,phase,x[2],*x[3:],*y[3:]) for x,y in zip(a,b)]


with ThreadPoolExecutor(12) as pool, open(report,'x',newline='') as fp:
    writer=csv.writer(fp)
    writer.writerow('case phase trial weak1 strong1 us1 weak2 strong2 us2'.split())
    batches=pool.map(run,[(case,phase) for case in cases for phase in range(0,360,45)])
    for case in cases:
        rows=[row for _ in range(8) for row in next(batches)]
        writer.writerows(rows)
        fp.flush()
        print(case,*(sum(r[i] for r in rows) for i in (3,6,4,7)),
              *(round(median(r[i] for r in rows)/1000,1) for i in (5,8)),flush=True)
