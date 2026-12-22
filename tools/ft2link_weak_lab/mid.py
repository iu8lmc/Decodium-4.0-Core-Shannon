"""Experimental single-carrier modes between weak-signal and high-rate bursts."""
from functools import lru_cache
import zlib

import numpy as np

from adaptive import acquire
from audio_channel import BASE_RATE
import fec64

BAUD = 400
SPS = BASE_RATE // BAUD
SIZES = (56, 116, 236, 960)
MODES = ("BPSK-5/3", "BPSK", "QPSK", "8QAM", "16QAM", "64QAM")
TARGET = (-10, -7, -4, 0, 5, 10)
PRE = 144
PILOT_PERIOD = 16


def _rrc(beta=.25):
    """Finite root-raised cosine transmit and receive pulse."""
    t = np.arange(-8*SPS, 8*SPS+1)/SPS
    with np.errstate(invalid="ignore", divide="ignore"):
        h = (np.sin(np.pi*t*(1-beta)) + 4*beta*t*np.cos(np.pi*t*(1+beta))) / (
            np.pi*t*(1-(4*beta*t)**2))
    h[t == 0] = 1 - beta + 4*beta/np.pi
    h[abs(4*beta*t) == 1] = beta/np.sqrt(2) * (
        (1+2/np.pi)*np.sin(np.pi/(4*beta)) + (1-2/np.pi)*np.cos(np.pi/(4*beta)))
    return h/np.linalg.norm(h)


FILTER = _rrc()


def _shape(chips):
    up = np.zeros(len(chips)*SPS, complex)
    up[::SPS] = chips
    return np.convolve(up, FILTER)


def _alphabets():
    # Keep every real PAM axis within one GF(64) symbol. Pairing adjacent
    # axes onto I and Q preserves exact per-symbol soft metrics.
    i = np.arange(64)[:, None]
    b = 1. - 2*((i >> np.arange(6)) & 1)
    p = 1. - 2*((i >> np.arange(0, 6, 2)) & 1)
    q = p*(1 + 2*((i >> np.arange(1, 6, 2)) & 1))
    w = (1. - 2*((i >> np.array([0, 3])) & 1)) * (
        1 + 2*((i >> np.array([1, 4])) & 3))
    extra = np.prod(b[:, [[0, 1, 2], [0, 3, 4], [1, 3, 5], [2, 4, 5]]], axis=2)
    return (np.c_[b, extra], b, b/np.sqrt(2),
            np.c_[q[:, 0], 1.5*b[:, 4], q[:, 1], 1.5*b[:, 5]]/np.sqrt(7.25),
            q/np.sqrt(10), w/np.sqrt(42))


ALPHABETS = _alphabets()


@lru_cache(maxsize=24)
def _layout(length, level):
    rng = np.random.default_rng([95034, length, level])
    nwords = (length+4+29)//30
    # Puncture the last 18 parity symbols on the two highest rates only.
    keep = (80, 80, 80, 80, 62, 62)[level]
    order = np.arange(nwords*80).reshape(nwords, 80)[:, :keep]
    naxes = order.size * ALPHABETS[level].shape[1]
    ndata = naxes if level < 2 else naxes//2
    count = ndata + (ndata + PILOT_PERIOD - 1)//PILOT_PERIOD
    pilot = np.arange(count) % (PILOT_PERIOD+1) == 0
    known = np.r_[np.ones(PRE, bool), pilot]
    rotation = (1j)**rng.integers(0, 4, len(known))
    return nwords, known, rotation, rng.permutation(order.ravel())


def wave(data: bytes, level: int):
    """Encode a supported payload and CRC as a complex 1200 Hz envelope."""
    if len(data) not in SIZES or not 0 <= level < len(MODES):
        raise ValueError("Unsupported payload length or level")
    nwords, known, rotation, order = _layout(len(data), level)
    payload = (data + zlib.crc32(data).to_bytes(4, 'big')).ljust(nwords*30, b'\0')
    labels = np.concatenate([fec64.encode(payload[i:i+30]) for i in range(0, len(payload), 30)])
    axes = ALPHABETS[level][labels[order]].ravel()
    symbols = axes if level < 2 else axes[::2] + 1j*axes[1::2]
    frame = rotation.copy()
    frame[~known] *= symbols
    return _shape(frame)


def _carrier(pilots, duration, sweep):
    """Refine the pilot FFT peak. Try linear frequency change on CRC failure."""
    n = len(pilots)
    step = (PILOT_PERIOD+1)/BAUD
    if sweep:
        # Cover ±0.4 Hz over a packet with <= 1/4 bin error at the end.
        density = 5 if duration < 10 else 2
        radius = int(np.ceil(duration*.4*density))
        slopes = np.arange(-radius, radius+1)/(density*duration**2)
        times = PRE/BAUD + np.arange(n)*step
        candidates = pilots * np.exp(-1j*np.pi*slopes[:, None]*times**2)
        size = 1 << (n*2*density-1).bit_length()
    else:
        slopes = np.array([0.])
        candidates = pilots[None, :]
        size = 1 << (n*16-1).bit_length()
    f = np.fft.fftfreq(size, step)
    power = abs(np.fft.fft(candidates, size, axis=1))
    i, k = np.unravel_index(np.argmax(power*(abs(f)<2.8)), power.shape)
    p = power[i]
    difference = p[(k+1)%size] - p[k-1]
    curvature = 2*p[k] - p[(k+1)%size] - p[k-1]
    offset = np.clip(difference / max(2*curvature, 1.e-20), -.5, .5)
    return f[k] + offset*f[1], slopes[i]


def _equalize(y, known, rotation, sweep):
    """Pilot carrier tracking, fractionally spaced MMSE filter and slow AGC."""
    # The selected acquisition lag is close to the pulse centre, but may
    # miss it by half a sample. Train over a seven-sample window to correct
    # both the fractional timing error and short echoes.
    mf = np.convolve(y, FILTER)
    offset = len(FILTER)-1
    taps = np.lib.stride_tricks.sliding_window_view(mf[offset-3:], 7)[::SPS][:len(known)]
    pilots = taps[PRE:, 3][known[PRE:]] * np.conj(rotation[PRE:][known[PRE:]])
    freq, rate = _carrier(pilots, len(known)/BAUD, sweep)
    t = np.arange(len(known))/BAUD
    phase = np.exp(-2j*np.pi*(freq*t + .5*rate*t**2))
    x = taps * (phase*rotation.conj())[:, None]
    train = x[known]
    gram = np.einsum("ni,nj->ij", train.conj(), train)
    filt = np.linalg.solve(gram + np.eye(7)*gram.trace()*1.e-5, train.conj().sum(axis=0))
    outputs = np.einsum("ni,i->n", x, filt)
    # Refine phase and slope using both the preamble and scattered pilots.
    # This avoids weighting a short, noisy tail as heavily as the whole probe.
    pos = np.flatnonzero(known)
    centred = pos - pos.mean()
    probe = outputs[known]
    slope = (centred * (probe * probe.mean().conj()).imag).sum() / (
        np.sum(centred**2) * abs(probe.mean())**2)
    outputs *= np.exp(-1j*slope*(np.arange(len(outputs))-pos.mean()))
    outputs /= outputs[known].mean()
    # The HF stress model includes slow envelope changes. Estimate local
    # amplitudes from the known pilot sequence, shrinking noisy estimates.
    pilot_y = outputs[PRE:][known[PRE:]].real
    radius = min(8, (len(pilot_y)-1)//2)
    g = np.arange(-radius, radius+1)
    weights = np.exp(-.5*(g/3)**2)
    smooth = np.convolve(pilot_y, weights, mode="same")/np.convolve(
        np.ones(len(pilot_y)), weights, mode="same")
    ratio = np.var(smooth)
    shrink = max(0., 1 - np.var(pilot_y-smooth)*.08/max(ratio, 1.e-12))
    gain = np.interp(np.arange(len(known)), np.flatnonzero(known)[PRE:],
                     np.clip(1 + shrink*(smooth-1), .5, 1.5))
    noise = np.mean(abs(outputs[known]-gain[known])**2)
    return outputs[~known], gain[~known], max(noise, .001)


def _decode(r, gain, noise, length, level, order):
    if level >= 2:
        r = np.c_[r.real, r.imag].ravel()
        gain = np.repeat(gain, 2)
    alphabet = ALPHABETS[level]
    shape = (-1, alphabet.shape[1])
    ll = (2 * np.einsum("ni,ki->nk", (r.real*gain).reshape(shape), alphabet)
          - np.einsum("ni,ki->nk", (gain**2).reshape(shape), alphabet**2)) / noise
    scores = np.zeros((_layout(length, level)[0]*80, 64))
    scores[order] = ll
    data = bytearray()
    for block in scores.reshape(-1, 80, 64):
        word = fec64.decode(block)
        if word is None:
            return None
        data.extend(word)
    payload = bytes(data[:length])
    if zlib.crc32(payload) == int.from_bytes(data[length:length+4], 'big'):
        return payload
    return None


def receive(rx, rescue=True):
    """Search all length/rate probes with unknown start, phase and frequency."""
    if len(rx) < PRE*SPS or not np.all(np.isfinite(rx)):
        return None
    best = None
    for length in SIZES:
        for level in range(len(MODES)):
            _, known, rotation, order = _layout(length, level)
            score, lag, hz = acquire(rx, _shape(rotation[:PRE]))
            if score >= 18 and (best is None or score > best[0]):
                best = (score, lag, hz, length, level)
    if best is None:
        return None
    _, lag, hz, length, level = best
    _, known, rotation, order = _layout(length, level)
    n = len(known)*SPS + len(FILTER)-1
    if len(rx)-lag < n:
        return None
    y = rx[lag:lag+n] * np.exp(-2j*np.pi*hz*np.arange(n)/BASE_RATE)
    for sweep in ((False, True) if rescue else (False,)):
        result = _decode(*_equalize(y, known, rotation, sweep), length, level, order)
        if result is not None:
            return result
    return None


def benchmark(seed=449233):
    """Report exact body recovery at each design point, prior to ACKs."""
    import csv
    import sys
    from time import perf_counter
    from audio_channel import occupied99, simulate, to_audio

    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(("seed", "bytes", "level", "mode", "snr_db", "channel", "seconds",
                  "bps", "trials", "correct", "wrong", "max_bw99_hz", "rx_median_ms"))
    for n in SIZES:
        trials = 100 if n == 236 else 30
        for level, snr in enumerate(TARGET):
            cases = ("awgn", "hf", "noise", "hf_sweep_A", "hf_sweep_B")
            for channel in cases:
                # Reuse the same payload and noise draws for paired channels.
                rng = np.random.default_rng([seed, n, level])
                correct = wrong = 0
                bw = []
                costs = []
                for trial in range(trials):
                    data = rng.bytes(n)
                    z = wave(data, level)
                    if channel != "noise":
                        bw.append(occupied99(to_audio(z)))
                    if channel.startswith("hf_sweep"):
                        # ±0.2 Hz linear change, paired across both receivers.
                        t = np.arange(len(z))/BASE_RATE
                        sign = 1 if trial%2 else -1
                        z = z*np.exp(1j*np.pi*sign*.2*t**2/t[-1])
                    y = simulate(z, snr, rng, channel.startswith("hf"), channel == "noise")[0]
                    before = perf_counter()
                    decoded = receive(y, rescue=channel != "hf_sweep_A")
                    costs.append((perf_counter()-before)*1000)
                    if channel == "noise":
                        wrong += decoded is not None
                    else:
                        correct += decoded == data
                        wrong += decoded is not None and decoded != data
                duration = len(z)/BASE_RATE
                out.writerow((seed, n, level, MODES[level], snr, channel, duration,
                              round(8*n/duration, 3), trials, correct, wrong,
                              round(max(bw), 2) if bw else "", round(np.median(costs), 2)))
                sys.stdout.flush()


if __name__ == "__main__":
    benchmark()
