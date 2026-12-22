# FreeDV RADE in Decodium

FreeDV RADE is built into every Decodium application from the pinned RADE C
source revision `v2.0.0` and statically linked with the application. No
separate RADE library needs to be installed or copied beside Decodium. CMake
downloads the pinned source and the Opus source archive on first configure;
both downloads are versioned, and the Opus archive is SHA-256 checked.

Build Decodium normally:

```bash
cmake -S . -B build
cmake --build build --parallel "$(sysctl -n hw.ncpu)" --target decodium_qml
```

For offline development, CMake's `FETCHCONTENT_SOURCE_DIR_DECODIUM_RADE_C`
cache override can point to an existing checkout at the pinned revision.

Open the SSB window, select V1 or V2, then start RX. The receiver takes the
application's mono 12 kHz SSB audio through a queued worker, resamples it to
the modem's 8 kHz input, and optionally plays decoded speech through the
default output device. RX stops when the SSB window closes or Decodium leaves
SSB.

TX is manual, hold-to-talk only. It reads the microphone selected by the SSB
window, uses Decodium's existing SSB CAT/PTT and audio output route, and sends
RADE's end-of-over frame when the button is released. It does not participate
in FT slot scheduling or start an automatic transmission. The usual radio CAT,
USB/LSB data-audio, microphone and output-device prerequisites still apply.

The CTest `test_freedv_rade_live` generates deterministic V1 and V2 modem
loopbacks and feeds them into the same streaming receiver with 12 kHz chunks.
It verifies synchronisation and decoded speech feature frames. This validates
the software RX path; it does not validate over-the-air reception, intelligible
speech in noisy conditions, or physical-radio TX. Decodium's binary packages
include the statically linked RADE and Opus code, and the required notices are
included in `THIRD_PARTY_NOTICES.md`.
