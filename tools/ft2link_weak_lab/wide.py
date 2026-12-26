"""Optional 1,800-baud path using the same QAM encoder and a 12 kHz PCM channel.

The receiver searches 0..1 seconds in overlapping windows. Frequency offsets,
echo delays and fading rates are specified in physical rather than symbol time.
"""
import csv
import sys
import numpy as np
from audio_channel import AUDIO_RATE, CARRIER, REFERENCE_HZ, occupied99
import fast_qam

RATE = 5400
EDGE = 1320


def _sizes(samples, rate):
    # Whole 1/60 s intervals align the carrier and both sample rates.
    ticks = (samples*60 + rate-1)//rate + 2
    return ticks*(RATE//60), ticks*(AUDIO_RATE//60), ticks*(EDGE//60)


def modulate(z):
    n, m, side = _sizes(len(z), RATE)
    y = np.fft.fft(z, n)
    centre = CARRIER*m//AUDIO_RATE
    band = np.zeros(m//2+1, complex)
    band[centre-side:centre+side] = np.r_[y[-side:], y[:side]] * (m/(2*n))
    return np.fft.irfft(band, m)[:round(len(z)*AUDIO_RATE/RATE)]


def demodulate(x):
    n, m, side = _sizes(len(x), AUDIO_RATE)
    y = np.fft.rfft(x.astype(float)/32768, m)
    centre = CARRIER*m//AUDIO_RATE
    base = np.zeros(n, complex)
    base[:side], base[-side:] = y[centre:centre+side], y[centre-side:centre]
    return np.fft.ifft(base*(2*n/m))[:round(len(x)*RATE/AUDIO_RATE)]


def channel(z, snr, rng, hf=True, noise_only=False):
    lead = rng.integers(10800)
    offset = rng.uniform(-3, 3)
    phi, theta = rng.uniform(-np.pi, np.pi, 2)
    t = np.arange(len(z))/RATE
    envelope = z * np.exp(1j*(2*np.pi*offset*t + phi))
    if hf:
        envelope *= .8 + .2*np.cos(2*np.pi*.36*t + theta)
    y = modulate(envelope)
    sigma = np.sqrt(AUDIO_RATE/(2*REFERENCE_HZ)*10.**(-snr/10))
    audio = rng.normal(0., sigma, len(y)+13200)
    if hf:
        y = np.pad(y, (0, 18)) + .23*np.pad(y, (18, 0))
    if not noise_only:
        audio[lead:lead+len(y)] += y / np.sqrt(np.mean(y**2))
    peak = max(7.5*np.hypot(1, sigma), abs(audio).max())
    return np.rint(audio*(32767/peak)).astype(np.int16)


def receive(rx):
    # Each search of the common receiver covers 1200 samples.
    for lag in range(0, RATE, 1100):
        result = fast_qam.receive(rx[lag:])
        if result is not None:
            return result
    return None


def sweep(count=30):
    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(("channel","snr_db","bits","bytes","seconds","bit_s","max_bw99",
                  "trials","correct","wrong"))
    for bits in (8, 6):
        for name in ("hf","awgn","noise"):
            for snr in ((0,) if name == 'noise' else (20, 24, 27, 30, 35)):
                good = bad = bw = 0
                for i in range(count):
                    rng = np.random.default_rng([911821, i, bits])
                    data = rng.bytes(4096)
                    z = fast_qam.wave(data, bits)
                    pcm = channel(z, snr, rng, name == 'hf', name == 'noise')
                    bw = max(bw, occupied99(modulate(z)))
                    decoded = receive(demodulate(pcm))
                    ok = decoded == data and name != 'noise'
                    good += ok
                    bad += decoded is not None and not ok
                out.writerow((name,snr,bits,len(data),round(len(z)/RATE,4),
                              round(len(data)*8*RATE/len(z),2),round(bw,2),count,good,bad))
                sys.stdout.flush()


if __name__ == "__main__":
    sweep()
