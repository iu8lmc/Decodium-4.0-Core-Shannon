"""Compare transmitted FT2 bits with input and Min-Sum hard decisions.

Run test_ftx_weak_decode with FT2 benchmark, TRACE_SYNC and TRACE_BITS
(DECODIUM_FT2_ prefix), one repetition, default timing and 1500 Hz.
Redirect stdout to NAME.txt and stderr to NAME.trace. Pass NAME as argument.
"""
import argparse
import csv
import re
from collections import defaultdict
from pathlib import Path
from statistics import mean


def report(stem, compare=None):
    log = stem.with_suffix(".txt").read_text()
    hits = [int(x) for x in re.findall(r"hit=(\d)", log)]
    if not hits or f"FT2 hits={sum(hits)}/{len(hits)}" not in log:
        raise ValueError("Incomplete benchmark output")
    trials = defaultdict(list)
    window = None
    pending = None
    trial = 0
    with stem.with_suffix(".trace").open() as trace:
        for line in trace:
            if line.startswith("FT2TX "):
                if pending is not None:
                    raise ValueError("Multiple frames per trial are unsupported")
                pending = list(map(int, line.split()[1]))
            elif line.startswith("FT2SYNC "):
                _, kind, *args = line.split()
                window = None
                if kind == "trial":
                    trial += 1
                    if trial != int(args[0]) or pending is None or len(pending) != 174:
                        raise ValueError("Expected one transmitted frame per trial")
                    tx, pending = pending, None
                elif kind == "input":
                    freq, sample = float(args[0]), int(args[1])
                    if abs(freq - 1500) <= 2 and abs(sample - 1085) <= 8:
                        window = {}
                        trials[trial].append((freq, sample, window))
            elif line.startswith("FT2BITS ") and window is not None:
                _, carrier, index, ap, hard, *values = line.split()
                if float(carrier) != freq or ap != "0" or int(index) in window:
                    continue
                if len(values) != 174 or any(v[-1] not in "+-" for v in values):
                    raise ValueError("Malformed LLR trace")
                llr = [float(v[:-1]) for v in values]
                errors = sum((x > 0) != bit for x, bit in zip(llr, tx))
                post = sum((v[-1] == "+") != bit for v, bit in zip(values, tx))
                signed = [x * (2 * bit - 1) for x, bit in zip(llr, tx)]
                window[int(index)] = (errors, post, sum(x <= -3 for x in signed),
                                      sum(abs(x) >= 3 for x in signed), mean(signed), int(hard) >= 0)
    if trial != len(hits) or not trials:
        raise ValueError("Check trace flags, trial count and signal offsets")
    by_pass = defaultdict(list)
    paired = []
    with stem.with_suffix(".csv").open("w", newline="") as output:
        writer = csv.writer(output)
        writer.writerow("trial hit frequency sample pass errors_in errors_post confident_errors confident_bits mean_signed_llr accepted".split())
        for i, windows in trials.items():
            # Select without looking at bit errors or message acceptance.
            f, t, rows = min(windows, key=lambda w: (w[0]-1500)**2 + ((w[1]-1085)/4)**2)
            if not rows:
                raise ValueError(f"No SIMD measurements for trial {i}")
            if compare and all(index in rows for index in compare):
                paired.append(tuple(rows[index][1] for index in compare))
            for index, row in rows.items():
                writer.writerow((i, hits[i-1], f, t, index, *row))
                by_pass[index].append(row)
    print(stem, "hits", sum(hits), "aligned", len(trials), "trials", trial)
    print("pass count mean_in mean_post errors_at_abs_llr_ge_3 perfect_post")
    for index, rows in sorted(by_pass.items()):
        before, after, wrong, high, _, _ = zip(*rows)
        print(index, len(rows), round(mean(before), 2), round(mean(after), 2),
              f"{sum(wrong)}/{sum(high)}", after.count(0))
    if compare:
        if not paired:
            raise ValueError(f"No common windows for passes {compare}")
        old, new = zip(*paired)
        print("paired passes", *compare, "windows", len(paired),
              "mean_post", round(mean(old), 3), round(mean(new), 3),
              "improved", sum(b < a for a, b in paired),
              "worse", sum(b > a for a, b in paired))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stems", type=Path, nargs="+")
    parser.add_argument("--compare", type=int, nargs=2, metavar=("BASE", "RETRY"),
                        help="compare residual errors only on windows containing both passes")
    args = parser.parse_args()
    for stem in args.stems:
        report(stem, args.compare)
