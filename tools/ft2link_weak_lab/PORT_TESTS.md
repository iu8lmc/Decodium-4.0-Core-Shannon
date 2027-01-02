# FT2-Link modem verification on macOS

See [native goodput measurements](NATIVE_GOODPUT.md) for the sender,
acknowledgement and real-time two-session benchmarks.

From the repository root, configure the usual Decodium build and run:

```sh
cmake --build build --parallel 3 --target decodium_qml test_ft2link test_ft2link_qml_adapter
cmake --build build --parallel 3 --target test_ft2link_burst_qam test_ft2link_ack_timing test_ft2link_high_stream_regression test_ft2link_weak_stream_latency
ctest --test-dir build --output-on-failure -R '^test_ft2link_(burst_qam|ack_timing|high_stream_regression|weak_stream_latency)$'
cmake --build build --parallel 3 --target test_ft2link_burst_open_retry test_ft2link_ack_audio_bandwidth test_ft2link_burst_outbound test_ft2link_burst_negotiation test_ft2link_weak_stream_acquisition test_ft2link_weak_audio_stream test_ft2link_weak_stream_inbox test_ft2link_fast_stream_acquisition test_ft2link_high_audio_stream test_ft2link_high_group_stream test_ft2link_burst_tx_pcm
./build/tests/test_ft2link
./build/tests/test_ft2link_qml_adapter
ctest --test-dir build --output-on-failure -R '^test_ft2link_(burst_open_retry|ack_audio_bandwidth|burst_outbound|burst_negotiation|weak_stream_acquisition|weak_audio_stream|weak_stream_inbox|fast_stream_acquisition|high_audio_stream|high_group_stream|burst_tx_pcm)$'
python3 tests/tools/bridge_ft2link_outcome_ab.py
python3 tests/tools/bridge_directaudiotx_ab.py
python3 tests/tools/bridge_satellitehd_ab.py
```

The adapter suite skips its paced and virtual-device cases unless explicitly enabled. On a Mac with BlackHole 2ch installed, no other audio flowing through it, and microphone access granted, run:

```sh
DECODIUM_FT2LINK_VIRTUAL_AUDIO_TEST=1 ./build/tests/test_ft2link_qml_adapter adaptiveTwoSessionVirtualDevice
```

That case sends the handshake, data and acknowledgements through the operating system's virtual audio device. It is not an RF or third-party interoperability test. The tests with simulated additive white noise use a defined noise bandwidth; their results do not establish an on-air sensitivity limit. The earlier decoder path is exercised by tests which negotiate with a simulated peer that does not advertise the new capability.
