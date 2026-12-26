# FT2-Link speed experiments in Python

For the integrated C++ modem and the current application tests, see
[native goodput measurements](NATIVE_GOODPUT.md). The figures below
describe the earlier Python experiment.

This is a local, offline prototype. It runs between two simulated endpoints.
The new modem has no connection to Decodium's live audio, UI or PTT. It needs
a compatible peer. No on-air measurement or comparison with another modem
running on the same recordings has taken place.

## Complete transfers

Each row uses ten independently generated binary messages with compression
disabled. The receiver reconstructs the original bytes and the sender waits
for a matching audio confirmation. Goodput is the number of bits in confirmed
messages divided by simulated elapsed time over **all** attempts. Each TX and
each ACK include a 1.1 s window allowance, including a random start delay of
up to 0.9 s. The clock includes opening, coding, pilots, padding, retries and
ACKs. CPU time and hardware turnaround beyond the allowance are excluded.

The [six-rate reference](burst_a.csv) and [new modem](burst_b.csv) use the
same payloads and seeds. The waveforms differ in length and cadence. They
are two versions of the research modem. See below for the separate C++ test.

| 200 bytes on 500 Hz | A mean time | B mean time | B goodput |
| --- | ---: | ---: | ---: |
| −24 dB | 517.625 s | 445.575 s | 3.59 bit/s |
| Variable | 206.785 s | 172.633 s | 9.27 bit/s |
| −8 dB | 104.050 s | 26.017 s | 61.50 bit/s |
| 0 dB | 104.050 s | 13.947 s | 114.72 bit/s |
| +25 dB | 104.050 s | 9.987 s | 160.21 bit/s |

The variable case samples the same 35 s step schedule at the start of each
attempt and holds it through the ACK. The values in dB are −24, −21, −17,
−12, −8, −8, −16, −24, −21 and −12, repeated as needed. The two modems
reach different parts of this path at different points in a message.

| Band | SNR | Bytes | B mean time | B goodput |
| --- | ---: | ---: | ---: | ---: |
| 500 Hz | +16 dB | 64,000 | 355.04 s | 1,442 bit/s |
| 500 Hz | +25 dB | 64,000 | 255.87 s | 2,001 bit/s |
| 2,300 Hz | +24 dB | 64,000 | 83.75 s | 6,114 bit/s |
| 2,300 Hz | +30 dB | 64,000 | 67.53 s | 7,581 bit/s |
| 500 Hz | +25 dB | 4,096 | 22.87 s | 1,433 bit/s |
| 2,300 Hz | +30 dB | 4,096 | 11.78 s | 2,781 bit/s |

The 64,000-byte results at +25 and +30 dB also held with an ideal 500 or
2,300 Hz rectangular filter applied to both receive directions. The filtered
−24 dB case took 450.7 s for 200 bytes. All 150 B transfers completed,
including the repeated filter scenarios. Ten trials per condition cannot
establish a field failure rate. The [published VARA HF figures from 2024](https://www.varac-hamradio.com/group/varac-hf-discussion-forum/discussion/2b821ebf-7049-4d73-9b74-2bde05aee09f)
are nominal speed references. The corresponding channel, overhead, signal
level and test procedure are unknown.

## How it works

* Six weak profiles use GF(64) LDPC, phase recovery and alternate redundancy
  on retries. The slowest first attempt uses 14 pilots per 96 data chips.
  In [paired tests](swift.csv), one 24-byte frame at −24 dB took 40.717 s
  versus 44.050 s and delivered 200/200 versus 197/200. At −25 dB it
  delivered 139/200 versus 121/200, with 59 gains and 41 losses.
* Six [intermediate modes](mid.csv) carry 56, 116, 236 or 960 bytes at
  400 baud. A carrier sweep runs after a failed CRC. With a ±0.2 Hz linear
  change across a frame the result improved from 691 to 1,134 correct out
  of 1,140. At fixed offset, 1,136/1,140 HF frames passed. No noise-only
  window passed in 1,140 trials.
* [64-QAM and 256-QAM](fast_qam.csv) use interleaved rate-4/5 LDPC and a
  fractionally spaced equaliser at 400 baud or [1,800 baud](wide.csv).
  The nominal narrow sweep disables clock rescue. With 20, 37 or 50 ppm
  of signed clock error plus ±0.2 Hz of change, [clock recovery](fast_clock.csv)
  on failed long frames improved 0/900 to 899/900 in the narrow mode.
  Up to two narrow or five wide subframes share one ACK. The first
  subframe supplies the cadence. The last may use a shorter code.
* A short greeting carries the first nine data bytes. The two endpoints
  have fixed three-byte station IDs. Session CRC, byte position, object CRC
  and cumulative prefix confirmations protect against accidental mixing.
  These provide no authentication or replay protection. Repeated data must
  agree byte for byte. The receiver checks the length and CRC after unpacking.
  Four attempts per turn bound retries. The slowest profile is the last
  resort. A sender uses the measured ACK, caps the rate after loss and
  increases it cautiously. The wide path requires explicit opt-in.
* With a [500 Hz receiver filter](filtered.csv), accounting for the filter
  in the ACK test and estimating noise within the passband improved −24 dB
  detections from 77/100 to 100/100. All six levels together detected 600/600.
  No false confirmations occurred in 2,400 negative controls covering wrong
  keys, strong unrelated ACKs, noise and tones.
* The [chat test](chat.csv) starts each series of ten messages without a
  rate estimate. The next nine may reuse the last confirmed mode for the
  same peer. An entire short message can then travel with the greeting.
  For 200 bytes the subsequent mean fell from 9.987 to 4.120 s at +25 dB on
  500 Hz and from 8.921 to 3.054 s at +30 dB on 2,300 Hz. All 200 transfers
  completed. Optional [lossless packing](textcodec.csv) reduced 24 example
  messages from 1,185 to 719 bytes. The eight random samples stayed at 527
  bytes. This saving is excluded from all speed tables.

## Native implementation and limits

The [native C++ reference](native_speed.csv) uses the existing
`runWideAudioPipeline` with a clean signal, handshake in memory, one frame
per window, audio ACKs and 250 ms switching delays. At 200 bytes the
reported times were 50.260 s for W500 and 1.153 s for W2300. At 4,096 bytes
they were 931.822 s and 27.539 s. These simulations have different framing
and channel assumptions. In particular, short transfers on the current
W2300 path are already fast. A production decision requires a common
real-time test with the same radio and turnaround.

The separate `native_test.py --burst` check compiles the project's C++ frame,
handshake and session code, passes each serialised frame through the new
Python modem and feeds the actual decoded bytes back into C++. All twelve
frames including five data and ACK pairs passed, with 200 payload bytes
reassembled. SNR cycled between −24, −8 and +25 dB. This checks transport
of native envelopes, with a separate cold connection per frame.

[Channel modelling](audio_channel.py) uses 12 kHz PCM16 centred at 1,500 Hz.
All SNRs are mean active signal power relative to noise in 2,500 Hz. The
synthetic HF model adds a fixed echo of amplitude 0.23 delayed by 1.5 ms,
0.36 Hz sinusoidal amplitude fading, random phase and ±3 Hz frequency offset.
It normalises each burst to equal RMS. In clean single-frame measurements,
99% energy bandwidth peaked near 449 Hz in the intermediate modes, below
438 Hz for narrow high-rate QAM and near 1,940 Hz for wide QAM. This
measurement does not establish spectral mask compliance.

Both peers work with buffered windows. Unknown start time within each
window is searched. Continuous scanning, competing senders on air, real
filters, AGC, full duplex audio switching, long-term clock tracking,
independent implementations and hardware are unverified. In particular,
a steady SNR and a fixed echo are much simpler than a real HF channel.
The synthetic transmitter [peak-limit sweep](headroom.csv) uses hard
clipping of the complex envelope followed by normalisation. At a 3 dB
peak limit the wide 256-QAM mode recovered 8/30 long blocks, compared with
30/30 on 64-QAM. This test isolates distortion and does not model a
specific amplifier.

## Adaptive recovery under distortion

The [initial retry policy](stress_link_a.csv) and [revised policy](stress_link.csv)
use the same 10 seeds per setting and the same ideal receive filters.
After repeated high-rate losses the latter delays the next speed increase.
For wide transfers it also tries 16-QAM on the third attempt and uses a
fresh ACK estimate to recover after a last-resort low-rate retry.

| Peak limit | 500 Hz at +25 dB, A → B bit/s | 2,300 Hz at +30 dB, A → B bit/s |
| --- | ---: | ---: |
| None | 2,001 → 2,001 | 7,581 → 7,581 |
| 4 dB | 1,919 → 1,919 | 7,314 → 7,314 |
| 3 dB | 1,129 → 1,264 | 5,003 → 5,003 |
| 2 dB | 1,025 → 1,143 | 2,191 → 2,945 |

The additional 600-byte tests use a 5 dB stronger return signal. The
−7 and −10 dB cases each needed one retry per transfer. The whole stress
suite completed 100/100 transfers with each policy. Channel generation
is per attempt, so the two policies can send different signals after a loss.

## Reproduction

Run in this directory on macOS with Python 3, NumPy and a C++17 compiler.
Seeds are fixed. Host processing times vary with machine load.

```sh
python3 -m unittest -v test_burst test_adaptive test_textcodec
python3 native_test.py
python3 native_test.py --burst
tmp=$(mktemp -d)
c++ -O3 -std=c++17 -I../.. native_speed.cpp \
  ../../lib/ft2link/FT2Link{Audio,Session,Frame,Handshake,Waveform,Physical}.cpp \
  -o "$tmp/speed" && "$tmp/speed" > native_speed.csv
python3 bench_burst.py --reference > burst_a.csv
python3 bench_burst.py > burst_b.csv
python3 bench_chat.py > chat.csv
python3 bench_filtered.py > filtered.csv
python3 bench_headroom.py > headroom.csv
python3 bench_stress_link.py --reference > stress_link_a.csv
python3 bench_stress_link.py > stress_link.csv
python3 swift.py > swift.csv
python3 mid.py > mid.csv
python3 fast_qam.py > fast_qam.csv
python3 fast_clock.py > fast_clock.csv
python3 wide.py > wide.csv
python3 textcodec.py > textcodec.csv
```
