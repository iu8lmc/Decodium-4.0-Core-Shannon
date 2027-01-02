# RADE stream probe

This is a separate, offline RADE integration lab. It is deliberately outside
Decodium's normal application target: running it cannot start CAT, key PTT, or
alter FT decoding. It exercises the public RADE C API with mono or stereo
16-bit PCM WAV files, resamples the input to 8 kHz with a windowed-sinc filter,
and writes the decoded 16 kHz speech plus the raw float feature frames.

The probe uses a local checkout of the upstream RADE C library, so the exact
dependency revision and its licences remain visible and auditable. For the
initial study, the verified checkout was `9d7a950dd6139d3a054a57a98aa19fae52471f6c`.

```bash
cmake -S tools/rade_stream_probe -B /tmp/decodium-rade-lab \
  -DRADE_C_SOURCE_DIR=/path/to/rade_c
cmake --build /tmp/decodium-rade-lab --parallel 8 \
  --target decodium_rade_stream_probe
/tmp/decodium-rade-lab/decodium_rade_stream_probe \
  input-8k-mono.wav decoded-speech.wav received-features.f32
```

Input must be signed 16-bit PCM, mono or stereo, from 8 to 192 kHz. Stereo is
averaged to mono. `--v2` selects the V2 receiver; V1 is the default.

For a decoder comparison, build the library's `rade_rx_wav` target from the
same checkout and request its feature dump. With an 8 kHz mono source, compare
the feature frame count and float data with this probe; compare decoded speech
after the initial vocoder warm-up frames, since the public speech wrapper
primes from silence while the reference WAV utility warms FARGAN from its
first five decoded frames. For 12/48 kHz radio captures, the probe's resampler
is part of the experimental path and must be measured against the original
audio before using results as a reception-quality claim.

## Local comparison

Using the same pinned library revision, the probe's V1 feature output matched
`rade_rx_wav` byte-for-byte on a 326.08-second, 8 kHz mono recording:
2,718 modem calls and 31,392 valid speech-feature frames. A V2 synthetic
loopback, made by re-modulating decoded speech as V2 and receiving it with both
paths, also matched byte-for-byte: 31,336 valid feature frames. These are
decoder/API consistency checks, not a radio reception or intelligibility test.
The V2 zero-output result on the original V1 capture is expected for a
V1-formatted waveform and is not evidence that V2 fails on V2 signals.

No source from this dependency is copied into Decodium. The RADE library uses
its own BSD-2-Clause terms and builds its private Opus copy from the pinned
Xiph release; consult the upstream licence files when distributing the lab.
