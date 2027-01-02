"""Compare native V2 and experimental V3 on paired single slots."""
from concurrent.futures import ThreadPoolExecutor
from functools import partial
from pathlib import Path
import csv
import sys
from ft2_paired_10k import run

out = Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)
jobs = [(286, 'drift', -22, 0), (350, 'fade', -25, 0)]
for case, levels in [('clean', [-16,-17,-18]), ('drift', [-16]), ('fade', [-15]),
                     ('overlap', [-12,-15]), ('qrm', [-15]), ('noise', [-15])]:
    for level in levels:
        for i in range(12):
            jobs.append((44000+len(jobs), case, level, i%4))
with (out/'v3.csv').open('x', newline='') as f, ThreadPoolExecutor(12) as pool:
    writer = csv.writer(f)
    writer.writerow('case snr phase seed a other_a extra_a us_a texts_a b other_b extra_b us_b texts_b'.split())
    for batch in pool.map(partial(run, compare_v3=True), jobs):
        writer.writerows(batch)
        f.flush()
