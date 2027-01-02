"""Compare tuned FT2 decodes on a local corpus with ft2_periods_truth.tsv."""
import csv
import os
import sys
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from ft2_wav_ab import replay, slots

exe, folder, report = map(Path, sys.argv[1:4])
compare_v4 = sys.argv[4:] == ['--v4']
truth = defaultdict(list)
with (folder / 'ft2_periods_truth.tsv').open(encoding='utf-8-sig') as source:
    for r in csv.DictReader(source, delimiter='\t'):
        if r['status'] == 'kept':
            truth[r['period']].append((int(float(r['ft2_hz'])), r['message'], float(r['snr'])))
if {name for name, _, _, _ in slots(folder)} != set(truth):
    raise ValueError('Check audio files, duplicates and labels')


def compare(job):
    name, hz = job
    rows = replay(exe, folder/name, hz, 1)
    def found(freq, text):
        return any(abs(int(f)-freq) <= 6 and m == text for f, m in rows)
    unmatched = [(f,m) for f,m in rows if not any(abs(int(f)-h) <= 6 and m == msg
                                                 for h,msg,_ in truth[name])]
    return [[mode,name,hz,msg,snr,int(found(hz,msg)),len(rows),unmatched]
            for h,msg,snr in truth[name] if h == hz]


jobs = sorted({(name,h) for name,labels in truth.items() for h,_,_ in labels})
with report.open('x', newline='', encoding='utf8') as fp:
    writer = csv.writer(fp)
    writer.writerow('mode wav hz message snr hit rows unmatched'.split())
    for mode in (('native','v4') if compare_v4 else ('v1','native')):
        os.environ.pop('DECODIUM_FT2_PRIMESYNC', None)
        if compare_v4:
            os.environ['DECODIUM_FT2_PRIMESYNC_V3'] = '0'
            os.environ['DECODIUM_FT2_PRIMESYNC_V4'] = str(int(mode == 'v4'))
        if mode != 'v1':
            os.environ.pop('DECODIUM_FT2_COCHANNEL_MS', None)
        else:
            os.environ['DECODIUM_FT2_COCHANNEL_MS'] = '0'
        hits = 0
        with ThreadPoolExecutor(12 if compare_v4 else 8) as pool:
            for i, batch in enumerate(pool.map(compare, jobs), 1):
                writer.writerows(batch)
                hits += sum(r[5] for r in batch)
                if i % 400 == 0 or i == len(jobs):
                    fp.flush()
                    print(mode, i, hits, flush=True)
