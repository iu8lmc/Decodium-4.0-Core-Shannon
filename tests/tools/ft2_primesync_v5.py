"""PrimeSync V5 offline RX experiment. Run with Python 3 and NumPy."""
import argparse
import csv
import sys
import numpy as np
from ft2_primesync import FT2, TIME

# float(im(mpmath.zetazero(i))) for i=1..8. No assumption about other zeros.
GAMMA = np.array([14.134725141734695, 21.022039638771556, 25.01085758014569,
                  30.424876125859512, 32.93506158773919, 37.586178158825675,
                  40.9187190121475, 43.327073280915])


def mangoldt(n):
    for p in range(2, n+1):
        if n % p == 0:
            while n % p == 0:
                n //= p
            return np.log(p) if n == 1 else 0.
    return 0.


def profiles():
    # One-based physical symbol positions, including gaps between groups.
    n = TIME + 1
    yield 'uniform', np.ones((4, 4))
    for name, raw in [('prime', [mangoldt(int(i)) for i in n]),
                      ('zeta', -np.cos(np.outer(np.log(n), GAMMA)).sum(axis=1))]:
        centered = np.reshape(raw, (4, 4))
        centered = centered - centered.mean(axis=1, keepdims=True)
        yield name, 1 + .25 * centered / np.max(abs(centered))


def scores(x, energy, w):
    # Normalized coherent power per group, then six pair products.
    z = (x*w).sum(axis=-1)
    m = abs(z)**2 / (energy * (w*w).sum(axis=-1))
    return sum(m[..., i]*m[..., j] for i in range(4) for j in range(i))


def samples(seed, db, fade, batches, jitter=False):
    rng = np.random.default_rng(seed)
    rows = np.arange(128)[:, None]
    tones = np.ravel(FT2)
    offsets = TIME + 4 + np.arange(-4, 5)[:, None]
    for _ in range(batches):
        shape = (128, 111, 4)
        rx = (rng.normal(size=shape)+1j*rng.normal(size=shape))/np.sqrt(2)
        payload = rng.integers(4, size=(128, 103))
        payload[:, TIME] = tones
        gain = np.ones((128, 103))
        if fade:
            gain[rows, rng.integers(4, size=(128, 1))*33 + np.arange(4)] = .25
        start = rng.integers(9, size=(128, 1)) if jitter else np.full((128, 1), 4)
        rx[rows, start+np.arange(103), payload] += gain * 10**(db/20)
        # 16 orthogonal bins per symbol, 12 unused noise bins.
        power = (abs(rx)**2).sum(axis=2) + rng.gamma(12., size=shape[:2])
        energy = power[:, offsets].reshape(128, 9, 4, 4).sum(axis=-1)
        x = rx[:, offsets, tones].reshape(128, 9, 4, 4)
        yield x, energy, start[:, 0]


def run(seed, db, fade, batches=80):
    hits = []
    for x, energy, start in samples(seed, db, fade, batches):
        hits.append([scores(x, energy, w).argmax(axis=1) == start for _, w in profiles()])
    baseline, *variants = np.hstack(hits).astype(int)
    for (name, _), trial in zip(list(profiles())[1:], variants):
        d = trial - baseline
        yield [seed, db, int(fade), name, len(d), baseline.sum(), trial.sum(),
               (d > 0).sum(), (d < 0).sum(), round(100*d.mean(), 3),
               round(196*d.std(ddof=1)/np.sqrt(len(d)), 3)]


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--seed', type=int, default=151000)
    args = parser.parse_args()
    writer = csv.writer(sys.stdout, lineterminator='\n')
    writer.writerow('seed es_n0_db fade weights trials uniform_hits hits gains losses delta_pp ci95_half_pp'.split())
    for fade in (False, True):
        for db in (-6, -3, 0):
            writer.writerows(run(args.seed+10*fade+db, db, fade))
