# Panadapter and waterfall A/B

Build the reference and candidate with the same Qt version, compiler, optimisation flags and screen scale. For this change the reference is `f2cc187fc`. Keep both build trees available. Use a graphical session, close other instances of Decodium and leave the test window visible.

Run the same arguments against both build-tree executables, changing only the binary and result directory. Use `--reference` on B to compare its captures against A.

```sh
python3 tests/tools/panadapter_render_lab.py --binary /path/to/A/decodium \
  --graphics software --capture --wrap --output /path/to/results/A-software
python3 tests/tools/panadapter_render_lab.py --binary /path/to/B/decodium \
  --graphics software --capture --wrap --output /path/to/results/B-software \
  --reference /path/to/results/A-software/result.json
```

For Metal use `--graphics metal` and for Vulkan use `--graphics vulkan`. Repeat the pair with `--colored` to check the coloured texture fallback and with `--input pcm` to pass the same synthetic PCM blocks through the direct GPU FFT. The default spectrum input exercises the renderer with a deterministic spectrum and bypasses FFT. A PCM run fails unless the GPU FFT is active. The lab disables manual input to the panadapter. Each capture records the viewport size, zoom and pan alongside the image checksum.

Remove `--capture`, `--wrap` and `--reference` for the timed run. Run in A–B–B–A order using fresh result directories. Compare matching backends only. Use `--graphics software --offscreen` in both runs if the desktop cannot keep the test window exposed and Qt's offscreen platform plugin is installed. `result.json` includes the render cadence, paint cost and upload counters from the diagnostic log, plus process CPU time and peak resident memory. On Windows it records the graphics worker's lifetime CPU time and the highest peak working set sampled before exit. The upload counters count queued rows and full texture uploads. Use the [standalone shader probe](panadapter_shader_ab/README.md) to time the GPU compute frame. Keep the GPU device name with the results, since a software driver can expose the same graphics API.

## Windows

Use a portable A/B pair with the matching Qt runtime, platform and SQLite plugins, and QML imports available to each executable. If running a build-tree `decodium.exe`, use the matching toolchain shell and put its DLL directories on `PATH`. Use `python` if `python3` is unavailable. The lab uses an isolated settings directory and a separate `TEMP` and `TMP` for the graphics worker's recovery markers. Use a visible desktop on the same display with the same power mode and scaling for both versions.

| Graphics option | Input | Path exercised |
| --- | --- | --- |
| `d3d12`, `d3d11` | `pcm` | Direct GPU FFT and waterfall on the selected hardware adapter |
| `d3d12`, `d3d11` with `--colored` | `spectrum` | Coloured texture upload |
| `warp`, `software` | `spectrum` | Direct3D 11 WARP and Qt Software recovery rendering |
| `warp` with `--colored` | `spectrum` | Coloured texture upload on WARP |

Run the following from the root of the `decodium-panadapter-windows-ab` artifact to compare the default Windows hardware renderer. The artifact includes both executables in one portable directory, with SHA-256 checksums in `SHA256SUMS` and both source revisions in `source-revisions.txt`.

```powershell
python tests/tools/panadapter_render_lab.py --binary app/decodium-baseline.exe `
  --graphics d3d12 --input pcm --capture --wrap --output results/A-d3d12-pcm
python tests/tools/panadapter_render_lab.py --binary app/decodium.exe `
  --graphics d3d12 --input pcm --capture --wrap --output results/B-d3d12-pcm `
  --reference results/A-d3d12-pcm/result.json
```

The lab checks the actual Qt graphics API and records the selected Direct3D adapter name, vendor, device and software status. An explicit `d3d11` or `d3d12` run requires a hardware adapter. `warp` requires Microsoft's render-only software adapter. Windows safe graphics disables the application's GPU FFT in both `warp` and `software`. The standalone shader probe can exercise compute on WARP independently. The artifact includes `shaders/panadapter_fft_direct.baseline.comp` for the probe's `DECODIUM_BASELINE_SHADER` CMake option.

For full receive on macOS, `profile_rx_runtime.py --rx-backend legacy --graphics native` injects the FT8 WAV via BlackHole, checks the expected decode and records the actual graphics path. Run both binaries with their production QML directories in place. Add `--graphics software --visual-fft cpu` for a separate pair on the fallback. The render lab provides no audio to the radio and the receive lab routes audio only through the BlackHole devices.

## macOS: simulated waterfall shader failure

After building `decodium_qml` with CMake Makefiles, run:

```sh
python3 tests/tools/panadapter_fallback_mac_ab.py
```

The script compares the original 1.0.1035 source with the current source, linking both against the current build's other objects. It injects a shader-failure trigger only into temporary source files and disables keychain access only in the temporary executables. It checks that the trigger actually fires and compares five screenshots with the input stopped after eight frames and with 34 frames. The 1,024-pixel viewport matches the 1,024 spectrum bins. The test needs Metal and a graphical macOS session; it does not transmit or test other graphics drivers. Use `--baseline <git-ref>` or `--build <directory>` when appropriate.
