"""Replay independent 3.75 s slots with FT2 local noise weighting off/on.

Accept mono 12 kHz PCM16 WAVs aligned to slot boundaries. CSV rows report
decoder outputs only. A new message needs independent confirmation.
"""
import argparse
import csv
import hashlib
import os
from pathlib import Path
import re
import subprocess
import tempfile
import wave


def slots(folder):
    seen = set()
    for path in sorted(folder.iterdir()):
        if path.suffix.lower() != ".wav":
            continue
        with wave.open(str(path)) as src:
            if (src.getframerate(), src.getsampwidth(), src.getnchannels()) != (12000, 2, 1):
                raise ValueError(f"{path}: expected mono 12 kHz S16LE")
            if src.getnframes() % 45000:
                raise ValueError(f"{path}: incomplete FT2 slot")
            for index in range(src.getnframes() // 45000):
                pcm = src.readframes(45000)
                if len(pcm) != 90000:
                    raise ValueError(f"{path}: truncated audio")
                digest = hashlib.sha256(pcm).hexdigest()
                if digest not in seen:
                    seen.add(digest)
                    yield path.name, index, digest, pcm


def replay(exe, path, freq, enabled):
    env = dict(os.environ, DECODIUM_FT2_SYNC2D="1", DECODIUM_FT2_ACCUMULO="0",
               DECODIUM_FT2_LOCAL_NOISE=str(enabled))
    result = subprocess.run([exe, "--stages", "7", "--ndepth", "4", "--nfqso", str(freq),
                             "--nfa", str(freq-150), "--nfb", str(freq+150), path],
                            env=env, capture_output=True, check=True, timeout=30)
    text = result.stdout.decode(errors="replace")
    count = re.search(r"stage 7: nout=(\d+)", text)
    rows = re.findall(r'freq=\s*(\d+).*?decoded="([^"]*)"', text)
    if not count or len(rows) != int(count[1]):
        raise ValueError(f"Unexpected decoder output: {text}")
    return sorted(rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("decoder", type=Path)
    parser.add_argument("folder", type=Path)
    parser.add_argument("csv", type=Path)
    parser.add_argument("--freq", type=int, default=1500)
    parser.add_argument("--export-pcm", type=Path, help="background for FT2_BENCH_BACKGROUND_PCM")
    args = parser.parse_args()
    count = differences = before = after = 0
    with tempfile.TemporaryDirectory() as tmp, args.csv.open("x", newline="", encoding="utf8") as file:
        path = Path(tmp) / "slot.wav"
        writer = csv.writer(file)
        writer.writerow(["trial", "file", "slot", "sha256", "off", "on"])
        for count, (name, index, digest, pcm) in enumerate(slots(args.folder), 1):
            with wave.open(str(path), "wb") as out:
                out.setparams((1, 2, 12000, 0, "NONE", "NONE"))
                out.writeframes(pcm)
            a, b = [replay(args.decoder.resolve(), path, args.freq, flag) for flag in (0, 1)]
            writer.writerow([count, name, index, digest, a, b])
            before += len(a)
            after += len(b)
            differences += a != b
    if not count:
        raise ValueError("No complete WAV slots found")
    if args.export_pcm:
        with args.export_pcm.open("xb") as file:
            for _, _, _, pcm in slots(args.folder):
                file.write(pcm)
    print(f"slots={count} off={before} on={after} changed={differences}")


if __name__ == "__main__":
    main()
