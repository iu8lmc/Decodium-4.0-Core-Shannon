"""Reproducible FT2-Link modem sweep. All trials pass through 12 kHz PCM16."""
import argparse
import csv
import sys
import time

import numpy as np
from adaptive import pack, wave, receive, check
from audio_channel import simulate, occupied99, to_audio, BASE_RATE

SEED = 865020
POINTS = ((0, -9), (1, -13), (2, -17), (3, -20), (4, -22),
          (5, -23), (5, -24), (5, -25), (5, -26))


def sweep(count, hf, noise=False):
    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(("channel", "level", "snr_db", "trials", "duration_s", "payload_bps",
                  "bw99_max_hz", "sync", "correct", "wrong", "rx_median_ms",
                  "rx_p95_ms", "prior_usable", "either_alone", "with_combining",
                  "combined_wrong"))
    for level, snr in ([(5, -24)] if noise else POINTS):
        rng = np.random.default_rng([SEED, level, -snr, int(noise)])
        result = []
        bw = []
        ms = []
        for i in range(count):
            packet = pack(i, rng.bytes(24))
            z = wave(packet, level)
            rx, _, lead = simulate(z, snr, rng, hf, noise_only=noise)
            if i < 10:
                bw.append(occupied99(to_audio(z)))
            start = time.perf_counter()
            r = receive(rx)
            ms.append(1000*(time.perf_counter()-start))
            good = r.packet == packet
            synced = r.level == level and abs(r.lag-lead) <= 2 and not noise
            bad = r.packet is not None and (not good or noise)
            either = combined = good
            usable = combined_bad = False
            if not noise and level == 5 and not good:
                # The two alternatives see identical second bursts. The only
                # difference is whether to retain the first soft observations.
                repeat = wave(packet, level, rv=1)
                second = simulate(repeat, snr, np.random.default_rng([8993, -snr, i]), hf)[0]
                b = receive(second, rv=1, prior=r.scores)
                usable = r.scores is not None and b.scores is not None
                alone = check(b.scores) if b.scores is not None else None
                either = alone == packet
                combined = b.packet == packet
                combined_bad = b.packet is not None and not combined
            result.append((synced, good, bad, usable, either, combined, combined_bad))
        sync, good, wrong, usable, alone, combined, bad = np.sum(result, axis=0)
        duration = len(z)/BASE_RATE
        out.writerow(("noise" if noise else ("hf" if hf else "awgn"),
                      level, snr, count, round(duration, 3), round(192/duration, 3),
                      round(max(bw), 2), sync, good, wrong,
                      *np.round(np.percentile(ms, [50, 95]), 2),
                      *((usable, alone, combined, bad) if level == 5 and not noise else ("",)*4)))
        sys.stdout.flush()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--trials", type=int, default=200)
    parser.add_argument("--hf", action="store_true")
    parser.add_argument("--noise", action="store_true")
    args = parser.parse_args()
    sweep(args.trials, args.hf, args.noise)
