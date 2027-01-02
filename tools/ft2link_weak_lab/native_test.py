"""Loop back native FT2-Link frames, without touching live radio paths."""
import argparse
from pathlib import Path
import subprocess
import tempfile

import numpy as np
from adaptive import pack, receive, wave
from audio_channel import simulate

LAB = Path(__file__).resolve().parent
ROOT = LAB.parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--burst", action="store_true", help="use the adaptive burst modem")
    args = parser.parse_args()
    if args.burst:
        import burst
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp)/"ft2_native"
        files = [ROOT/"lib"/"ft2link"/("FT2Link"+name+".cpp")
                 for name in ("Frame", "Handshake", "Session")]
        subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", ROOT,
                        LAB/"native_frames.cpp", *files, "-o", exe], check=True)
        with subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              text=True) as peer:
            rng = np.random.default_rng(349052)
            blocks = frames = attempts = 0
            for line in peer.stdout:
                frame = bytes.fromhex(line)
                if args.burst:
                    snr = (-24, -8, 25)[frames % 3]
                    result = burst.transfer(frame, 349052+frames, [snr], compress=False)
                    if not result.complete:
                        raise RuntimeError("native envelope lost")
                    print(result.received.hex(), file=peer.stdin, flush=True)
                    frames += 1
                    blocks += len(result.modes) - result.missed
                    attempts += len(result.modes)
                    continue
                recovered = bytearray()
                for pos in range(0, len(frame), 24):
                    p = pack(blocks, frame[pos:pos+24].ljust(24, b'\0'))
                    soft = None
                    for rv in (0, 1):
                        attempts += 1
                        rx = simulate(wave(p, 5, rv), -24, rng, True)[0]
                        r = receive(rx, rv=None, prior=soft, rescue=True)
                        if r.packet is not None:
                            break
                        soft = r.scores
                    if r.packet is None or int.from_bytes(r.packet[:2], 'big') != blocks:
                        raise RuntimeError("native envelope lost")
                    recovered.extend(r.packet[2:26])
                    blocks += 1
                print(recovered[:len(frame)].hex(), file=peer.stdin, flush=True)
                frames += 1
            if peer.wait() or frames != 12:
                raise RuntimeError("native frame loopback failed")
            print(f"Native HELLO/HELLO_ACK + 5 DATA/ACK, 200 bytes verified, "
                  f"{frames} frames, {blocks} blocks, {attempts} audio bursts")


if __name__ == "__main__":
    main()
