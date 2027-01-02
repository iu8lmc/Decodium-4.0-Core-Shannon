"""Offline FT2 sync experiment. Run with Python 3 and NumPy."""
from collections import Counter
from itertools import combinations, permutations, product
import numpy as np

# Detector/FtxSync.cpp sync4a..d and Detector/FtxBitmetrics.cpp gruppo
FT2 = ((0,1,3,2), (1,0,2,3), (2,3,1,0), (3,2,0,1))
TIME = np.array([33*g+i for g in range(4) for i in range(4)])


def offsets(times, tones):
    return Counter((int(times[j]-times[i]), tones[j]-tones[i])
                   for i, j in combinations(range(len(tones)), 2))


def score(groups):
    counts = offsets(TIME, sum(groups, ()))
    return max(counts.values()), sum(n*(n-1)//2 for n in counts.values())


def search():
    costas = [p for p in permutations(range(4)) if len(offsets(range(4), p)) == 6]
    welch = {tuple(pow(root, i+shift, 5)-1 for i in range(4))
             for root in (2,3) for shift in range(4)}
    assert set(FT2) <= welch <= set(costas)
    print('Costas, Welch, single block peak:', len(costas), len(welch), 1)
    results = [(score(g), g) for g in product(costas, repeat=4)]
    for name, pool in [('all', results), ('Welch', [(s,g) for s,g in results
                                                    if set(g) <= welch])]:
        best = min(pool)[0]
        print(name, len(pool), 'best', best, 'ties', sum(s == best for s,g in pool))
    print('FT2', score(FT2), 'candidate', min(results))
    return min(results)[1]


def simulate(candidate, db, wide=False, batches=100):
    # Orthogonal tone bins, complex AWGN with unit mean energy per bin.
    # Same payload and noise in each arm. Search +/-4 symbols and +/-1 bin.
    rng = np.random.default_rng(20261221)
    pad = 34 if wide else 4
    shifts = list(range(-4,5))
    if wide:
        shifts += [-34,-33,-32,32,33,34]
    dt, df = np.array(list(product(shifts, range(-1,2)))).T
    hits = []
    for _ in range(batches):
        shape = (256,103+2*pad,6)
        noise = (rng.normal(size=shape)+1j*rng.normal(size=shape))/np.sqrt(2)
        payload = rng.integers(1,5,size=(256,103))
        outcomes = []
        for groups in (FT2, candidate):
            tones = np.ravel(groups)+1
            payload[:,TIME] = tones
            rx = noise.copy()
            rx[np.arange(256)[:,None], pad+np.arange(103), payload] += 10**(db/20)
            values = rx[:,pad+TIME+dt[:,None], tones+df[:,None]]
            metric = abs(values.reshape(256,len(dt),4,4).sum(axis=3)).sum(axis=2)
            outcomes.append(metric.argmax(axis=1) == np.flatnonzero((dt == 0) & (df == 0))[0])
        hits.append(np.array(outcomes, dtype=float))
    a,b = np.hstack(hits)
    d = 100*(b-a)
    print(f'Es/N0 {db:+} dB n={len(a)} FT2 {100*a.mean():.2f}% candidate {100*b.mean():.2f}% '
          f'delta {d.mean():+.2f} +/- {1.96*d.std(ddof=1)/np.sqrt(len(d)):.2f} pp (95%)')


if __name__ == '__main__':
    candidate = search()
    for db in (-6,-3,0):
        simulate(candidate, db)
        print("Including adjacent groups:")
        simulate(candidate, db, wide=True)
