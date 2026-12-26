"""Test 500 Hz RX at the six ACK design points using independent HF samples."""
import csv
import sys
import numpy as np
from ack import ack_wave, hear_ack
from audio_channel import simulate, from_audio, AUDIO_RATE
from burst import bandlimit, _feedback


def filtered(audio):
    return from_audio(bandlimit(audio, 500))


def benchmark(count=100):
    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(("seed","level","snr_db","tests","old_detect","new_detect","wrong_key",
                  "strong_wrong_key","noise","tone","p90_abs_error_db"))
    for level, snr in enumerate((-11, -14, -17, -20, -22, -24)):
        rng = np.random.default_rng([490241, level])
        old = wrong = strong = noise = tones = 0
        errors = []
        for i in range(count):
            key, other = rng.bytes(30), rng.bytes(30)
            wave = ack_wave(key, level)
            x = filtered(simulate(wave, snr, rng, True)[1])
            old += hear_ack(x, key, level) is not None
            estimate = _feedback(x, key, level, 500)
            if estimate is not None:
                errors.append(abs(estimate-snr))
            wrong += _feedback(x, other, level, 500) is not None
            y = filtered(simulate(wave, 5, rng, True)[1])
            strong += _feedback(y, other, level, 500) is not None
            quiet = simulate(wave, snr, rng, True, noise_only=True)[1]
            noise += _feedback(filtered(quiet), key, level, 500) is not None
            freq = rng.uniform(1380,1620)
            tone = 10000*np.sin(2*np.pi*freq*np.arange(len(quiet))/AUDIO_RATE)
            tones += _feedback(filtered((tone + .1*quiet).astype(np.int16)), key, level, 500) is not None
        out.writerow((490241,level,snr,count,old,len(errors),wrong,strong,noise,tones,
                      round(np.percentile(errors,90),2) if errors else ""))
        sys.stdout.flush()


if __name__ == "__main__":
    benchmark()
