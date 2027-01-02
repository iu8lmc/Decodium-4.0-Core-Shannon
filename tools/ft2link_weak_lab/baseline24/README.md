# Reference receiver at −24 dB

The [results](baseline24.csv) use the original laboratory receiver in
[`baseband.py`](../baseband.py). Each row covers 200 signal windows and 200
noise-only windows. The preamble uses the original seed 20261220. Each
channel starts the trials with seed 7462901 and continues that random stream
through all five SNR points. Both channels use the same underlying messages
and noise draws. The synthetic HF option also adds a fixed echo, fading and
a larger frequency offset. The receiver searches a 250 ms timing window
without a detection threshold. Acquired means within five samples of the
true start. Correct requires an exact payload match and a valid CRC.

The 24-byte payload, 16-bit CRC and six termination bits produce 3,424
symbols after rate-1/2 coding and eight repeats. With 3,520 pilot symbols
and a 256-symbol preamble the total is 7,200 symbols at 144 baud, or 50 s
and 3.84 payload bit/s before acknowledgements.

The simulated signal has unit average power. Each complex noise component
has variance `2880 / (2 × 2500 × 10^(SNR_dB/10))`. The two components
together contribute twice that variance across the full 2,880 Hz, with
2,500/2,880 of the noise power in the reference band.

To reproduce, run the following from the repository root with Python 3.10+
and NumPy. The recorded run used Python 3.10.3 and NumPy 2.2.6 on macOS
arm64. The temporary copy changes only the trial seed, sweep and trial count.

```bash
python3 - <<'PY'
from pathlib import Path
import shutil, subprocess, sys, tempfile

lab = Path("tools/ft2link_weak_lab")
with tempfile.TemporaryDirectory() as tmp:
    target = Path(tmp) / "baseband.py"
    shutil.copy(lab / "ideal.py", target.with_name("ideal.py"))
    source = (lab / target.name).read_text()
    source = source.replace("for snr in (-19,-20,-21,-22,-23):",
                            "rng=np.random.default_rng(7462901)\nfor snr in (-22,-23,-24,-25,-26):")
    target.write_text(source.replace("n=100 if wide else 300;", "n=200;"))
    for channel, flags in (("awgn", []), ("hf", ["--hf"])):
        output = subprocess.check_output([sys.executable, target, *flags], text=True)
        for row in output.splitlines():
            print(f"{channel},7462901,{row}")
PY
```
