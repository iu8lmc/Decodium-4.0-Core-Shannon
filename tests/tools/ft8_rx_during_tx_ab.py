#!/usr/bin/env python3
"""Compare FT8 RX profiles on identical noisy slots without keying a rig.

Requires NumPy and the ft8_make_test_wav and ft8_stage_compare targets.
The EU exclusion is by known message, independent of the UI filter. This
measures the decoder profiles only. The bridge tests cover TX eligibility.
"""
import argparse
from pathlib import Path
import re
import statistics
import subprocess
import tempfile
import time
import wave

import numpy as np


DX = {
    "CQ K0TT EN34": (429, -22),
    "CQ AA4CF EM74": (765, -22),
    "CQ KY2J FN31": (2374, -23),
    "CQ WP4U FK68": (2483, -23),
}
EU = {
    "CQ DL1ABC JO31": (1120, -6),
    "CQ IK2ABC JN45": (1440, -9),
    "CQ F1ABC JN12": (2216, -4),
}
PROFILES = {
    "early": "--depth 3 --nzhsym 41 --lft8apon 0 --max-ms 2200",
    "fast": "--depth 2 --lft8apon 0 --max-ms 4500",
    "deep": "--depth 4 --lft8apon 1 --max-ms 5800 --supplemental 1",
}


def make_signals(tools, directory):
    samples = np.zeros(180000)
    for i, (message, (hz, db)) in enumerate({**DX, **EU}.items()):
        filename = directory / f"cq{i}.wav"
        subprocess.run([tools / "ft8_make_test_wav", "--message", message,
                        "--freq", str(hz), "--offset-ms", "530", filename],
                       check=True, stdout=subprocess.DEVNULL)
        with wave.open(str(filename), "rb") as wav:
            if (wav.getframerate(), wav.getnchannels(), wav.getsampwidth()) != (12000, 1, 2):
                raise ValueError(f"Unexpected audio format in {filename}")
            signal = np.frombuffer(wav.readframes(samples.size), dtype="<i2").astype(float)
        # Unit RMS noise across 6 kHz, nominal SNR in a 2500 Hz reference bandwidth.
        samples += signal / np.abs(signal).max() * np.sqrt(2 * 2500 / 6000) * 10**(db / 20)
    return samples


def compare(tools, directory):
    signals = make_signals(tools, directory)
    command = [tools / "ft8_stage_compare", *(
        "--stages 4 --no-early --threads 5 --nfqso 2480 --nftx 2480 "
        "--mycall IK0NHT --hiscall WP4U --hisgrid FK68 --ap-mycall 0 "
        "--ldiskdat 0 --candthin 30 --napwid 5 --nutc 60100").split()]
    before, after, deep_ms = [], [], []
    for seed in range(15, 27):
        samples = signals + np.random.default_rng(seed).standard_normal(signals.size)
        filename = directory / f"weak{seed}.wav"
        with wave.open(str(filename), "wb") as wav:
            wav.setparams((1, 2, 12000, 0, "NONE", ""))
            wav.writeframes((samples * 1500).astype("<i2").tobytes())
        results = {}
        for name, options in PROFILES.items():
            start = time.monotonic()
            log = subprocess.check_output([*command, *options.split(), filename],
                                          text=True, stderr=subprocess.STDOUT)
            if name == "deep":
                deep_ms.append(round(1000 * (time.monotonic() - start)))
            rows = set(re.findall(r'decoded="([^"]+)"', log))
            unknown = rows - DX.keys() - EU.keys()
            if unknown:
                raise ValueError(f"{seed} {name} unexpected messages {unknown}")
            if name == "fast" and not EU.keys() <= rows:
                raise ValueError(f"{seed} missing strong controls {EU.keys() - rows}")
            results[name] = rows & DX.keys()
        fast = results["early"] | results["fast"]
        added = results["deep"] - fast
        before.append(len(fast))
        after.append(len(fast) + len(added))
        print(f"seed={seed} baseline={sorted(fast)} added={sorted(added)}")
    for profile, counts in [("early+fast", before), ("early+fast+deep", after)]:
        print(f"{profile} DX={sum(counts)}/{len(counts) * len(DX)} "
              f"empty={counts.count(0)}/{len(counts)}")
    print(f"DEEP process wall ms median={statistics.median(deep_ms)} max={max(deep_ms)}")
    if sum(after) <= sum(before):
        raise SystemExit("No additional weak CQ recovered")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ft8-rx-ab-") as work:
        compare(args.build_dir / "tests", Path(work))
