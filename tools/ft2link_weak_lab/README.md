# FT2-Link weak signal research

The [adaptive speed experiments](SPEED.md) cover whole messages, files,
short exchanges, TX distortion, narrow filters and native frame tests.

The [adaptive audio prototype and earlier measurements](ADAPTIVE.md) cover
six rates, control traffic and packet recovery at −24 dB. The older baseband
experiment below is retained as a reference.

## Earlier baseband experiment

This standalone Python laboratory models candidate narrow-band signalling. It
is not connected to the Decodium modem, audio devices, CAT or PTT. It needs
Python and NumPy. Run it from any working directory.

```bash
python3 tools/ft2link_weak_lab/baseband.py
python3 tools/ft2link_weak_lab/baseband.py --hf
python3 tools/ft2link_weak_lab/baseband.py --pilots=32 --repeat=2
python3 tools/ft2link_weak_lab/baseband.py --pilots=32 --repeat=4
python3 tools/ft2link_weak_lab/baseband.py --pilots=32 --repeat=8
```

The random seed is fixed. The default experiment uses 24 payload bytes,
CRC-16, a terminated rate-1/2 K=7 convolutional code, eight repetitions,
144 baud and a known 256-symbol preamble. A 64-symbol pilot precedes every
64 coded data symbols and an additional trailing pilot is transmitted. The
burst lasts 50 seconds and carries 3.84 payload bit/s before acknowledgements
or other overhead. A search over a 250 ms time window and a limited frequency
range locates the preamble. Pilot phase estimates are interpolated and used
for soft Viterbi decoding. Frame correctness is checked against the original
payload and CRC. Independent noise-only windows are decoded to count CRC
acceptances. The search currently has no calibrated preamble acceptance
threshold and is not suitable for continuous operation.

The samples are complex baseband at 2880 samples/s with rectangular symbol
pulses. AWGN is calibrated against a 2500 Hz reference bandwidth using average
signal power. The model assumes a common sample clock. It does not model
ADC clipping, radio AGC, oscillator phase noise, Doppler spread, narrowband
interference, real-valued audio, occupied-bandwidth limits or ARQ. The sender
and receiver are not independent implementations. The `--hf` case adds a
frequency error uniformly chosen from ±1.5 Hz, slow sinusoidal fading and a
fixed echo of 0.23 amplitude delayed by 4 samples. Its signal is normalised
for equal average power. It is a synthetic stress case and does not establish
performance on HF.

| SNR in 2500 Hz | AWGN correct / 300 | Synthetic HF correct / 100 |
| --- | ---: | ---: |
| −19 dB | 300 | 100 |
| −20 dB | 300 | 100 |
| −21 dB | 300 | 100 |
| −22 dB | 284 | 77 |
| −23 dB | 175 | 31 |

The stored results include the number of acquisitions and CRC-valid wrong
payloads, and noise-only CRC acceptances. Across the 1500 AWGN noise-only
windows and 500 synthetic HF noise-only windows there were zero CRC
acceptances. This limited sample does not prove a false-acceptance rate.
At −22 dB the preamble score distributions overlap and no threshold is
currently applied. That is a blocker for claiming a useful blind receiver.

The baseline W500 benchmark in `tests/ft2link_bench.cpp`, with 24-byte frames
in a temporary build, decoded 0/30 frames at each SNR from −18 to −23 dB.
It used the existing real-audio waveform and a 5.152-second burst. These
are not matched waveforms or durations. Do not interpret the results as an
A/B test of delivered throughput or of a full FT2-Link session. The newer
experiment also does not test the HELLO, ACK or retransmission path.

With 32 pilots and eight repetitions the burst is approximately 37.8 seconds,
or 5.08 payload bit/s, and 226/300 frames decoded at −22 dB in AWGN. Four
repetitions with 32 pilots yielded 2/300 and two repetitions yielded 0/300 at
that SNR. These runs precede the final wrong-payload counter addition.

The figures in the external speed table have no established equivalent
measurement setup here. Matching a 500 Hz channel, the SNR reference, packet
length, channel conditions and delivered application throughput requires
further tests. The rectangular baseband pulses have not been verified to
meet a 500 Hz occupied-bandwidth limit.

The existing NARROW control path was also checked at −18, −20 and −22 dB
using 20 trials at each point. It recovered no 24-byte frames in these
samples. This matters because the current connection setup starts with a
NARROW HELLO. A candidate data waveform alone cannot establish a weak-signal
session. The control messages, acknowledgements, retry timers, queueing,
false positives and receive/transmit switching require an end-to-end design.
