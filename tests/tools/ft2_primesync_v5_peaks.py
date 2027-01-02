"""FT2 offline timing shortlist. Two distinct symbol offsets per method."""
import csv
import sys
import numpy as np
from ft2_primesync_v5 import samples, scores

NAMES = ('strongest', 'prime_bonus', 'prime_only', 'control_bonus')


def shortlist(metric):
    first = metric.argmax(axis=1)
    distance = abs(np.arange(metric.shape[1]) - first[:, None])
    rest = np.where(distance == 0, -np.inf, metric)
    prime = np.isin(distance, [2, 3, 5, 7])
    control = np.isin(distance, [1, 4, 6, 8])
    second = np.stack([rest.argmax(axis=1),
                       (rest * (1 + .10 * prime)).argmax(axis=1),
                       np.where(prime, rest, -np.inf).argmax(axis=1),
                       (rest * (1 + .10 * control)).argmax(axis=1)])
    assert np.all(second != first)
    return first, second


def evaluate(seed, db, fade):
    hits = []
    first_hits = 0
    for x, energy, start in samples(seed, db, fade, 80, jitter=True):
        first, second = shortlist(scores(x, energy, np.ones((4, 4))))
        first_hits += (first == start).sum()
        hits.append((first == start) | (second == start))
    results = np.hstack(hits).astype(int)
    for name, trial in zip(NAMES, results):
        d = trial - results[0]
        yield [seed, db, int(fade), name, len(d), first_hits, trial.sum()-first_hits,
               trial.sum(), (d>0).sum(), (d<0).sum()]


if __name__ == '__main__':
    out = csv.writer(sys.stdout, lineterminator='\n')
    out.writerow('seed es_n0_db fade method trials first recovered total gained lost'.split())
    for base in (351000, 451000):
        for fade in (False, True):
            for db in (-6, -3, 0):
                out.writerows(evaluate(base+10*fade+db, db, fade))
