"""Measure sensitivity to a transmitter peak limit on strong QAM links.

The channel rescales the distorted signal to the same average power. This
isolates constellation distortion from any SNR change due to TX back-off.
"""
import csv
import sys
import numpy as np
from audio_channel import simulate, occupied99, to_audio
import fast_qam
import wide
from burst import clip_envelope


def trial(count=30):
    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(("band_hz","snr_db","bits","peak_above_rms_db","trials","ok","wrong",
                  "max_bw99_hz","p95_unclipped_papr_db"))
    for channel, snr in ((500, 25), (2300, 30)):
        for bits in (8, 6):
            for limit in (None, 6., 4., 3., 2.):
                good = bad = 0
                widths, papr = [], []
                for i in range(count):
                    rng = np.random.default_rng([4728056, i, channel])
                    data = rng.bytes(4096)
                    z = fast_qam.wave(data, bits)
                    rms = np.sqrt(np.mean(abs(z)**2))
                    papr.append(20*np.log10(abs(z).max()/rms))
                    if limit is not None:
                        z = clip_envelope(z, limit)
                    if channel == 500:
                        widths.append(occupied99(to_audio(z)))
                        rx = simulate(z, snr, rng, True)[0]
                        decoded = fast_qam.receive(rx)
                    else:
                        widths.append(occupied99(wide.modulate(z)))
                        pcm = wide.channel(z, snr, rng, True)
                        decoded = wide.receive(wide.demodulate(pcm))
                    good += decoded == data
                    bad += decoded is not None and decoded != data
                out.writerow((channel,snr,bits,limit if limit else "none",count,good,bad,
                              round(max(widths),1),round(np.percentile(papr,95),2)))
                sys.stdout.flush()


if __name__ == "__main__":
    trial()
