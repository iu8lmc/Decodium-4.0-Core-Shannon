# FT2-Link native modem performance, 21 December 2026

## What the reference means

The comparison uses the Net Rate columns on page 2 of the
[VARA HF Quick Guide 4.7](https://on5vl.org/wp-content/uploads/2023/03/VARA-4.7-quick-guide-1.pdf#page=2).
The chart itself is labelled VARA HF v4.3.0. Its highest entries are 1,543 bit/s
at 500 Hz (level 13), 7,050 at 2,300 Hz (level 16) and 8,489 at 2,750 Hz
(level 17). The [modem developer](https://varamodem.com/) also gives 8,489
for uncompressed Tactical transfers. Compression is disabled throughout.

The chart gives no corresponding SNR, packet size, channel model or timing
procedure. The rates below exceed some published maxima in simulation.
There was no head-to-head run of the two modems. FT2-Link has no 2,750 Hz
profile in this test. All SNRs below are FT2-Link test inputs relative to
noise in 2,500 Hz. An FT2-Link mode number does not denote a VARA speed level.

## Two application sessions paced in real time

On macOS arm64 with Qt 6.11.3, the test connects two FT2LinkQmlAdapter
instances in memory and sends 64,000 pseudo-random ASCII letters. The timer
runs from the user-level send request to confirmed delivery, including the
transfer opening, audio generation, channel checks, queues, worker threads,
switching waits and audio ACKs. It excludes the preceding station handshake.
Each 48 kHz waveform is sampled at 12 kHz, mixed with independent white
Gaussian noise and converted to signed 16-bit integers. The test delivers
chunks every 100 ms. It verifies a single copy of the exact text at the
receiver and Delivered at the sender. Each row is one run with seed 4321.

| Width | SNR | Data mode after opening | Rounds including opening | Elapsed | Confirmed bit/s |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 500 Hz | +25 dB | 13 | 9 | 253.215 s | 2,022 |
| 2,300 Hz | +30 dB | 15 | 5 | 65.417 s | 7,827 |
| 2,300 Hz | +36 dB | 16 | 5 | 56.083 s | 9,129 |

This is a paced PCM test. It excludes the external sound device, radio,
PTT delay, propagation and file packaging. A separate BlackHole 2ch test
sends the station handshake, a short message and its confirmations through
macOS audio. That test checks connectivity only.

## Paired modem tests with a simulated clock

[Individual runs and mode sequences](native_goodput.csv) contain 57 matched
pairs and 26 extra B trials. A is the local native port copied before this
optimisation, including uncommitted changes. B is the updated native modem.
The baseline is distinct from the older Python prototype in SPEED.md.
Use paired=1 for the following table. Goodput is the sum of confirmed payload
bits divided by total simulated seconds. Misses count attempts without a
matching acknowledgement, including the opening. All listed objects were
confirmed once and matched byte for byte.

| Hz | SNR | Bytes | Pairs | Misses A → B | A bit/s | B bit/s |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 500 | −24 | 200 | 10 | 15 → 11 | 3.44 | 3.60 |
| 500 | −8 | 200 | 10 | 0 → 0 | 62.56 | 62.56 |
| 500 | 0 | 200 | 10 | 2 → 0 | 108.95 | 124.74 |
| 500 | +25 | 64,000 | 5 | 20 → 0 | 994 | 2,017 |
| 2,300 | +24 | 64,000 | 1 | 2 → 0 | 1,196 | 6,266 |
| 2,300 | +30 | 64,000 | 5 | 24 → 0 | 1,127 | 7,777 |
| 2,300 | +36 | 64,000 | 5 | 21 → 0 | 1,223 | 9,087 |

The binary payload and capture offsets are seeded. Each direction has
12 kHz floating-point PCM, random capture alignment (0–959 samples) and
additive Gaussian noise calibrated on active audio. Each successful turn
counts the actual data and ACK durations, 120 ms guards on each side of each
waveform and 750 ms per direction for switching. A miss costs the guarded
data and the ACK timeout (3 s plus expected ACK duration). CPU processing
is outside this simulated clock. Capture offset is inside the allowance.
A and B use identical seeds but can take different sequences of attempts.
The test starts in mode 5, except where the CSV explicitly sets a recent
mode for an established link.

* With five further seeds at +36 dB, all ten wide transfers finished at
  9,087 bit/s. Raising the allowance to 860 ms per direction (1.1 s with
  both guards) yielded 2,001, 7,649 and 8,913 bit/s in the three strong
  cases respectively, five transfers each.
* With +24 dB on data and +36 dB on ACKs, all five transfers completed
  after six misses in total. The aggregate rate fell to 5,784 bit/s.
  One transfer needed two reductions, from mode 16 to 15 and then 14.
* At −24 dB, 200 bytes still took 444.74 s on average. At +30 dB, a
  single 200-byte transfer starting in mode 5 reached 189 bit/s. Long
  transfer rates do not describe the first chat message or a sensitivity
  threshold. No SNR advantage over another modem can be inferred.

## Changes and independent checks

* Fractional timing refinement after ACK acceptance corrected a large
  underestimate of strong signals. In 120 probes at +30 dB the mean
  estimate changed from +16.67 to +30.29 dB. The count reaching +27 dB
  changed from 12 to 120. In a separate 600-scan detector comparison
  the decisions, timing, frequency and scores all matched, with 107/120
  positives detected and 0/480 false confirmations. Mean elapsed time
  fell from 51.36 to 5.99 ms per scan.
* A negotiated 1,800 baud 1024-QAM profile is available to two capable
  wide endpoints after a strong ACK (at least +34 dB). Earlier peers stay
  at or below mode 15. A two-session test dropped an ACK after mode 16,
  confirmed the retransmission in mode 15 and checked for duplicate text.
  The independent rate policy test covered 60,000 decisions.
* The sender minimises padding in the last group and chooses the opening
  according to the available block sizes. The receiver checks retransmitted
  overlap and delivers newly completed messages even after a repeated prefix.
* The streaming receiver now searches the two bandwidths on separate
  schedules. In the 32 short weak cases, mean delay after the waveform fell
  from 1,922 to 185 ms. The full weak stream set recovered 64/76 → 66/76
  packets, with zero spurious messages in 24 noise windows. CPU time for
  962.5 s of those streams fell from 71.31 to 10.65 s on this Mac.
* On 960-byte mode 11 packets at +25 dB with random offsets up to ±3 Hz,
  73/100 → 100/100 were recovered. Adding a linear frequency change of
  +0.2 or −0.4 Hz across the packet yielded 0/100 → 100/100 in each case.
* A sliding two-tone calculation filters impossible sample phases before
  retrying the control decoder at frequency offsets. The first centred
  scan is unchanged. Across 157 cases the frame, timing and quality fields
  matched. One 20 s QAM and noise window took 457 → 72 ms to scan and
  noise alone took 454 → 74 ms. These are isolated scan times.
* In 32 digital audio bursts per profile at 48 kHz, the mean bandwidth
  containing 99% of power was 428 Hz for mode 13 and 1,929 Hz for mode 16
  (maximum 1,946 Hz). This is measured before the transmitter. It cannot
  establish occupied RF bandwidth or adjacent-channel behaviour on air.

## Reproduction

Build the [native tests](PORT_TESTS.md) first. Run these from the project root.
The paced cases take roughly 4 minutes, 65 seconds and 56 seconds respectively.

```sh
lab=tools/ft2link_weak_lab
core=build/libft2link_core.a
adapter=./build/tests/test_ft2link_qml_adapter
DECODIUM_FT2LINK_PACED_SNR=25 DECODIUM_FT2LINK_PACED_NARROW=1 "$adapter" adaptivePacedGoodput
DECODIUM_FT2LINK_PACED_SNR=30 "$adapter" adaptivePacedGoodput
DECODIUM_FT2LINK_PACED_SNR=36 "$adapter" adaptivePacedGoodput
c++ -O3 -std=c++17 -I. "$lab/burst_goodput.cpp" "$core" -o /tmp/burst-goodput
/tmp/burst-goodput 2300 36 64000 5 4321 750
/tmp/burst-goodput 2300 24 64000 5 4321 750 36
/tmp/burst-goodput 500 -24 200 5 4321 750
c++ -O3 -std=c++17 -I. "$lab/burst_bandwidth.cpp" "$core" $(pkg-config --cflags --libs fftw3) -o /tmp/burst-bandwidth
/tmp/burst-bandwidth 32 48000
c++ -O3 -std=c++17 -I. "$lab/adaptive_rate_driver.cpp" "$core" -o /tmp/ft2-rate
python3 "$lab/adaptive_rate_port_test.py" /tmp/ft2-rate
c++ -O3 -std=c++17 -I. "$lab/narrow_waveform_ab.cpp" "$core" -o /tmp/ft2-control
/tmp/ft2-control --phases
/tmp/ft2-control --training
./build/tests/test_ft2link_high_stream_regression 100
```

For A, compile burst_goodput.cpp with -DFT2LINK_TEST_BASELINE against
the saved pre-change library and headers. A requires that local snapshot.
The CSV retains both sets of results. To reproduce a B row, pass the
width, SNR, size, recent mode, seed, switching delay in **milliseconds**
and ACK SNR. The random noise sequence may differ across C++ libraries.
