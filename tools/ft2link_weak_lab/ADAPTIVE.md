# Adaptive FT2-Link audio experiment

This is an offline modem for repeatable measurements. It uses no audio device,
PTT or radio. Nothing in this directory changes the released application.
The control format is experimental. It requires compatible endpoints.

## Reproduce

From this directory with Python 3.10+, NumPy and a C++17 compiler for the last
test, run the following commands. The generators have fixed seeds. CPU times
depend on the machine and other running processes.

```sh
python3 test_adaptive.py
python3 bench_adaptive.py > adaptive_awgn.csv
python3 bench_adaptive.py --hf > adaptive_hf.csv
python3 bench_adaptive.py --noise --trials 1000 > adaptive_noise.csv
python3 stress.py > stress.csv
python3 phase_test.py > phase.csv
python3 ack.py > ack.csv
python3 link.py > link.csv
python3 native_test.py
```

## Radio model

All SNRs use mean active signal power relative to noise in 2,500 Hz. The
simulator synthesises a real, 12 kHz mono waveform centred at 1,500 Hz and
quantises the entire noisy recording to PCM16. Timing is random within
0–900 ms. Carrier error is uniform within ±3 Hz. The receiver searches the
first second for a preamble at each rate and estimates residual carrier error,
phase slope and sampling-clock mismatch from known pilots. It receives neither
the applied SNR nor the true offset. It operates on one buffered burst per
window. Continuous scanning, independent AGC and transceiver turnaround remain
untested.

The HF case adds a 1.5 ms echo of relative amplitude 0.23 and sinusoidal
amplitude fading at 0.36 Hz. It normalises mean signal power after applying
these effects. This model omits deep independent multipath fading, impulsive
interference, adjacent signals, clipping and radio filters. The separate stress
suite directly varies oscillator frequency and sample clocks. No on-air
performance or comparison against another modem follows from these results.

## Packet design and results

A 16-bit sequence, 24 application bytes and CRC-32 form a 30-byte input.
A rate-1/2 GF(64) LDPC code maps it to 80 symbols. Each symbol selects a
binary sequence of length 6, 12, 24, 48, 72 or 96. Extra projections of
the same symbol increase energy per bit. A different sequence of projections
and pilot signs on the retry lets the receiver add soft symbol scores across
rates. A packet needs a valid syndrome and CRC. A bounded stop-and-wait
receiver also checks sequence order and suppresses duplicate deliveries.

The transmitter uses shaped BPSK at 240 baud. The largest measured 99% energy
bandwidth was 284.28 Hz across the first ten clean bursts at each test point.
This statistic is not a spectral mask test.

| Level | SNR sampled | Seconds for 24 bytes | Payload bit/s before ACK | AWGN correct | Echo and fading correct |
| --- | ---: | ---: | ---: | ---: | ---: |
| 0 | −9 | 3.117 | 61.60 | 200/200 | 200/200 |
| 1 | −13 | 5.65 | 33.98 | 200/200 | 200/200 |
| 2 | −17 | 11.15 | 17.22 | 200/200 | 200/200 |
| 3 | −20 | 22.05 | 8.71 | 200/200 | 200/200 |
| 4 | −22 | 33.05 | 5.81 | 200/200 | 200/200 |
| 5 | −24 | 44.05 | 4.36 | 200/200 | 199/200 |
| 5 | −25 | 44.05 | 4.36 | 164/200 | 116/200 |
| 5 | −26 | 44.05 | 4.36 | 26/200 | 9/200 |

The sampled points are not guaranteed thresholds. No false packet passed in
1,000 noise-only windows. The sweep uses a known redundancy version and the
linear tracker. On first-pass failures at level 5, decoding two bursts
independently versus combining them on the same recordings yielded 165 versus
200 successes out of 200 at −25 dB with echo and fading, and 24 versus 180 at
−26 dB. Both counts include first-pass successes. This test excludes ACK loss
and each additional burst costs 44.05 seconds.

The [earlier reference](baseline24/README.md) at −24 dB used a different
waveform, channel model, timing window and 50-second duration. Its results
cannot isolate the improvement due to any single change.

## Paired tests

The [stress results](stress.csv) compare the same PCM with constant frequency
and with linear frequency and clock correction. At −24 dB, a ±0.93 Hz total
linear change over a burst, ±50 ppm clock error, echo and fading gave 0/50
versus 49/50. With sinusoidal frequency excursions of 0.10 Hz peak every
ten seconds, both recovered 0/50. The [local phase retry](phase.csv) runs
only after a failed CRC and recovered 39/50 on the latter recordings. At
0.15 Hz peak it recovered only 13/50. Some cases in the linear test lose
individual messages recovered by the constant-frequency estimator.

## Delivery and adaptation

The [link benchmark](link.csv) uses the local phase retry and searches both
redundancy versions. Each transfer sends a dedicated HELLO then nine blocks
for 200 random application bytes. Receipt triggers a packet-specific
confirmation lasting 0.55–5 seconds. The sender estimates reciprocal SNR from
the confirmation, adds an upgrade margin and slows down after missed replies.
There are at most three transmissions per block. The third uses level 5.
The controller never sees the simulated channel settings. There is one
outstanding ordered transfer between two fixed test endpoints. No concurrent
sessions, replay handling, live timers or external peers were exercised.

The baseline fixes level 5. The variable path uses −24, −21, −17, −12, −8,
−8, −16, −24, −21 and −12 dB by block, including HELLO. Each policy uses the
same block payloads and seeds. Different packet durations yield different
recording lengths. The model counts both audio windows with 1.1 seconds of
padding per direction including on missed acknowledgements. CPU processing
latency is excluded. Each cell below represents ten complete transfers.

| Channel | Fixed bit/s | Adaptive bit/s | Adaptive mean seconds per 200 bytes |
| --- | ---: | ---: | ---: |
| Constant −24 dB | 3.091 | 3.091 | 517.63 |
| Variable | 3.122 | 4.309 | 371.27 |
| Constant −8 dB | 3.122 | 15.377 | 104.05 |

The [confirmation checks](ack.csv) detected 1,200/1,200 intended ACKs.
They accepted zero of 1,200 noise windows, 1,200 wrong-packet matches at
the test SNR and 1,200 strong wrong-packet matches at +5 dB. A finite sample
does not establish a zero error rate. An asymmetric path can overestimate
forward SNR.

The separate native test compiles Decodium's existing C++ frame, handshake and
session code. It exchanges serialised HELLO, HELLO_ACK, five DATA and five ACK
frames through 22 level-5 audio blocks at −24 dB with echo and fading. All 200
bytes were reassembled in C++ with 22 transmissions. This test supplies frame
boundaries and lengths externally and bypasses the production physical modem.
It uses different framing from the throughput benchmark. A native streaming
receiver and integration with the live scheduler are still needed.
