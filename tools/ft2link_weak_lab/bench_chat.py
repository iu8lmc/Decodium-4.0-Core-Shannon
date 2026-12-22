"""Consecutive messages with and without reusing the latest confirmed rate."""
import csv
import sys
import numpy as np
from burst import transfer


def run(count=10):
    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(("bytes","hz","snr_db","policy","messages","complete","first_s",
                  "later_mean_s","total_s","missed","useful_bps"))
    for snr in (-24,-8,0,25,30):
        for size in (32,200):
            for reuse in (False,True):
                mode, elapsed, good, missed = 5, 0., 0, 0
                for i in range(count):
                    data = np.random.default_rng([2281, i]).bytes(size)
                    r = transfer(data, 199401+i, [snr], wide_ok=snr==30, filtered=True,
                                 recent_mode=mode, compress=False)
                    if i == 0:
                        first = r.elapsed
                    if reuse:
                        mode = r.next_mode
                    elapsed += r.elapsed
                    good += r.complete and r.received == data
                    missed += r.missed
                out.writerow((size,2300 if snr==30 else 500,snr,"reuse" if reuse else "cold",
                              count,good,round(first,3),round((elapsed-first)/(count-1),3),
                              round(elapsed,3),missed,round(good*size*8/elapsed,3)))
                sys.stdout.flush()


if __name__ == "__main__":
    run()
