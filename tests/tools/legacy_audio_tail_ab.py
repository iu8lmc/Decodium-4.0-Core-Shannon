#!/usr/bin/env python3
"""Replay FT8 slots through Detector -> symspec -> decodium-rx on two builds.

Requires Unix Makefiles builds with decodium_qml and decodium_rx_terminal.
Example: python3 tests/tools/legacy_audio_tail_ab.py --baseline-build ../base/build \
             --build build /path/to/slots/*.wav
"""
import argparse
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile
import wave

WINDOW = 50 * 3456 * 2


def run(command, cwd, **kwargs):
    p = subprocess.run(command, cwd=cwd, text=True, capture_output=True, **kwargs)
    if p.returncode:
        raise SystemExit(f"{command[0]} exited {p.returncode}\n{p.stderr[-2500:]}")
    return p


def compile_probe(build, work, tracked):
    cache = (build / "CMakeCache.txt").read_text().splitlines()
    root = Path(next(x.split("=", 1)[1] for x in cache if x.startswith("CMAKE_HOME_DIRECTORY:")))
    targets = build / "CMakeFiles"
    flags = (targets / "decodium_qml.dir/flags.make").read_text().splitlines()
    opts = [arg for line in flags if line.startswith(("CXX_DEFINES =", "CXX_INCLUDES =", "CXX_FLAGS ="))
            for arg in shlex.split(line.split("=", 1)[1])]
    if tracked:
        opts.append("-DTRACKED_AUDIO_TAIL")
    # Reuse the checkout's exact compile and link options without modifying either build.
    link = shlex.split((targets / "decodium_rx_terminal.dir/link.txt").read_text())
    link = [arg for arg in link if not arg.endswith(".o")]
    link[link.index("-o") + 1] = str(work / "probe")
    for source in (Path(__file__).resolve().with_suffix(".cpp"), root / "Detector/Detector.cpp",
                   root / "Detector/Fil4Filter.cpp", root / "Audio/AudioDevice.cpp"):
        obj = str(work / (source.name + ".o"))
        run([link[0], *opts, "-include", "wsjtx_config.h", "-c", source, "-o", obj], build)
        link.insert(link.index("-o"), obj)
    run(link, build)


def replay(build, work, factor, pcm, paths):
    case = work / str(factor)
    case.mkdir()
    probe = run([work / "probe", pcm, "windows", str(factor)], case)
    windows = (case / "windows").read_bytes()
    if len(windows) != len(paths) * WINDOW:
        raise SystemExit("Incorrect number of FT8 snapshots")
    for i, path in enumerate(paths):
        data = windows[i * WINDOW:(i + 1) * WINDOW]
        if factor == 1:
            with wave.open(str(path)) as original:
                if data != original.readframes(WINDOW // 2):
                    raise SystemExit(f"Direct audio differs from {path}")
        with wave.open(str(case / path.name), "wb") as out:
            out.setparams((1, 2, 12000, 0, "NONE", ""))
            out.writeframes(data)
    p = run([build / "decodium-rx", "-m", "ft8", "--depth", "3", "--ft8-max-ms", "4500",
             "--verbose", "--no-color", "--log", "ALL.TXT", "--wav", *(p.name for p in paths)],
            case, env=dict(os.environ, DECODIUM_DECODEMETRIC_VERBOSE="1"))
    times = re.findall(r"\[DECODEMETRIC\] mode=FT8 .*?total_ms=(\d+) .*?max_ms=4500\b", p.stderr)
    rows = (case / "ALL.TXT").read_bytes()
    if len(times) != len(paths) or not rows:
        raise SystemExit(f"Missing FT8 metrics or empty log\n{p.stderr[-1250:]}")
    if any(int(value) > 4500 for value in times):
        raise SystemExit(f"FT8 budget exceeded in {work.name} {factor}x: {times}")
    digest = probe.stdout.strip().splitlines()[-1]
    print(f"{work.name} {factor}x {digest} rows={len(rows.splitlines())} total_ms={','.join(times)}",
          flush=True)
    return digest, windows, rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline-build", type=Path, required=True)
    parser.add_argument("--build", type=Path, default=Path("build"))
    parser.add_argument("wav", type=Path, nargs="+")
    args = parser.parse_args()
    if len({p.name for p in args.wav}) != len(args.wav) or len(args.wav) < 2:
        parser.error("Pass at least two 15-second WAVs with distinct filenames")
    with tempfile.TemporaryDirectory(prefix="detector-ab-") as directory:
        temp = Path(directory)
        pcm = temp / "input"
        with pcm.open("wb") as f:
            for path in args.wav:
                with wave.open(str(path)) as w:
                    if w.getparams()[:4] != (1, 2, 12000, 180000):
                        parser.error(f"{path} must be 15 s, 12 kHz, mono, signed 16-bit")
                    f.write(w.readframes(w.getnframes()))
        builds = [(args.baseline_build.resolve(), temp / "A"), (args.build.resolve(), temp / "B")]
        for build, work in builds:
            work.mkdir()
            compile_probe(build, work, work.name == "B")
        for factor in (1, 4):
            a, b = [replay(build, work, factor, pcm, args.wav) for build, work in builds]
            for name, old, new in zip(("spectrum/buffer hash", "PCM", "decode log"), a, b):
                if old != new:
                    raise SystemExit(f"{factor}x: different {name}")
        print("PASS: matching detector hashes, PCM windows and full FT8 logs")


if __name__ == "__main__":
    main()
