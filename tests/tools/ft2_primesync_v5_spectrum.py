"""Offline Costas detection proxy. No message decoding or timing labels."""
import csv
import sys
from pathlib import Path
import numpy as np
from ft2_primesync_v5 import FT2, TIME, GAMMA
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from ft2_wav_ab import slots

METHODS = ['costas', 'contrast', 'zeta', 'even']


def kernels():
    # Project log-distance sidelobes onto eight frequencies. Compare equal
    # spacing over the same range and ordinary local contrast.
    d = np.arange(1, 17)
    yield np.ones(16)/16
    for freq in (GAMMA, np.linspace(GAMMA.min(), GAMMA.max(), 8)):
        k = abs(np.exp(1j*np.outer(np.log(d), freq)).mean(axis=1))**2
        yield k/k.sum()


def detect(pcm, hz):
    # Quarter-symbol hops. Four orthogonal bins at each labelled frequency.
    frames = np.lib.stride_tricks.sliding_window_view(pcm, 288)[::72]
    bins = np.rint(hz*1152/12000).astype(int)[:, None]+4*np.arange(4)
    power = abs(np.fft.rfft(frames, n=1152)[:, bins])**2
    frac = power / np.maximum(power.sum(axis=2, keepdims=True), 1e-30)
    starts = np.arange(len(frames)-4*TIME[-1])
    match = frac[starts[:, None]+4*TIME, :, np.ravel(FT2)]
    groups = match.reshape(len(starts),4,4,len(hz)).mean(axis=2)
    s = sum(groups[:, i]*groups[:, j] for i in range(4) for j in range(i))
    peak = s.argmax(axis=0)
    top = s[peak, np.arange(len(hz))]
    window = np.pad(s, ((16,16),(0,0)), mode='reflect')
    side = sum(window[peak[:, None]+16+sign*np.arange(1,17), np.arange(len(hz))[:,None]]
               for sign in (-1,1))/2
    return np.stack([top]+[top-.25*(side*k).sum(axis=1) for k in kernels()], axis=1)


def main(folder, dest):
    labels = {}
    with (folder/'ft2_periods_truth.tsv').open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f, delimiter='\t'):
            if r['status']=='kept':
                key = (r['period'], float(r['ft2_hz']))
                labels[key] = max(labels.get(key,-np.inf),float(r['snr']))
    rng = np.random.default_rng(550123)
    noise_hz = np.arange(400,5000,100.)
    with dest.open('x', newline='') as f:
        w = csv.writer(f)
        w.writerow(['set','slot','hz','snr']+METHODS)
        for group in ('calibration','noise'):
            for i in range(200):
                values = detect(rng.standard_normal(45000),noise_hz)
                for h,v in zip(noise_hz,values):
                    w.writerow([group,i,h,'',*v])
        count = 0
        for name,index,_,pcm in slots(folder):
            hz = np.array(sorted(h for n,h in labels if n==name))
            assert index==0 and len(hz)
            values = detect(np.frombuffer(pcm,'<i2').astype(float),hz)
            for h,v in zip(hz,values):
                w.writerow(['wav',name,h,labels[name,h],*v])
                count += 1
        assert count == len(labels)
    with dest.open() as f:
        records = list(csv.DictReader(f))
    def select(group, limit=np.inf):
        return np.array([[float(r[m]) for m in METHODS] for r in records
                         if r['set']==group and (not r['snr'] or float(r['snr'])<=limit)])
    threshold = np.quantile(select('calibration'),.99,axis=0)
    print(METHODS)
    for data in (select('noise'), select('wav'), select('wav',-12)):
        passed = data > threshold
        print(len(data),passed.sum(axis=0),'gains', (passed & ~passed[:, :1]).sum(axis=0),
              'losses', (~passed & passed[:, :1]).sum(axis=0))


if __name__ == '__main__':
    main(Path(sys.argv[1]), Path(sys.argv[2]))
