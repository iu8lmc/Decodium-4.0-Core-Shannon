#!/usr/bin/env python3
"""Compare guarded audio startup with and without silent preparation on macOS."""
import os
from pathlib import Path
import shlex
import statistics
import subprocess as sp
import sys
import tempfile

if sys.platform != "darwin":
    raise SystemExit("Requires macOS with BlackHole 2ch")

root = Path(__file__).resolve().parents[2]
src = Path(__file__).resolve().with_suffix(".cpp")
def qt_flags(option):
    return shlex.split(sp.check_output(["pkg-config", option, "Qt6Multimedia"], text=True))

flags = qt_flags("--cflags")
moc = Path(sp.check_output(["qtpaths6", "--query", "QT_HOST_LIBEXECS"], text=True).strip()) / "moc"
with tempfile.TemporaryDirectory(prefix="soundout-silent-") as workdir:
    d = Path(workdir)
    sp.run([moc, *flags, "-I.", "Audio/soundout.h", "-o", d/"moc_soundout.cpp"], cwd=root, check=True)
    for name in ("cold", "warm"):
        define = ["-DTEST_SILENT_PREPARE"] if name == "warm" else []
        sp.run([*shlex.split(os.environ.get("CXX", "c++")), "-std=c++17", "-O2",
                "-Wno-deprecated-declarations", "-I.", f"-I{d}", *flags, *define, src,
                "Audio/soundout.cpp", *qt_flags("--libs"), "-o", d/name], cwd=root, check=True)
    values = {"cold": [], "warm": []}
    for name in ("cold", "warm", "warm", "cold") * 3:
        p = sp.run([d/name], capture_output=True, text=True, timeout=15)
        if p.returncode:
            raise SystemExit(f"{name} exited {p.returncode}\n{p.stderr[-2500:]}")
        line = p.stdout.strip()
        print(name, line, flush=True)
        values[name].append(dict(pair.split("=") for pair in line.split()))
    for name, trials in values.items():
        print(name, "median", {k: statistics.median(int(t[k]) for t in trials)
                              for k in ("preopen_us", "guard_us", "restart_us")})
