#!/usr/bin/env python3
"""Replay deterministic spectra or PCM through a real Decodium PanadapterItem."""

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import secrets
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import wave

ROOT = Path(__file__).resolve().parents[2]
FIXTURE = ROOT / "tests/bridge_refactor_fixtures/ft8-k1abc-1500.wav"
# Values of QSGRendererInterface::GraphicsApi reported by GraphicsInfo.api.
GRAPHICS_API = {"software": 1, "opengl": 3, "d3d11": 4, "vulkan": 5, "metal": 6,
                "d3d12": 8, "warp": 4}


def windows_adapter(log, graphics, api):
    if api not in (GRAPHICS_API["d3d11"], GRAPHICS_API["d3d12"]):
        return None
    adapters = set(re.findall(
        r"^Adapter (\d+): '(.*)' \(vendor (0x[0-9a-f]+) device (0x[0-9a-f]+) "
        r"flags (0x[0-9a-f]+)\)\n\s*using this adapter$", log, re.MULTILINE | re.IGNORECASE))
    if len(adapters) != 1:
        raise RuntimeError("Cannot verify a single active Direct3D adapter. See stdout.log")
    index, name, vendor, device, flags = adapters.pop()
    is_software = bool(int(flags, 16) & 0x2)  # DXGI_ADAPTER_FLAG_SOFTWARE
    basic_render_driver = (int(vendor, 16), int(device, 16)) == (0x1414, 0x008C)
    if graphics == "warp" and (not is_software or not basic_render_driver
                               or "using D3D11 WARP software rasterizer" not in log):
        raise RuntimeError("Direct3D did not select the Microsoft WARP adapter. See stdout.log")
    if graphics in ("d3d11", "d3d12") and (is_software or basic_render_driver):
        raise RuntimeError("Direct3D used a software adapter instead of hardware. See stdout.log")
    return {"index": int(index), "name": name, "vendorId": vendor, "deviceId": device,
            "software": is_software}


def run_windows(command, work, env, log, timeout):
    import ctypes
    from ctypes import wintypes

    class ProcessMemoryCounters(ctypes.Structure):
        _fields_ = [("cb", wintypes.DWORD), ("PageFaultCount", wintypes.DWORD)] + [
            (name, ctypes.c_size_t) for name in (
                "PeakWorkingSetSize", "WorkingSetSize", "QuotaPeakPagedPoolUsage",
                "QuotaPagedPoolUsage", "QuotaPeakNonPagedPoolUsage", "QuotaNonPagedPoolUsage",
                "PagefileUsage", "PeakPagefileUsage")]

    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.OpenProcess.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.CloseHandle.argtypes = (wintypes.HANDLE,)
    kernel.CloseHandle.restype = wintypes.BOOL
    kernel.GetProcessTimes.argtypes = (wintypes.HANDLE,) + (ctypes.POINTER(wintypes.FILETIME),) * 4
    kernel.GetProcessTimes.restype = wintypes.BOOL
    kernel.K32GetProcessMemoryInfo.argtypes = (wintypes.HANDLE,
                                               ctypes.POINTER(ProcessMemoryCounters), wintypes.DWORD)
    kernel.K32GetProcessMemoryInfo.restype = wintypes.BOOL

    deadline = time.monotonic() + timeout
    with subprocess.Popen(command, cwd=work, env=env, stdout=log, stderr=subprocess.STDOUT) as child:
        handle = None
        try:
            handle = kernel.OpenProcess(0x1000, False, child.pid)  # PROCESS_QUERY_LIMITED_INFORMATION
            if not handle:
                raise ctypes.WinError(ctypes.get_last_error())
            memory = ProcessMemoryCounters(cb=ctypes.sizeof(ProcessMemoryCounters))
            peak_rss = 0
            while child.poll() is None:
                if kernel.K32GetProcessMemoryInfo(handle, ctypes.byref(memory), memory.cb):
                    peak_rss = max(peak_rss, memory.PeakWorkingSetSize)
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise subprocess.TimeoutExpired(command, timeout)
                try:
                    child.wait(timeout=min(remaining, 0.25))
                except subprocess.TimeoutExpired:
                    pass
            if child.returncode:
                return child.returncode, {}
            creation, exit_time, system, user = (wintypes.FILETIME() for _ in range(4))
            if not kernel.GetProcessTimes(handle, ctypes.byref(creation), ctypes.byref(exit_time),
                                          ctypes.byref(system), ctypes.byref(user)):
                raise ctypes.WinError(ctypes.get_last_error())
            if not peak_rss:
                raise RuntimeError("No working-set sample was recorded for Decodium")
            cpu_ticks = sum((value.dwHighDateTime << 32) + value.dwLowDateTime
                            for value in (system, user))
            return child.returncode, {"cpu_seconds": cpu_ticks / 10_000_000,
                                      "peak_rss_bytes": peak_rss}
        finally:
            if child.poll() is None:
                child.kill()
            if handle:
                kernel.CloseHandle(handle)


def stimulus(pcm):
    if not pcm:
        return [
            [round(-115 + 3 * math.sin(bin_index * 0.21 + phase)
                   + 68 * math.exp(-((bin_index - 470 - phase) / 8) ** 2)
                   + 50 * math.exp(-((bin_index - 741 + phase * 2) / 14) ** 2), 3)
             for bin_index in range(1024)]
            for phase in range(12)
        ]
    with wave.open(str(FIXTURE), "rb") as wav:
        if (wav.getframerate(), wav.getnchannels(), wav.getsampwidth()) != (12000, 1, 2):
            raise RuntimeError("The PCM fixture must be mono 16-bit audio at 12 kHz")
        samples = [v / 32768 for v, in struct.iter_unpack("<h", wav.readframes(wav.getnframes()))]
    return [samples[start:start + 4096] for start in range(24000, 24000 + 12 * 1680, 1680)]


def stage(binary, work):
    """Keep the original application and its QML tree out of the lab."""
    app = work / binary.name
    shutil.copy2(binary, app)
    if os.name == "nt":
        for dll in binary.parent.glob("*.dll"):
            shutil.copy2(dll, work / dll.name)
        config = binary.parent / "qt.conf"
        if config.is_file():
            shutil.copy2(config, work / config.name)
        for name in ("plugins", "platforms", "imageformats", "multimedia", "sqldrivers", "styles", "tls"):
            source = binary.parent / name
            if source.is_dir():
                shutil.copytree(source, work / name)
        # Windows build output may bundle Qt imports next to the executable.
        original_qml = binary.parent / "qml"
        if original_qml.is_dir():
            shutil.copytree(original_qml, work / "qml",
                            ignore=shutil.ignore_patterns("decodium"))
    qml = work / "qml" / "decodium"
    qml.mkdir(parents=True, exist_ok=True)
    shutil.copy2(Path(__file__).with_suffix(".qml"), qml / "BootLoader.qml")
    return app, qml


def diagnostic_segment(path, rig):
    log = "".join(candidate.read_text(encoding="utf-8", errors="replace")
                  for candidate in [*(path.with_suffix(f".{n}.log") for n in (3, 2, 1)), path]
                  if candidate.is_file())
    marker = f"Application identity: Decodium - {rig} - test"
    begin = log.rfind(marker)
    if begin < 0:
        return ""
    end = log.find("Application identity:", begin + len(marker))
    return log[begin:end if end >= 0 else len(log)]


def run(args):
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    is_pcm = args.input == "pcm"
    frames = stimulus(is_pcm)
    with tempfile.TemporaryDirectory(prefix="decodium-render-") as directory:
        work = Path(directory)
        app, qml = stage(args.binary.resolve(strict=True), work)
        qml.joinpath("Stimulus.js").write_text(
            ".pragma library\n"
            f"var frames = {json.dumps(frames, separators=(',', ':'))}\n"
            f"var pcm = {json.dumps(is_pcm)}\n"
            f"var capture = {json.dumps(args.capture)}\n"
            f"var wrap = {json.dumps(args.wrap)}\n"
            f"var output = {json.dumps(output.as_posix())}\n"
            f"var durationMs = {args.seconds * 1000}\n",
            encoding="utf-8",
        )
        excluded = ("DECODIUM_", "QT_QUICK_", "QSG_")
        if os.name == "nt":
            excluded += ("QT_", "QML_")
        env = {k: v for k, v in os.environ.items() if not k.startswith(excluded)}
        env.update(DECODIUM_LAB_SETTINGS_DIR=str(work / "settings"),
                   DECODIUM_DISABLE_QML_CACHE="1",
                   DECODIUM_FORCE_STANDALONE_UDP="1",
                   QSG_INFO="1",
                   XDG_CONFIG_HOME=str(work / "config"),
                   XDG_CACHE_HOME=str(work / "cache"),
                   XDG_DATA_HOME=str(work / "data"))
        if args.graphics == "software":
            env["DECODIUM_SAFE_GRAPHICS"] = "1"
            env["QT_QUICK_BACKEND"] = "software"
        if args.offscreen:
            env["QT_QPA_PLATFORM"] = "offscreen"
        if args.graphics == "warp":
            env["DECODIUM_GRAPHICS_BACKEND"] = "warp"
        if args.graphics in ("vulkan", "opengl", "d3d11", "d3d12", "metal"):
            env["DECODIUM_GRAPHICS_BACKEND"] = args.graphics
            env["QSG_RHI_BACKEND"] = args.graphics
        if args.graphics == "opengl" and is_pcm:
            env["DECODIUM_ENABLE_EXPERIMENTAL_OPENGL_GPU_PANADAPTER_FFT"] = "1"
        if args.colored:
            env["DECODIUM_DISABLE_WATERFALL_SHADER"] = "1"
        if args.input == "spectrum":
            env["DECODIUM_DISABLE_GPU_PANADAPTER_FFT"] = "1"
        rig = "RenderLab" + secrets.token_hex(6)
        command = [str(app), "--test-mode", "--rig-name", rig, "--lab-no-cat",
                   "--lab-no-monitor", "--lab-quit-ms", str((args.seconds + 25) * 1000)]
        if os.name == "nt":
            private_temp = work / "temp"
            private_temp.mkdir()
            env.update(TEMP=str(private_temp), TMP=str(private_temp))
            command.append("--decodium-graphics-worker")
        if sys.platform == "darwin":
            from measure_runtime_baseline import LAB_SANDBOX_POLICY
            command = ["sandbox-exec", "-p", LAB_SANDBOX_POLICY, *command]
        owned = [Path.home() / ".qttest/Library" / location / "IU8LMC" / f"Decodium - {rig} - test"
                 for location in ("Application Support", "Caches")]
        try:
            if os.name == "posix":
                import resource
                before = resource.getrusage(resource.RUSAGE_CHILDREN)
            started = time.monotonic()
            process = {}
            with output.joinpath("stdout.log").open("w", encoding="utf-8") as log:
                timeout = args.seconds + 45
                if os.name == "nt":
                    returncode, process = run_windows(command, work, env, log, timeout)
                else:
                    returncode = subprocess.run(command, cwd=work, env=env, stdout=log,
                                                stderr=subprocess.STDOUT, timeout=timeout).returncode
            elapsed = time.monotonic() - started
            if os.name == "posix":
                after = resource.getrusage(resource.RUSAGE_CHILDREN)
                process["cpu_seconds"] = (after.ru_utime - before.ru_utime
                                          + after.ru_stime - before.ru_stime)
                process["peak_rss_bytes"] = after.ru_maxrss * (1 if sys.platform == "darwin" else 1024)
            log = output.joinpath("stdout.log").read_text(encoding="utf-8", errors="replace")
            summaries = re.findall(r"\[VISUAL-LAB\] (\{.*\})", log)
            if returncode or len(summaries) != 1 or "[VISUAL-LAB-ERROR]" in log:
                raise RuntimeError(f"Render test failed. See {output / 'stdout.log'}")
            result = json.loads(summaries[0])
            diagnostic = diagnostic_segment(Path(result.pop("diagnosticPath")), rig)
        finally:
            if sys.platform == "darwin":
                for path in owned:
                    if path.is_dir():
                        shutil.rmtree(path)
    output.joinpath("diagnostic.log").write_text(diagnostic, encoding="utf-8")
    metrics = [line for line in diagnostic.splitlines() if "[PANMETRIC]" in line]
    if not args.capture and args.seconds >= 65 and not any("[PANMETRIC] paint " in m for m in metrics):
        raise RuntimeError(f"No paint metrics recorded. Keep the test window exposed. See {output / 'diagnostic.log'}")
    pngs = {path.stem: hashlib.sha256(path.read_bytes()).hexdigest()
            for path in sorted(output.glob("*.png"))}
    sizes = {path.stem: struct.unpack(">2I", path.read_bytes()[16:24])
             for path in sorted(output.glob("*.png"))}
    expected_snapshots = 7 if args.wrap else 5
    expected_frames = 153 if args.wrap else 34
    if ("[LAB] CAT auto-connect disabled" not in log
            or result["cat"] or result["tx"] or result["monitoring"]
            or args.graphics != "native" and result["graphicsApi"] != GRAPHICS_API[args.graphics]
            or os.name == "nt" and "[LAB] Early storage isolation active" not in log
            or is_pcm and (result["rejectedPcmFrames"] > 0
                           or "visual FFT GPU direct texture path active" not in log)
            or result["inputFrames"] < 20
            or args.capture and (result["checkpoints"] != expected_snapshots
                                 or len(pngs) != expected_snapshots
                                 or sizes.get("received") == sizes.get("resize")
                                 or result["inputFrames"] != expected_frames)):
        raise RuntimeError(f"Incomplete or unsafe experiment: {result}")
    if os.name == "nt":
        result["windowsAdapter"] = windows_adapter(log, args.graphics, result["graphicsApi"])
    result.update(input=args.input, graphics=args.graphics, colored=args.colored,
                  wrap=args.wrap, offscreen=args.offscreen,
                  elapsedSeconds=elapsed, process=process,
                  binarySha256=hashlib.sha256(args.binary.read_bytes()).hexdigest(),
                  images=pngs, imageSizes=sizes, metrics=metrics,
                  backendEvidence=[line for line in log.splitlines()
                                   if "Panadapter waterfall" in line
                                   or "Panadapter visual FFT" in line
                                   or "graphics API (event loop start)" in line])
    output.joinpath("result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({key: value for key, value in result.items() if key != "metrics"}))
    if args.reference:
        reference = json.loads(args.reference.read_text(encoding="utf-8"))
        keys = ("input", "graphics", "graphicsApi", "colored", "wrap", "offscreen",
                "inputFrames", "captureViews")
        if os.name == "nt":
            keys += ("windowsAdapter",)
        if any(result[key] != reference[key] for key in keys):
            raise RuntimeError("The reference used a different renderer, workload or frame count")
        if pngs != reference["images"]:
            changed = sorted(name for name in pngs.keys() | reference["images"].keys()
                             if pngs.get(name) != reference["images"].get(name))
            raise RuntimeError(f"Screenshots differ from the reference: {', '.join(changed)}")
        print(f"A/B: {len(pngs)} identical screenshots", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--input", choices=("spectrum", "pcm"), default="spectrum")
    parser.add_argument("--graphics", choices=("native", *GRAPHICS_API),
                        default="native")
    parser.add_argument("--colored", action="store_true")
    parser.add_argument("--offscreen", action="store_true", help="Run the software renderer without a desktop window")
    parser.add_argument("--capture", action="store_true")
    parser.add_argument("--wrap", action="store_true", help="Capture after the history has wrapped")
    parser.add_argument("--reference", type=Path, help="Compare captures to a previous result.json")
    parser.add_argument("--seconds", type=int, default=66)
    args = parser.parse_args()
    if (args.wrap or args.reference) and not args.capture:
        parser.error("--wrap and --reference require --capture")
    if args.offscreen and args.graphics != "software":
        parser.error("--offscreen requires --graphics software")
    if args.graphics in ("d3d11", "d3d12", "warp") and os.name != "nt":
        parser.error(f"--graphics {args.graphics} requires Windows")
    if args.graphics in ("software", "warp") and args.input == "pcm":
        parser.error(f"--graphics {args.graphics} requires --input spectrum")
    run(args)
