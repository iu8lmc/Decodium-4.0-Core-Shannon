"""Reproducible channel asymmetry and TX peak-limit experiments."""
import csv
import sys
import numpy as np
from burst import transfer


def run(count=10, backoff=True):
    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(("bytes","hz","snr_db","return_delta","peak_db","sessions",
                  "complete","mean_s","missed","useful_bps","modes"))
    cases = [(600, -7, 5, None), (600, -10, 5, None)]
    cases.extend((64000, db, 0, peak) for db in (25,30) for peak in (None, 4., 3., 2.))
    for size, snr, delta, peak in cases:
        elapsed = good = missed = 0
        modes = set()
        for i in range(count):
            data = np.random.default_rng(3492+i).bytes(size)
            result = transfer(data, 53+i, [snr], wide_ok=snr==30, filtered=True,
                              reverse_db=delta, peak_db=peak, compress=False, backoff=backoff)
            elapsed += result.elapsed
            good += result.complete and result.received == data
            missed += result.missed
            modes.update(result.modes)
        out.writerow((size,2300 if snr==30 else 500,snr,delta,peak if peak else "none",
                      count,good,round(elapsed/count,3),missed,round(good*size*8/elapsed,3),
                      "/".join(map(str,sorted(modes)))))
        sys.stdout.flush()


if __name__ == "__main__":
    run(backoff="--reference" not in sys.argv)
