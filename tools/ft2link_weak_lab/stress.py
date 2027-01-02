"""Paired level-5 receiver tests with independent oscillator and clock errors.

Run python3 stress.py >stress.csv from this directory. The decoder sees only
the downconverted samples of one real PCM16 recording per pair. Neither the
profile nor the synthesised impairments are supplied to either receiver.
A uses the constant-frequency estimator and nominal chip rate, B the
compensating receiver. The last two cases probe departures from the linear
frequency model with a sinusoidal frequency perturbation at 0.1 Hz.
"""
import csv
import sys

import numpy as np

import adaptive
from audio_channel import BASE_RATE, CARRIER, simulate


SEED = 3843271
TRIALS = 50
LEVEL = 5
# Each triplet is total absolute frequency change over one burst (Hz),
# absolute sample-rate error (ppm), and whether to add echo and fading.
# Non-grid offsets are intentional. Each impairment can have either sign.
CASES = (
    (0, 0, False),
    (.2, 0, False),
    (.2, 50, False),
    (.2, 50, True),
    (.47, 0, False),
    (.93, 0, False),
    (0, 20, False),
    (0, 50, False),
    (.47, 20, True),
    (.93, 50, True),
)


def impair(wave, sweep, ppm, wobble):
    """Warp envelope timing and carrier, then add the frequency perturbations."""
    samples = np.arange(len(wave))
    t = samples / BASE_RATE
    error = ppm * 1e-6
    if ppm:
        # Interpolate at 8x to reduce droop from linear interpolation. The
        # pulse filter leaves guard samples at both ends of each burst.
        spectrum = np.fft.rfft(wave)
        spectrum[-1] *= .5
        up = np.fft.irfft(spectrum, 8*len(wave)) * 8
        wave = np.interp(samples*(1+error)*8, np.arange(len(up)), up,
                         left=0., right=0.)
    phase = 2*np.pi*t*(CARRIER*error + .5*sweep*t/t[-1])
    if wobble:
        phase += (wobble / .1) * np.sin(2*np.pi*.1*t)
    return wave*np.exp(1j*phase)


def trial(i, snr, sweep, ppm, hf, wobble):
    # Replaying this stream across impairments preserves message, start,
    # phase, initial oscillator error, noise and the two independent signs.
    rng = np.random.default_rng([SEED, i])
    packet = adaptive.pack(i, rng.bytes(24))
    sf, sc = rng.choice([-1, 1], 2)
    z = impair(adaptive.wave(packet, LEVEL), sf*sweep, sc*ppm, sf*wobble)
    rx, _, _ = simulate(z, snr, rng, hf=hf)
    rx.flags.writeable = False
    a = adaptive.receive(rx, compensate=False)
    b = adaptive.receive(rx, compensate=True)
    ok_a = a.packet == packet
    ok_b = b.packet == packet
    return (ok_a, ok_b, ok_b and not ok_a, ok_a and not ok_b,
            a.packet is not None and not ok_a, b.packet is not None and not ok_b)


def main():
    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(("seed", "level", "snr_db_2500hz", "abs_sweep_hz", "abs_ppm",
                  "echo_fade", "wobble_peak_hz", "trials", "correct_A",
                  "correct_B", "B_only", "A_only", "wrong_A", "wrong_B"))
    cases = [(*case, 0) for case in CASES] + [(0, 0, True, x) for x in (.05, .1)]
    for snr in (-24, -22):
        for case in cases:
            counts = np.sum([trial(i, snr, *case) for i in range(TRIALS)], axis=0)
            out.writerow((SEED, LEVEL, snr, *case, TRIALS, *counts))
            sys.stdout.flush()


if __name__ == "__main__":
    main()
