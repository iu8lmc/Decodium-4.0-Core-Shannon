"""Offline 1.2 kHz complex envelope ↔ 12 kHz real audio for FT2-Link trials.

The FFT filters operate on complete bursts. There is no radio or audio device
access. SNR is signal power divided by noise power in a 2500 Hz reference band.
"""

import numpy as np


BASE_RATE = 1200
AUDIO_RATE = 12000
CARRIER = 1500
REFERENCE_HZ = 2500
FACTOR = AUDIO_RATE // BASE_RATE


def _fft_size(n):
    """Pad to a short-factor FFT with the carrier exactly on a bin."""
    # Multiples of four give an integer 1500/1200 * size. Zero padding keeps
    # the periodic boundary away from both ends of a finite burst.
    size = ((n + 64 + 3) // 4) * 4
    while True:
        rest = size
        for p in (2, 3, 5, 7):
            while rest % p == 0:
                rest //= p
        if rest == 1:
            return size
        size += 4


def _band(size):
    centre = CARRIER * size // BASE_RATE
    return slice(centre - size // 2, centre + size // 2)


def to_audio(z):
    """Interpolate, mix to 1500 Hz and return real floating-point samples."""
    z = np.asarray(z, dtype=np.complex128)
    if z.ndim != 1 or not z.size:
        raise ValueError("Expected a non-empty complex envelope")
    size = _fft_size(len(z))
    spectrum = np.zeros(size * FACTOR // 2 + 1, dtype=np.complex128)
    # The inverse real transform supplies the conjugate negative frequencies.
    spectrum[_band(size)] = np.fft.fftshift(np.fft.fft(z, n=size)) * (FACTOR / 2)
    return np.fft.irfft(spectrum)[:len(z) * FACTOR]


def from_audio(x):
    """Extract 900–2100 Hz before decimation. Accept float audio or PCM16."""
    x = np.asarray(x)
    if x.ndim != 1 or not x.size or np.iscomplexobj(x):
        raise ValueError("Expected non-empty real mono audio")
    if x.dtype == np.int16:
        x = x.astype(np.float64) / 32768
    n = (len(x) + FACTOR - 1) // FACTOR
    size = _fft_size(n)
    spectrum = np.fft.rfft(x, n=size * FACTOR)[_band(size)]
    return np.fft.ifft(np.fft.ifftshift(spectrum) * (2 / FACTOR))[:n]


def occupied99(x):
    """Bandwidth in Hz between the 0.5% and 99.5% energy quantiles of clean TX."""
    x = np.asarray(x)
    if x.ndim != 1 or not x.size or np.iscomplexobj(x):
        raise ValueError("Expected non-empty real mono audio")
    energy = np.abs(np.fft.rfft(x)) ** 2
    energy[0] *= 0.5
    if len(x) % 2 == 0:
        energy[-1] *= 0.5
    cumulative = np.cumsum(energy)
    if cumulative[-1] == 0:
        raise ValueError("Bandwidth is undefined for a silent signal")
    lo, hi = np.searchsorted(cumulative, cumulative[-1] * np.array([0.005, 0.995]))
    return float((hi - lo) * AUDIO_RATE / len(x))


def simulate(z, snr, rng, hf=False, noise_only=False):
    """Return decoded-input envelope, PCM16 recording and true start for scoring.

    Start is in fractional baseband samples and must be withheld from the
    receiver. The recording length stays constant for all delays. The HF
    stress case uses an echo and slow amplitude fading at equal mean power.
    """
    z = np.asarray(z, dtype=np.complex128)
    if z.ndim != 1 or not z.size:
        raise ValueError("Expected a non-empty complex envelope")
    lead = int(rng.integers(0, 10800))
    offset = rng.uniform(-3, 3)
    phase = rng.uniform(-np.pi, np.pi)
    fade_phase = rng.uniform(-np.pi, np.pi)
    # Real white noise occupies 0–6000 Hz. Unit mean TX power is measured on
    # the active burst only. Draw identical noise for paired signal/null runs.
    sigma = np.sqrt(AUDIO_RATE / (2 * REFERENCE_HZ) * 10 ** (-snr / 10))
    audio = rng.normal(0.0, sigma, size=len(z) * FACTOR + 13200)
    if not noise_only:
        t = np.arange(len(z)) / BASE_RATE
        envelope = z * np.exp(1j * (phase + 2 * np.pi * offset * t))
        if hf:
            envelope *= 0.8 + 0.2 * np.cos(2 * np.pi * 0.36 * t + fade_phase)
        burst = to_audio(envelope)
        if hf:
            delay = 18  # 1.5 ms at 12 kHz, including the carrier phase shift
            echo = np.zeros(len(burst) + delay)
            echo[:len(burst)] = burst
            echo[delay:] += 0.23 * burst
            burst = echo
        rms = np.sqrt(np.mean(burst ** 2))
        if not np.isfinite(rms) or rms <= 0:
            raise ValueError("Expected a finite, non-silent burst")
        audio[lead:lead + len(burst)] += burst / rms
    # Use a common gain for the whole recording, including the noise margins.
    # The receiver receives only the quantised samples, with no gain metadata.
    gain = 32767 / max(7.5 * np.hypot(1, sigma), np.max(np.abs(audio)))
    pcm = np.rint(audio * gain).astype(np.int16)
    return from_audio(pcm), pcm, lead / FACTOR
