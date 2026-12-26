"""Write cold-start transfer measurements. Use --reference to rerun A."""
import argparse
import csv
import sys
import time
import numpy as np
import burst
import link

VARIABLE = [-24, -21, -17, -12, -8, -8, -16, -24, -21, -12]
CASES = (
    ("weak", 200, [-24], False),
    ("variable", 200, lambda seconds: VARIABLE[int(seconds//35) % len(VARIABLE)], False),
    ("strong", 200, [-8], False),
    ("chat_0", 200, [0], False),
    ("chat_25", 200, [25], False),
    ("weak_filtered", 200, [-24], False),
    ("chat_0_filtered", 200, [0], False),
    ("file_500_filtered", 64000, [25], False),
    ("file_2300_filtered", 64000, [30], True),
    ("file_500", 64000, [25], False),
    ("file_2300", 64000, [30], True),
    ("file_500_16", 64000, [16], False),
    ("file_2300_24", 64000, [24], True),
    ("file_500_small", 4096, [25], False),
    ("file_2300_small", 4096, [30], True),
)


def run(count, reference):
    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(("condition","bytes","policy","sessions","complete","attempts","misses",
                  "duplicates","total_s","mean_s","useful_bps","process_wall_s","modes"))
    for name, length, trace, wide in CASES:
        if reference and (length != 200 or name.endswith("_filtered")):
            continue
        elapsed = completed = attempts = missed = dup = 0
        modes = set()
        start = time.perf_counter()
        for i in range(count):
            payload = np.random.default_rng([790, i]).bytes(length)
            if reference:
                ok, seconds, log, repeats = link.transfer(payload, 105412+i, trace)
                used = [m for _, _, _, m, _ in log]
                lost = sum(not ack for _, _, _, _, ack in log)
            else:
                r = burst.transfer(payload, 105412+i, trace, wide_ok=wide, compress=False,
                                   filtered=name.endswith("_filtered"))
                ok, seconds, used, repeats, lost = r.complete, r.elapsed, r.modes, r.duplicates, r.missed
            elapsed += seconds
            completed += ok
            attempts += len(used)
            modes.update(used)
            missed += lost
            dup += repeats
        out.writerow((name,length,"A" if reference else "B",count,completed,attempts,missed,dup,
                      round(elapsed,3),round(elapsed/count,3),round(completed*length*8/elapsed,3),
                      round(time.perf_counter()-start,2),"/".join(map(str,sorted(modes)))))
        sys.stdout.flush()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--sessions", type=int, default=10)
    parser.add_argument("--reference", action="store_true")
    args = parser.parse_args()
    run(args.sessions, args.reference)
