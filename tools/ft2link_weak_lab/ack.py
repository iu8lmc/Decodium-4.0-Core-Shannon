"""Experimental, packet-specific audio acknowledgements for stop-and-wait.

The caller supplies the complete outstanding code input, including sequence
number and CRC. A match confirms this block in the current receive window.
This is a correlation test, with no authentication or replay protection.
"""
import numpy as np

from adaptive import FILTER, SPS, acquire, shape
from audio_channel import BASE_RATE, REFERENCE_HZ

ACK_CHIPS = (120, 180, 300, 540, 840, 1188)


def ack_wave(packet: bytes, level: int):
    """Generate the real baseband envelope of a confirmation burst."""
    if len(packet) != 30 or not 0 <= level < len(ACK_CHIPS):
        raise ValueError("Expected a complete 30-byte packet and level 0..5")
    # Use every packet bit, including the sequence number, as PN seed material.
    seed = [0x41434B, level, *packet]
    pn = np.random.default_rng(seed).integers(0, 2, ACK_CHIPS[level])
    return shape(2*pn - 1)


def hear_ack(rx, packet: bytes, level: int, *, bandwidth=BASE_RATE):
    """Return reverse-path SNR in 2500 Hz, or None without a confident match."""
    template = ack_wave(packet, level)
    score, lag, hz = acquire(rx, template)
    if not score >= 19:
        return None

    # Refine the coarse oscillator offset by fitting the local correlation peak.
    n = len(template)
    t = np.arange(n) / BASE_RATE
    segment = rx[lag:lag+n] * np.exp(-2j*np.pi*hz*t)
    times_ref = segment * template
    step = 0.2 * BASE_RATE / n
    rotate = np.exp(2j*np.pi*step*t)
    left = abs(np.sum(times_ref * rotate))**2
    centre = abs(np.sum(times_ref))**2
    right = abs(np.sum(times_ref * rotate.conj()))**2
    curvature = 2*centre - left - right
    if curvature <= 0:
        return None
    correction = np.clip((right-left) / (2*curvature), -1, 1)
    segment *= np.exp(-2j*np.pi*correction*step*t)

    # A strong unrelated, narrow-band transmission can mimic a very high
    # wideband acquisition score. Require a peak over the matched chip power
    # too, tightening that requirement when most energy is in the passband.
    energy = abs(np.sum(segment * template))**2 / np.sum(template**2)
    sample_power = np.mean(abs(segment)**2)
    chips = np.convolve(segment, FILTER, mode="valid")[::SPS]
    chip_power = np.mean(abs(chips)**2)
    # Band limiting changes the expected chip/sample noise ratio. Keep
    # the stronger test for energy concentrated within that passband.
    ratio = BASE_RATE / min(BASE_RATE, bandwidth)
    threshold = 40 if chip_power > 1.5 * ratio * sample_power else 23
    if not energy > threshold * max(sample_power, chip_power):
        return None

    # One complex degree of freedom was fitted by the matched projection.
    noise = max((n*sample_power - energy) / (n-1), sample_power * 1e-10)
    signal = (energy - noise) / n
    return float(10*np.log10(signal / noise * BASE_RATE / REFERENCE_HZ))


def benchmark(count=100, seed=864091):
    """Exercise exact, altered, strong unrelated and noise-only ACK windows."""
    import csv
    import sys
    from audio_channel import simulate

    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(("seed", "channel", "level", "duration_s", "snr_db", "trials",
                  "correct", "wrong", "wrong_plus5dB", "noise",
                  "median_error_db", "p90_abs_error_db"))
    for level, snr in enumerate((-11, -14, -17, -20, -22, -24)):
        for hf in (False, True):
            rng = np.random.default_rng([seed, level, int(hf)])
            errors = []
            wrong = strong = noise = 0
            for _ in range(count):
                packet = rng.bytes(30)
                other = packet[:-1] + bytes([packet[-1] ^ 1])
                z = ack_wave(packet, level)
                y = simulate(z, snr, rng, hf)[0]
                estimate = hear_ack(y, packet, level)
                if estimate is not None:
                    errors.append(estimate - snr)
                wrong += hear_ack(y, other, level) is not None
                strong += hear_ack(simulate(z, 5, rng, hf)[0], other, level) is not None
                quiet = simulate(z, snr, rng, hf, noise_only=True)[0]
                noise += hear_ack(quiet, packet, level) is not None
            out.writerow((seed, "hf" if hf else "awgn", level, len(z) / BASE_RATE,
                          snr, count, len(errors), wrong, strong, noise,
                          round(np.median(errors), 3) if errors else "",
                          round(np.percentile(np.abs(errors), 90), 3) if errors else ""))
            sys.stdout.flush()


if __name__ == "__main__":
    benchmark()
