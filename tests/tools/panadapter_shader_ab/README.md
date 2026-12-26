# Panadapter direct compute shader A/B

This standalone test runs the original and current shaders in the same Qt RHI device. The native backend is Metal on macOS, Direct3D 11 on Windows and Vulkan on Linux. Use the same Qt installation as Decodium, including its private GUI headers and Shader Tools.

Export the pre-change shader from Git and configure this directory with its absolute path. The current shader is taken from the working tree. For example, from the Decodium root on macOS or Linux:

```sh
mkdir -p build/panadapter-shader-ab
git show f2cc187fc:shaders/panadapter_fft_direct.comp > build/panadapter-shader-ab/baseline.comp
cmake -S tests/tools/panadapter_shader_ab -B build/panadapter-shader-ab \
  -DDECODIUM_BASELINE_SHADER="$PWD/build/panadapter-shader-ab/baseline.comp" \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build/panadapter-shader-ab --config Release
ctest --test-dir build/panadapter-shader-ab -C Release -V
```

On Windows use the same commands with the matching Qt toolchain in the terminal and pass the absolute baseline path from that shell. On Linux use a graphical session with Vulkan available. The program fails explicitly when the selected GPU backend cannot provide compute or R32F storage textures.

For a software run, launch the executable with `--software` from its CMake build directory. With a Visual Studio multi-config build the Windows command is `.\Release\panadapter_shader_ab.exe --software`. Add `--d3d12` on Windows to exercise Direct3D 12 using the same two shaders. The probe prints the actual renderer name and rejects the run if Qt selects a device other than a CPU renderer. Use that result for software correctness and treat its timings as specific to the software renderer.

The test compares GPU readback for silence, a tone, two tones mixed with noise, a short padded block and white noise. It checks frequency peak and dB parity at 2048, 1001, 257 and 65 bins, including incomplete workgroups. It also compares the spectrum, waterfall, peak and range textures after history wrap and a peak reset. The same peak bin and identical range metadata are required. The dB tolerance is 0.02 dB outside values where both versions are below −120 dB, and the test reports exact matches separately.

The timing block alternates warmed baseline and candidate runs with 144 frames per variant. It reports synchronous wall duration and native GPU frame timestamps where supported. Timing frames do not read back the output. These are measurements of the offscreen compute frame, including upload and command submission. The application render loop is measured separately.
