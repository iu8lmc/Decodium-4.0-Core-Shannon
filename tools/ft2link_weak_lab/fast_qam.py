"""Experimental single-carrier file bursts for the FT2-Link audio laboratory.

Three block sizes carry up to 222, 1134 or 4098 bytes. Rates include training, pilots,
padding, FEC and filter tails. ACKs, retries and radio turnaround are separate.
Run with Python and NumPy to print the reproducible PCM16 benchmark as CSV.
"""
import argparse
import csv
import sys
import time
import zlib
from functools import lru_cache
from itertools import product

import numpy as np

from audio_channel import BASE_RATE, occupied99, simulate, to_audio


BAUD = 400
SPS = BASE_RATE // BAUD
PREAMBLE = 192
GROUP = 30
PILOTS = 2
LIFT = 456
SIZES = (1, 5, 18)
INFO = 4 * LIFT
CODED = 5 * LIFT
BYTES = INFO // 8
PAYLOAD = SIZES[-1]*BYTES - 6
RATES = (6, 8)


def _rrc(beta=0.2):
    # 480 Hz nominal null-to-null width at 400 baud.
    t = np.arange(-18*SPS, 18*SPS+1) / SPS
    with np.errstate(invalid="ignore"):
        taps = ((np.sin(np.pi*t*(1-beta)) + 4*beta*t*np.cos(np.pi*t*(1+beta)))
                / (np.pi*t*(1 - (4*beta*t)**2)))
    taps[len(taps)//2] = 1 - beta + 4*beta/np.pi
    return taps / np.linalg.norm(taps)


FILTER = _rrc()
MASK = np.frombuffer(np.random.default_rng(14007).bytes(SIZES[-1]*BYTES), np.uint8)
PERM = {n: np.random.default_rng(14008).permutation(CODED*n) for n in SIZES}


def _graph():
    # Four information circulants of degree three and a parity accumulator.
    # All pairwise shift differences are distinct, including the parity step.
    shifts = np.array([[0, 7, 120], [0, 44, 172], [0, 62, 187], [0, 91, 222]])
    rows = (np.arange(LIFT)[:, None, None] + shifts) % LIFT
    info = (rows + LIFT*np.arange(4)[None, :, None]).reshape(LIFT, 12)
    p = INFO + np.arange(LIFT)
    edges = np.column_stack((info, p, p-1))
    # The accumulator has a fixed zero before the first parity variable.
    edges[0, -1] = CODED
    gather = np.argsort(info.ravel()).reshape(INFO, 3)
    return edges, gather


EDGES, GATHER = _graph()


def _words(data):
    if len(data) > PAYLOAD:
        raise ValueError(f"Payload exceeds {PAYLOAD} bytes")
    return next(n for n in SIZES if len(data) + 6 <= n*BYTES)


def _encode(data, words):
    raw = (len(data).to_bytes(2, "big") + data).ljust(words*BYTES-4, b"\0")
    packet = raw + zlib.crc32(raw).to_bytes(4, "big")
    u = np.unpackbits(np.frombuffer(packet, np.uint8) ^ MASK[:words*BYTES]).reshape(words, INFO)
    checks = np.bitwise_xor.reduce(u[:, EDGES[:, :-2]], axis=-1)
    parity = np.bitwise_xor.accumulate(checks, axis=-1)
    return np.column_stack((u, parity)).ravel()[PERM[words]]


def _check(info):
    packet = (np.packbits(info) ^ MASK[:len(info)*BYTES]).tobytes()
    length = int.from_bytes(packet[:2], "big")
    if length <= len(packet)-6 and zlib.crc32(packet[:-4]) == int.from_bytes(packet[-4:], "big"):
        return packet[2:2+length]
    return None


def _decode(llr):
    """Normalised min-sum. Retire each word as soon as its syndrome is zero."""
    words = llr.size // CODED
    channel = np.empty((words, CODED+1), np.float32)
    channel[:, :-1].flat[PERM[words]] = llr.ravel()
    channel[:, -1] = 1.e5
    info = channel[:, :INFO] < 0
    fast = _check(info)
    if fast is not None:
        return fast
    active = np.arange(words)
    incoming = channel[:, EDGES]
    for _ in range(18):
        # Exclude each edge's own sign and magnitude from its check output.
        negative = incoming < 0
        sign = np.logical_xor.reduce(negative, axis=-1, keepdims=True) ^ negative
        mag = abs(incoming)
        minima = np.partition(mag, 1, axis=-1)
        first = minima[:, :, :1]
        outgoing = np.where(mag == first, minima[:, :, 1:2], first)
        outgoing *= np.where(sign, np.float32(-0.80), np.float32(0.80))
        estimate = channel[active]
        flat = outgoing[:, :, :-2].reshape(len(active), -1)
        estimate[:, :INFO] += flat[:, GATHER].sum(axis=-1)
        estimate[:, INFO:CODED] += outgoing[:, :, -2]
        estimate[:, INFO:CODED-1] += outgoing[:, 1:, -1]
        info[active] = estimate[:, :INFO] < 0
        belief = estimate[:, EDGES]
        failed = np.logical_xor.reduce(belief < 0, axis=-1).any(axis=-1)
        if not failed.any():
            break
        active = active[failed]
        incoming = (belief - outgoing)[failed]
    return _check(info)


@lru_cache(maxsize=6)
def _layout(bits, words):
    if bits not in RATES:
        raise ValueError("Expected 6 or 8 bits per QAM symbol")
    rng = np.random.default_rng([82379, bits, words])
    groups = (CODED*words + bits*GROUP - 1) // (bits*GROUP)
    seq = np.exp(.5j*np.pi*rng.integers(4, size=PREAMBLE + groups*PILOTS))
    pilots = 1.15*seq[PREAMBLE:].reshape(groups, PILOTS)
    levels = 1 << (bits//2)
    order = np.arange(levels)
    shifts = np.arange(bits//2-1, -1, -1)
    labels = ((order ^ (order >> 1))[:, None] >> shifts) & 1
    alphabet = (2*order + 1 - levels)/np.sqrt((levels**2-1)*2/3)
    return seq[:PREAMBLE], pilots, labels, alphabet, 1 << shifts


def _shape(symbols):
    up = np.zeros(len(symbols)*SPS, complex)
    up[::SPS] = symbols
    return np.convolve(up, FILTER)


def wave(data: bytes, bits=6):
    """Return a complex envelope at 1200 samples/s. Short inputs are padded."""
    words = _words(data)
    pre, pilots, labels, alphabet, weights = _layout(bits, words)
    coded = np.pad(_encode(data, words), (0, len(pilots)*GROUP*bits-CODED*words))
    coded = coded.reshape(-1, 2, bits//2)
    mapping = alphabet[np.argsort(labels @ weights)]
    iq = mapping[coded @ weights]
    values = (iq[:, 0] + 1j*iq[:, 1]).reshape(-1, GROUP)
    return _shape(np.r_[pre, np.column_stack((pilots, values)).ravel()])


@lru_cache(maxsize=6)
def _templates(bits, words):
    ref = _shape(_layout(bits, words)[0])
    grid = np.arange(-3.5, 3.51, 0.5)
    rotated = ref*np.exp(2j*np.pi*grid[:, None]*np.arange(len(ref))/BASE_RATE)
    return np.fft.fft(rotated, 2048).conj(), grid


def _acquire(rx):
    # Limit the search to one second and use different probes for each mode.
    n = PREAMBLE*SPS + len(FILTER)-1
    if len(rx) < n:
        return None
    segment = rx[:n+BASE_RATE]
    energy = np.sum(abs(segment)**2)
    if not energy > 0:
        return None
    y = np.fft.fft(segment, 2048)
    best = 0.
    result = None
    for bits, words in product(RATES, SIZES):
        refs, grid = _templates(bits, words)
        score = abs(np.fft.ifft(y*refs, axis=1)[:, :len(segment)-n+1])**2
        k, lag = np.unravel_index(score.argmax(), score.shape)
        if score[k, lag] > best:
            best = score[k, lag]
            result = bits, int(lag), grid[k], words
    return result if best > 18*energy else None


def _retime(y, coef, first, pilots, n):
    """Estimate clock error from pilot pairs, without another LDPC search."""
    # Apply the same trained FIR at every sample. The preamble midpoint
    # anchors the timing offset already absorbed by the FIR coefficients.
    equal = np.correlate(y, coef.conj(), mode="valid")
    start = first + PREAMBLE*SPS
    groups = len(pilots)
    sample = np.arange(0, n-PREAMBLE*SPS, SPS)
    index = sample.reshape(groups, -1)[:, :PILOTS]
    elapsed = index + PREAMBLE*SPS/2
    # Adjacent pilots have nearly equal channel gain. Minimise the mismatch
    # within each pair, independent of slower changes in phase or amplitude.
    grid = np.arange(-80, 81, 5)*1.e-6
    pos = start + index + grid[:, None, None]*elapsed
    centre = np.rint(pos).astype(int)
    d = pos-centre
    left, main, right = equal[centre-1], equal[centre], equal[centre+1]
    obs = (main + .5*d*(right-left + d*(right+left-2*main))) / pilots
    error = np.mean(abs(obs[:, :, 0]-obs[:, :, 1])**2, axis=1)
    k = np.argmin(error)
    rate = grid[k]
    if error[k] >= .9*error[len(grid)//2]:
        return None
    if 0 < k < len(grid)-1:
        a, b, c = error[k-1:k+2]
        if a+c > 2*b:
            rate += (grid[k+1]-rate)*.5*(a-c)/(a+c-2*b)
    # A tapered sinc avoids the amplitude error of linear interpolation at
    # the outer QAM frequencies. Run it once for the winning clock estimate.
    pos = start + sample + rate*(sample + PREAMBLE*SPS/2)
    taps = np.floor(pos).astype(int)[:, None] + np.arange(-5, 7)
    if taps[0, 0] < 0 or taps[-1, -1] >= len(equal):
        return None  # The recording ended before the interpolation margin.
    d = pos[:, None] - taps
    weights = np.sinc(d)*np.sinc(d/6)
    return (np.einsum("ni,ni->n", equal[taps], weights)/weights.sum(axis=1)).reshape(groups, -1)


def _equalise(rx, bits, lag, hz, words):
    pre, pilots, *_ = _layout(bits, words)
    n = (PREAMBLE + len(pilots)*(PILOTS + GROUP))*SPS
    # Leave room for sub-sample timing uncertainty at either endpoint.
    mid = lag + len(FILTER)//2
    taps = 27
    if mid + n + taps > len(rx):
        return None
    rx = rx[:mid + n + len(FILTER)]
    t = np.arange(len(rx)) / BASE_RATE
    y = np.convolve(rx*np.exp(-2j*np.pi*hz*t), FILTER, mode="same")
    train = y[mid:mid+PREAMBLE*SPS:SPS] * pre.conj()
    # Residual phase slope from the preamble halves, followed by fractional
    # sample spacing on the FIR to remove timing error and short echoes.
    a, b = np.split(train, 2)
    fine = np.angle(b.sum()*a.sum().conj())*BAUD/(np.pi*PREAMBLE)
    y *= np.exp(-2j*np.pi*fine*t)
    windows = np.lib.stride_tricks.sliding_window_view(y, 2*taps+1)
    x = windows[mid-taps:mid-taps+n:SPS]
    train = x[:PREAMBLE]
    g = np.einsum("ni,nj->ij", train.conj(), train)
    g += np.eye(len(g))*(g.trace().real*0.001/len(g))
    coef = np.linalg.solve(g, np.einsum("ni,n->i", train.conj(), pre))
    # Remove slow training-envelope changes from the FIR fit. This keeps
    # amplitude fading and residual carrier error out of the echo estimate.
    raw = np.einsum("ni,i->n", train, coef)*pre.conj()
    basis = np.vander(np.linspace(-1., 1., PREAMBLE), 3)
    trend = np.einsum("ni,i->n", basis, np.linalg.lstsq(basis, raw, rcond=None)[0])
    coef = np.linalg.solve(g, np.einsum("ni,n->i", train.conj(), pre*trend))
    z = np.einsum("ni,i->n", x[PREAMBLE:], coef).reshape(len(pilots), -1)
    return z, (y, coef, mid-taps, pilots, n)


def _demap(z, bits, words):
    _, pilots, labels, alphabet, _ = _layout(bits, words)
    anchors = (z[:, :PILOTS]/pilots).mean(axis=-1)
    # Symmetric nine-point quadratic smoothing follows the fading envelope.
    kernel = np.array([-21, 14, 39, 54, 59, 54, 39, 14, -21])/231.
    smooth = np.convolve(np.pad(anchors, 4, mode="edge"), kernel, mode="valid")
    if np.mean(abs(anchors-smooth)**2) > 0.04*np.mean(abs(smooth)**2):
        return None
    centres = np.arange(len(anchors))*(PILOTS+GROUP) + (PILOTS-1)/2
    gain = np.interp(np.arange(z.size), centres, smooth).reshape(z.shape)
    z, gain = z[:, PILOTS:].ravel(), gain[:, PILOTS:].ravel()
    # Max-log soft metrics retain the reduced reliability of faded symbols.
    projection = z*gain.conj()
    axes = np.column_stack((projection.real, projection.imag))
    costs = abs(gain[:, None, None])**2 * alphabet**2 - 2*axes[:, :, None]*alphabet
    llr = np.stack([costs[:, :, col == 1].min(axis=-1)
                    - costs[:, :, col == 0].min(axis=-1) for col in labels.T], axis=-1)
    return _decode(llr.ravel()[:words*CODED])


def receive(rx, rescue=True):
    """Blind acquisition. Return the original bytes on valid CRC, else None."""
    rx = np.asarray(rx)
    if rx.ndim != 1 or not np.isfinite(rx).all():
        return None
    found = _acquire(rx)
    if found is None:
        return None
    result = _equalise(rx, *found)
    if result is None:
        return None
    z, timing = result
    bits, _, _, words = found
    packet = _demap(z, bits, words)
    # Preserve the nominal decision path, including every successful CRC.
    # Longer blocks permit a single fallback on pilot or CRC failure.
    if packet is not None or not rescue or words < 5:
        return packet
    corrected = _retime(*timing)
    return None if corrected is None else _demap(corrected, bits, words)


def sweep(count, lengths=(216, 960, 4096)):
    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(("channel", "bits", "payload_bytes", "snr_db", "trials", "duration_s", "payload_bps",
                  "bw99_max_hz", "correct", "wrong", "rx_median_ms", "rx_p95_ms"))
    for length, bits in product(lengths, RATES):
        for mode in ("awgn", "hf", "noise"):
            for snr in ((0,) if mode == "noise" else (-8, 0, 6, 8, 10, 12, 14, 16, 18, 20, 25)):
                rng = np.random.default_rng([729341, snr+10, bits, length, int(mode == "noise")])
                good = wrong = 0
                bw, ms = [], []
                for _ in range(count):
                    payload = rng.bytes(length)
                    z = wave(payload, bits)
                    bw.append(occupied99(to_audio(z)))
                    rx = simulate(z, snr, rng, hf=mode == "hf", noise_only=mode == "noise")[0]
                    before = time.perf_counter()
                    decoded = receive(rx, rescue=False)  # Keep the original nominal benchmark.
                    ms.append(1000*(time.perf_counter()-before))
                    correct = decoded == payload and mode != "noise"
                    good += int(correct)
                    wrong += int(decoded is not None and not correct)
                duration = len(z)/BASE_RATE
                out.writerow((mode, bits, length, snr, count, duration, round(length*8/duration, 2),
                              round(max(bw), 2), good, wrong, *np.round(np.percentile(ms, [50, 95]), 2)))
                sys.stdout.flush()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--trials", type=int, default=30)
    parser.add_argument("--length", type=int, nargs="+", default=[216, 960, 4096])
    args = parser.parse_args()
    if args.trials < 1 or any(n < 1 or n > PAYLOAD for n in args.length):
        parser.error(f"Choose a positive trial count and lengths between 1 and {PAYLOAD}")
    sweep(args.trials, args.length)
