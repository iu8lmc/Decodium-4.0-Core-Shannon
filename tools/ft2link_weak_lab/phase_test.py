"""Measure the optional local phase recovery on the same recorded inputs."""
import csv
import sys
import numpy as np
from adaptive import pack, wave, receive
from audio_channel import simulate
from stress import impair


def run():
    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(("snr_db", "peak_hz", "trials", "linear", "local_retry", "wrong"))
    for snr in (-24, -22):
        for wobble in (.1, .05, .15, 0):
            count_a = count_b = wrong = 0
            for i in range(50):
                rng = np.random.default_rng([3843271, i])
                p = pack(i, rng.bytes(24))
                sf, _ = rng.choice([-1, 1], 2)
                z = impair(wave(p, 5), 0, 0, sf*wobble)
                rx = simulate(z, snr, rng, True)[0]
                a = receive(rx)
                b = receive(rx, rescue=True)
                count_a += a.packet == p
                count_b += b.packet == p
                wrong += b.packet is not None and b.packet != p
            out.writerow((snr, wobble, 50, count_a, count_b, wrong))
            sys.stdout.flush()


if __name__ == "__main__":
    run()
