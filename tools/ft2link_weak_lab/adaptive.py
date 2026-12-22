"""Experimental variable-rate baseband. Fixed 24-byte application blocks."""
from dataclasses import dataclass
from functools import lru_cache
import zlib

import numpy as np

from audio_channel import BASE_RATE, REFERENCE_HZ
import fec64

BAUD = 240
SPS = BASE_RATE // BAUD
CHIPS = (6, 12, 24, 48, 72, 96)
PREAMBLE = (96, 144, 264, 480, 720, 960)


def _rrc(beta=0.35):
    t = np.arange(-6*SPS, 6*SPS+1) / SPS
    with np.errstate(invalid="ignore"):
        taps = ((np.sin(np.pi*t*(1-beta)) + 4*beta*t*np.cos(np.pi*t*(1+beta)))
                / (np.pi*t*(1 - (4*beta*t)**2)))
    taps[len(taps)//2] = 1 - beta + 4*beta/np.pi
    return taps / np.linalg.norm(taps)


FILTER = _rrc()


def shape(chips):
    up = np.zeros(len(chips)*SPS)
    up[::SPS] = chips
    return np.convolve(up, FILTER)


def acquire(rx, template, span=1.0):
    """Match one probe over a time/frequency grid. Return power ratio, lag, Hz."""
    n = len(template)
    width = min(int(span*BASE_RATE), len(rx)-n)
    if width < 0:
        return 0., 0, 0.
    block = rx[:n+width]
    energy = np.mean(abs(block)**2)*np.sum(abs(template)**2)
    if not energy > 0:
        return 0., 0, 0.
    size = 1 << (len(block)-1).bit_length()
    f = np.linspace(-3.3, 3.3, 2*int(np.ceil(3.3*3*n/BASE_RATE))+1)
    t = np.arange(n) / BASE_RATE
    y = np.fft.fft(block, size)
    best = (0., 0, 0.)
    for j in range(0, len(f), 16):
        refs = template * np.exp(2j*np.pi*f[j:j+16, None]*t)
        cc = np.fft.ifft(y * np.conj(np.fft.fft(refs, size, axis=1)), axis=1)
        power = abs(cc[:, :width+1])**2
        k, lag = np.unravel_index(power.argmax(), power.shape)
        if power[k, lag] > best[0]:
            best = (power[k, lag], int(lag), float(f[j+k]))
    return float(best[0]/energy), best[1], best[2]


def pack(seq, data, context=b""):
    if len(data) != 24:
        raise ValueError("expected 24 payload bytes")
    block = int(seq).to_bytes(2, 'big') + data
    return block + zlib.crc32(context+block).to_bytes(4, 'big')


def check(scores, context=b"", duplicate=None):
    packet = fec64.decode(scores)
    if packet is not None and (packet == duplicate or
            zlib.crc32(context+packet[:26]) == int.from_bytes(packet[26:], 'big')):
        return packet
    return None


@lru_cache(maxsize=12)
def _layout(level, rv):
    # The first six columns span the alphabet. Add parity projections with
    # increasing spreading, permuting them for the second redundancy version.
    n = CHIPS[level]
    rng = np.random.default_rng([148271, level, rv])
    basis = 1 << np.arange(6)
    rest = np.setdiff1d(np.arange(1, 64), basis)
    masks = np.r_[basis, rng.permutation(rest), rng.permutation(np.arange(1, 64))][:n]
    sign = np.array([1. - 2*(bin(i).count("1") % 2) for i in range(64)])
    alphabet = sign[np.arange(64)[:, None] & masks]
    m = n + (n+3)//4
    pilots = np.arange(m) % 5 == 0
    pre = rng.choice([-1., 1.], PREAMBLE[level])
    spreading = rng.choice([-1., 1.], (80, m))
    return pre, spreading, pilots, alphabet


def wave(packet, level, rv=0, *, layout=_layout):
    pre, spreading, pilots, alphabet = layout(level, rv)
    chips = spreading.copy()
    chips[:, ~pilots] *= alphabet[fec64.encode(packet)]
    return shape(np.r_[pre, chips.ravel()])


@dataclass
class Reception:
    packet: bytes = None
    level: int = None
    scores: np.ndarray = None
    score: float = 0.
    lag: int = 0
    hz: float = 0.
    snr: float = None
    combined: bool = False
    version: int = 0


def receive(rx, rv=0, prior=None, compensate=True, rescue=False, *, layout=_layout,
            fallback=None, verify=check):
    """Pass rv=None to search both normal and incremental redundancy probes."""
    best = Reception()
    for version in ((0, 1) if rv is None else (rv,)):
        for level in range(len(CHIPS)):
            pre = layout(level, version)[0]
            score, lag, hz = acquire(rx, shape(pre))
            if score > best.score:
                best = Reception(level=level, score=score, lag=lag, hz=hz, version=version)
    if best.score < 14:
        return Reception(score=best.score)
    if rv is None and not best.version:
        prior = None
    pre, spreading, pilots, alphabet = layout(best.level, best.version)
    n = len(pre) + spreading.size
    y = rx[best.lag:best.lag + n*SPS + len(FILTER)-1]
    if len(y) < n*SPS + len(FILTER)-1:
        return best
    y = y * np.exp(-2j*np.pi*best.hz*np.arange(len(y))/BASE_RATE)
    matched = np.convolve(y, FILTER, mode='valid')
    total = np.mean(abs(y)**2)
    if not total > 0:
        return best
    raw_hz = best.hz
    # Compare timing hypotheses on known pilots, before running LDPC.
    # A clock error shifts both the peak and the end of the data block.
    samples = matched[::SPS]
    body = samples[len(pre):].reshape(spreading.shape)*spreading
    anchors = body[:, pilots].ravel()
    t = np.flatnonzero(np.tile(pilots, 80))/BAUD
    span = len(pre)/BAUD
    fine, rate = _track(anchors, t, span, compensate)
    best.hz = raw_hz + fine
    tc = np.arange(body.size)/BAUD
    correction = np.exp(-2j*np.pi*(fine*tc + .5*rate*tc**2)).reshape(body.shape)
    if compensate:
        samples = _retime(matched, pre, spreading, pilots, correction, fine, rate)
        body = samples[len(pre):].reshape(spreading.shape)*spreading
    body *= correction
    gain = body[:, pilots].mean()
    signal = abs(gain)**2/SPS
    noise = max(total - signal, total*.01)
    best.snr = 10*np.log10(max(1.e-10, signal/noise*BASE_RATE/REFERENCE_HZ))
    data = (body[:, ~pilots]*gain.conjugate()).real
    best.scores = (data @ alphabet.T)*(2/noise)
    if prior is not None:
        best.packet = verify(prior + best.scores)
        best.combined = best.packet is not None
    if best.packet is None:
        best.packet = verify(best.scores)
    if rescue and best.packet is None and best.level >= 2:
        # A local estimate follows non-linear changes in phase. Do this only
        # on CRC failures and keep the original soft observations for ARQ.
        seconds = spreading.shape[1]/BAUD
        width = 1.1/seconds
        grid = np.arange(-int(3*width), int(3*width)+1)
        w = np.exp(-.5*(grid/width)**2)
        local = np.convolve(body[:, pilots].mean(axis=1), w, mode="same")
        local = local / np.convolve(np.ones(80), w, mode="same")
        local_data = (body[:, ~pilots]*local[:, None].conj()).real
        alt = (local_data @ alphabet.T)*(2/noise)
        best.packet = verify(alt)
        if best.packet is None and prior is not None:
            best.packet = verify(alt + prior)
            best.combined = best.packet is not None
    if fallback is not None and best.packet is None:
        fallback(best, body, pilots, alphabet, gain, noise, prior, verify)
    return best


def _track(anchors, t, span, compensate):
    """Estimate residual frequency and its slope against the pilot grid."""
    if not compensate:
        size = 1 << (len(anchors)*16-1).bit_length()
        f = np.fft.fftfreq(size, (t[-1]-t[0])/(len(t)-1))
        window = abs(f) <= min(2., 1./span)
        power = abs(np.fft.fft(anchors, size))**2
        return f[np.argmax(power*window)], 0.
    # Integrate at most six adjacent pilot chips before the slope search.
    group = max(1, len(anchors)//320)
    while len(anchors) % group:
        group -= 1
    a = anchors.reshape(-1, group).mean(axis=1)
    times = t.reshape(-1, group).mean(axis=1)
    period = (times[-1]-times[0])/(len(times)-1)
    size = 1 << (len(a)*8-1).bit_length()
    f = np.fft.fftfreq(size, period)
    duration = t[-1]
    extent = int(np.ceil(duration*1.1))
    slopes = np.arange(-extent, extent+1)/duration**2
    probes = a * np.exp(-1j*np.pi*slopes[:, None]*times**2)
    power = abs(np.fft.fft(probes, size, axis=1))**2
    # The preamble measures frequency at its midpoint before the data.
    plausible = abs(f - slopes[:, None]*span/2) < min(2., 1./span)
    i, j = np.unravel_index(np.argmax(power*plausible), power.shape)
    return f[j], slopes[i]


def _retime(matched, pre, spreading, pilots, correction, fine, rate):
    """Fit a constant sampling-rate mismatch using the acquired phase track."""
    pos = np.flatnonzero(np.tile(pilots, 80)) + len(pre)
    t = np.arange(-len(pre), 0)/BAUD
    header = pre*np.exp(-2j*np.pi*(fine*t + .5*rate*t**2))
    weights = np.r_[header, (correction*spreading)[:, pilots].ravel()]
    indices = np.r_[np.arange(len(pre)), pos]*SPS
    # Search a bounded timing offset at the end of the burst. The coarse
    # timing estimate applies to the middle of the preamble.
    middle = len(pre)*SPS/2
    delta = np.arange(-6, 7)[:, None] / max(50000, len(matched))
    trial = indices + delta*(indices-middle)
    values = np.interp(trial, np.arange(len(matched)), matched)
    peak = np.argmax(abs((values*weights).sum(axis=1)))
    offset = delta[peak, 0]
    x = np.arange(len(pre)+spreading.size)*SPS
    return np.interp(x + offset*(x-middle), np.arange(len(matched)), matched)
