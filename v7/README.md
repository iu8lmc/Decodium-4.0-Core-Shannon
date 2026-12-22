# PrimeSync Research | IU8LMC | Note 03

Open IU8LMC-V7.html locally. The figure is embedded. The publication language is English. No source tree or radio logs are needed.

Run in a fresh virtual environment from the extracted directory with Python 3.14.4 on Windows x64. Keep PLAN.md intact, including its original line endings.

    python -m pip install -r requirements.txt
    python -B study.py
    python -B verify.py
    python -B package.py

This overwrites the local CSVs, plot, note and archive. Preserve the distributed ZIP for comparison. SHA256SUMS covers distributed files. Floating point libraries and fonts may affect last digits and image bytes on other systems. The article text is static and the plot is generated from summary.csv.

Each row of batches.csv contains the batch ID, stream index, phase condition, correlator SNR, detector, calibrated threshold, detections and cell count. Empty SNR denotes noise. The threshold is constant within a detector and batch. In summary.csv the delta is V7 minus the named detector, in probability units. Bounds are paired batch t intervals at 98.333%. Comparisons outside the three primary contrasts are descriptive. PLAN.md is locally time-ordered, not externally registered.
