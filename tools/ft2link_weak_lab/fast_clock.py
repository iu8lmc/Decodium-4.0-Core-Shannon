"""Paired clock tolerance tests for 4096-byte QAM bursts at 400 baud.

Both receivers see the same PCM16 recording, including a random ±3 Hz initial
offset, phase, arrival delay, echo and fading. Sweep is the total excursion
in Hz over an entire burst. Clock error changes both carrier and envelope.
"""
import argparse
import csv
import sys
import time

import numpy as np

from audio_channel import BASE_RATE, CARRIER, simulate
import fast_qam


SEED = 4720102


def impair(z, ppm, sweep):
    """Use Fourier interpolation, independent of the receiver's time filter."""
    t = np.arange(len(z))/BASE_RATE
    error = ppm*1.e-6
    if ppm:
        n = len(z)
        half = n//2
        up = np.zeros(8*n, complex)
        spectrum = np.fft.fft(z)
        up[:half], up[-half:] = spectrum[:half], spectrum[-half:]
        up = np.fft.ifft(up)*8
        z = np.interp(np.arange(n)*8*(1+error), np.arange(len(up)), up, right=0.)
    return z*np.exp(2j*np.pi*t*(CARRIER*error + .5*sweep*t/t[-1]))


def sweep(count):
    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(("seed", "bits", "channel", "snr_db", "ppm", "sweep_hz", "trials",
                  "correct_A", "correct_B", "B_only", "A_only", "wrong_A", "wrong_B",
                  "median_A_ms", "median_B_ms", "p95_B_ms"))
    for bits, snr in ((6, 16), (8, 20), (8, 25)):
        cases = [(0, 0), (0, .2)]
        cases += [(ppm, delta) for ppm in (20, -20, 50, -50) for delta in (.2, -.2)]
        cases += [(37, .2), (-37, -.2)]  # Clock mismatch outside the estimation grid.
        for ppm, delta in cases:
            scores, times = [], []
            for i in range(count):
                rng = np.random.default_rng([SEED, bits, i])
                packet = rng.bytes(4096)
                z = impair(fast_qam.wave(packet, bits), ppm, delta)
                rx = simulate(z, snr, rng, hf=True)[0]
                rx.flags.writeable = False
                t0 = time.perf_counter()
                a = fast_qam.receive(rx, rescue=False)
                t1 = time.perf_counter()
                b = fast_qam.receive(rx)
                t2 = time.perf_counter()
                times.append((1000*(t1-t0), 1000*(t2-t1)))
                ok_a, ok_b = a == packet, b == packet
                scores.append((ok_a, ok_b, ok_b and not ok_a, ok_a and not ok_b,
                               a is not None and not ok_a, b is not None and not ok_b))
            out.writerow((SEED, bits, "hf", snr, ppm, delta, count, *np.sum(scores, axis=0),
                          *np.round(np.median(times, axis=0), 2),
                          round(np.percentile(np.asarray(times)[:, 1], 95), 2)))
            sys.stdout.flush()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--trials", type=int, default=30)
    count = parser.parse_args().trials
    if count < 1:
        parser.error("Choose a positive trial count")
    sweep(count)
