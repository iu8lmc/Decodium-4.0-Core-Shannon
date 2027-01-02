"""Compare V1/V2 on a named WASAPI radio input or a 12 kHz FT2 WAV.
No CAT, PTT, playback, network or default input. Only counts are retained.
"""
import argparse
import csv
import math
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time
import wave

import numpy as np
from scipy.signal import resample_poly

p=argparse.ArgumentParser(description=__doc__)
p.add_argument('decoder', type=Path)
p.add_argument('report', type=Path)
p.add_argument('--hz',type=int,required=True)
source=p.add_mutually_exclusive_group(required=True)
source.add_argument('--input', help='Exact WASAPI receiver input name')
source.add_argument('--wav',type=Path)
p.add_argument('--slots',type=int,default=8)
args=p.parse_args()
if not 160<=args.hz<=4800 or not 1<=args.slots<=32:
    p.error('Choose 160..4800 Hz and 1..32 slots')
if args.report.exists() or not args.decoder.is_file():
    p.error('Use an existing decoder and a new report path')


def samples():
    if args.wav:
        with wave.open(str(args.wav)) as w:
            if w.getparams()[:3]!=(1,2,12000) or w.getnframes()%45000:
                raise ValueError('Expected whole 3.75 s mono 12 kHz PCM16 slots')
            for _ in range(min(args.slots,w.getnframes()//45000)):
                yield np.frombuffer(w.readframes(45000),dtype='<i2').astype(float)/32768
        return
    import sounddevice as sd
    inputs=[(i,d) for i,d in enumerate(sd.query_devices()) if d['max_input_channels']
            and d['name']==args.input and sd.query_hostapis(d['hostapi'])['name']=='Windows WASAPI']
    if len(inputs)!=1:
        raise RuntimeError('Named radio input unavailable or ambiguous')
    i,d=inputs[0]
    rate=int(d['default_samplerate'])
    length=round(rate*3.75)
    # Capture consecutive periods into RAM before decoding to avoid dropped blocks.
    with sd.InputStream(device=i,channels=1,samplerate=rate,dtype='float32') as stream:
        def read(n):
            data,over=stream.read(n)
            if over: raise RuntimeError('Audio overflow')
            return data[:,0].copy()
        probe=read(rate)
        if not np.any(probe):
            raise SystemExit('Digital silence on the named input. No live result.')
        skip=round(((-time.time()+stream.latency)%3.75)*rate)
        if skip: read(skip)
        blocks=[read(length) for _ in range(args.slots)]
    g=math.gcd(rate,12000)
    for block in blocks:
        yield resample_poly(block,12000//g,rate//g)[:45000]


def decode(path,native):
    env={k:v for k,v in os.environ.items() if not k.startswith('DECODIUM_')}
    env.update(DECODIUM_FT2_SYNC2D='1',DECODIUM_FT2_ACCUMULO='0')
    if not native:env['DECODIUM_FT2_COCHANNEL_MS']='0'
    res=subprocess.run([args.decoder,'--stages','7','--ndepth','4','--nfqso',str(args.hz),
                        '--nfa',str(args.hz-150),'--nfb',str(args.hz+150),path],
                       env=env,capture_output=True,check=True,timeout=30)
    text=res.stdout.decode(errors='replace')
    rows=re.findall(r'freq=\s*(\d+).*?decoded="([^"]*)"',text)
    if len(rows)!=int(re.search(r'stage 7: nout=(\d+)',text)[1]):
        raise RuntimeError('Incomplete decoder response')
    return set(rows)


results=[]
with tempfile.TemporaryDirectory() as work:
    path=Path(work)/'slot.wav'
    for i,block in enumerate(samples()):
        if len(block)!=45000 or not np.isfinite(block).all():
            raise ValueError('Invalid slot')
        peak=np.max(np.abs(block))
        if not peak: continue
        pcm=np.clip(np.rint(block*32768),-32768,32767).astype('<i2')
        if not np.any(pcm): continue
        with wave.open(str(path),'wb') as w:
            w.setparams((1,2,12000,0,'NONE',''))
            w.writeframes(pcm.tobytes())
        a,b=decode(path,False),decode(path,True)
        results.append([i,round(20*np.log10(peak),1),len(a),len(b),len(b-a),len(a-b)])
if not results: raise SystemExit('No usable audio')
with args.report.open('x',newline='') as fp:
    writer=csv.writer(fp)
    writer.writerow('slot peak_dbfs v1 v2 added unconfirmed_losses'.split())
    writer.writerows(results)
print('Slots, V1 rows, V2 rows, additions, losses:',len(results),*np.sum(results,axis=0)[2:].astype(int))
