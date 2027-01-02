"""Experimental shorter weak profile with symbol-by-symbol phase recovery.

Run python3 swift.py >swift.csv to reproduce the paired sweep. These curves
describe data frames on synthetic PCM. No ACK airtime or retries are included.
"""
from functools import lru_cache

import numpy as np

import adaptive
from audio_channel import BASE_RATE


@lru_cache(maxsize=12)
def layout(level, rv):
    pre, spreading, pilots, alphabet = adaptive._layout(level, rv)
    if level != 5 or rv != 0:
        return pre, spreading, pilots, alphabet
    # Keep all 96 data chips, uniformly allocating 14 pilots per symbol.
    mask = np.zeros(110, dtype=bool)
    mask[np.arange(14)*110//14] = True
    return pre, spreading[:, :110], mask, alphabet


def phase_scores(body, pilots, alphabet, amplitude, noise, sigma=.42):
    """Marginalise a slowly varying phase over the unknown 64-way symbols."""
    # The pilot sum is common to all the data hypotheses within a symbol.
    hypothesis = np.einsum('ic,jc->ij', body[:, ~pilots], alphabet)
    hypothesis += body[:, pilots].sum(axis=1, keepdims=True)
    ph = np.arange(32)*2*np.pi/32
    # The pilot phase can be poor in this branch. Use a single shared amplitude.
    ll = (hypothesis[:, :, None] * np.exp(-1j*ph)).real * (2*amplitude/noise)
    likelihood = np.exp(ll - ll.max(axis=(1, 2), keepdims=True))
    marginal = likelihood.sum(axis=1)
    # Each forward/backward message excludes the current observation.
    kernel = np.exp((np.cos(ph[:,None]-ph)-1)/sigma**2)
    left = np.ones_like(marginal)
    right = np.ones_like(marginal)
    for messages, obs in ((left, marginal), (right[::-1], marginal[::-1])):
        for i in range(1, len(messages)):
            state = messages[i-1] * obs[i-1]
            messages[i] = np.einsum('i,ij->j', state, kernel)
            messages[i] /= messages[i].sum()
    posterior = (likelihood * (left*right)[:, None, :]).sum(axis=2)
    return np.log(np.maximum(posterior, 1.e-100))


def fallback(best, body, pilots, alphabet, gain, noise, prior, verify):
    if best.level != 5:
        return
    # When the phase varies, the coherent pilot mean underestimates amplitude.
    # The preamble score gives a second estimate using a shorter time span.
    pre = np.sqrt(noise*(best.score-1) / adaptive.PREAMBLE[best.level])
    scores = phase_scores(body, pilots, alphabet, max(pre, abs(gain)), noise)
    best.packet = verify(scores)
    if best.packet is None and prior is not None:
        best.packet = verify(prior + scores)
        best.combined = best.packet is not None


def wave(packet, level, rv=0):
    return adaptive.wave(packet, level, rv=rv, layout=layout)


def _timing_retry(rx, best, prior, verify):
    """Refit a smooth phase using both the preamble and pilots after a miss."""
    pre, spreading, pilots, alphabet = layout(best.level, best.version)
    n = (len(pre)+spreading.size)*adaptive.SPS + len(adaptive.FILTER)-1
    # A frequency estimate from the initial decode is retained. The candidate
    # alignments are one baseband sample apart, one fifth of a chip.
    lags = [best.lag+i for i in (0, -1, 1) if 0 <= best.lag+i <= len(rx)-n]
    if not lags:
        return
    lo = min(lags)
    y = rx[lo:max(lags)+n]
    y = y * np.exp(-2j*np.pi*best.hz*np.arange(len(y))/BASE_RATE)
    noise = np.mean(abs(y)**2)
    if not noise > 0:
        return
    matched = np.convolve(y, adaptive.FILTER, mode="valid")
    # Use one complex observation per eighth of the preamble and per pilot
    # group. The resulting 88 points support a quadratic residual phase fit.
    t = np.r_[(np.arange(8)-7.5)*len(pre)/8,
              (np.arange(80)+.5)*spreading.shape[1]] / adaptive.BAUD
    weights = np.r_[np.full(8, len(pre)//8), np.full(80, pilots.sum())]
    basis = np.stack((np.ones_like(t), t, t*t), axis=1)
    fit = np.linalg.solve((basis.T*weights) @ basis, basis.T)
    samples = np.arange(spreading.size).reshape(spreading.shape)/adaptive.BAUD
    for lag in lags:
        first = lag-lo
        chips = matched[first:first+(len(pre)+spreading.size)*adaptive.SPS:adaptive.SPS]
        body = chips[len(pre):].reshape(spreading.shape)*spreading
        header = (chips[:len(pre)]*pre).reshape(8, -1).sum(axis=1)
        obs = np.r_[header, body[:, pilots].sum(axis=1)]
        amp = obs.sum()/weights.sum()
        phase = np.zeros(3)
        for _ in range(3):
            if abs(amp)**2 < 1.e-6*noise:
                break
            # Small-angle update. obs contains sums, so its implicit
            # weights already match the chip counts in the normal matrix.
            step = fit @ (obs/amp).imag
            phase += step
            obs *= np.exp(-1j*(basis @ step))
            amp = obs.sum()/weights.sum()
        body *= np.exp(-1j*(phase[0]+samples*(phase[1]+samples*phase[2])))
        scores = (body[:, ~pilots]*amp.conjugate()).real @ alphabet.T * (2/noise)
        if prior is not None:
            best.packet = verify(prior+scores)
            best.combined = best.packet is not None
        if best.packet is None:
            best.packet = verify(scores)
        if best.packet is not None:
            best.lag = lag
            best.scores = scores
            break


def receive(rx, rv=None, prior=None, verify=adaptive.check):
    best = adaptive.receive(rx, rv=rv, prior=prior, rescue=True, layout=layout,
                            fallback=fallback, verify=verify)
    if best.level == 5 and best.packet is None and best.scores is not None:
        _timing_retry(rx, best, prior if best.version else None, verify)
    return best


def _trial(i, snr, channel, sweep, ppm, wobble):
    from audio_channel import simulate
    from stress import impair

    rng = np.random.default_rng([SEED, i])
    packet = adaptive.pack(i, rng.bytes(24))
    sf, sc = rng.choice([-1, 1], 2)
    result = []
    for frame in (adaptive.wave(packet, 5), wave(packet, 5)):
        # Different durations. Pair initial phase, timing, frequency offset,
        # echo, fading and the common prefix of the Gaussian noise stream.
        channel_rng = np.random.default_rng([SEED, i, 1])
        z = impair(frame, sf*sweep, sc*ppm, sf*wobble)
        y, _, _ = simulate(z, snr, channel_rng, hf=channel=="hf",
                           noise_only=channel=="noise")
        if not result:
            decoded = adaptive.receive(y, rv=None, rescue=True)
        else:
            decoded = receive(y)
        ok = channel != "noise" and decoded.packet == packet
        result.append((ok, not ok and decoded.packet is not None))
    (a, bad_a), (b, bad_b) = result
    return a, b, b and not a, a and not b, bad_a, bad_b


SEED = 4718032


def benchmark():
    import csv
    import sys
    from concurrent.futures import ThreadPoolExecutor

    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(("seed", "snr_db", "channel", "sweep_hz", "ppm", "wobble_hz",
                     "trials", "A_seconds", "B_seconds", "A_bps", "B_bps",
                     "correct_A", "correct_B", "B_only", "A_only", "wrong_A", "wrong_B"))
    durations = np.array([len(tx(bytes(30), 5)) / BASE_RATE for tx in (adaptive.wave, wave)])
    rates = np.round(np.r_[durations, 192 / durations], 3)
    cases = (
        (-24, "hf", 0, 0, 0, 200),
        (-24, "hf", .93, 50, 0, 100),
        (-24, "hf", 0, 0, .05, 100),
        (-24, "hf", 0, 0, .10, 100),
        (-24, "hf", 0, 0, .15, 100),
        (-24, "awgn", 0, 0, 0, 200),
        (-25, "hf", 0, 0, 0, 200),
        (-24, "noise", 0, 0, 0, 200),
    )
    with ThreadPoolExecutor(4) as pool:
        for *params, trials in cases:
            result = list(pool.map(lambda i: _trial(i, *params), range(trials)))
            writer.writerow((SEED, *params, trials, *rates, *np.sum(result, axis=0)))
            sys.stdout.flush()


if __name__ == "__main__":
    benchmark()
