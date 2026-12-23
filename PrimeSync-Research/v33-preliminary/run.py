"""Paired FT8 injection experiment. Run next to prime31.exe with ft8sim on PATH."""
import csv, hashlib, os, re, subprocess, time, wave
from pathlib import Path
import numpy as np

root = Path('prime33')
root.mkdir(exist_ok=True)
levels = [-12,-16,-20,-24,-28,-32]
rng = np.random.default_rng(33001)
files, targets = [], {}
def save(name, header, rows):
    with (root/name).open('w',newline='') as stream:
        w=csv.writer(stream)
        w.writerow(header.split())
        w.writerows(rows)

def signal(message,hz,dt):
    path=root/'000000_000001.wav'
    if path.exists(): path.unlink()
    subprocess.run(['ft8sim.exe',message,str(hz),str(dt),'0','0','1','99'],
                   cwd=root,check=True,stdout=subprocess.DEVNULL)
    with wave.open(str(path)) as f:
        assert f.getparams()[:4]==(1,2,12000,180000)
        x=np.frombuffer(f.readframes(180000),'<i2').astype(float)
    x=np.roll(x,6000)
    return x/np.sqrt(np.mean(x[6000:157680]**2))

manifest=[]
for i,t in enumerate([110115,110130,110145,110200,110215,110615,110630,110645,110700]):
    path=root/f'191111_{t}.pcm'
    files.append(path)
    background=Path('prime27')/path.name
    x=np.fromfile(background,'<i2').astype(float) if i<7 else rng.normal(0,6000,180000)
    assert len(x)==180000
    # Parseval power of the original recording over the active 12.64 s.
    active=x[6000:157680]
    freq=np.fft.rfftfreq(len(active),1/12000)
    spectrum=np.fft.rfft(active)/len(active)
    rms=np.sqrt(2*np.sum(abs(spectrum[(freq>=300)&(freq<2800)])**2))
    y=x.copy()
    targets[t]=[]
    if i<6:
        for j in range(12):
            db=levels[(i+j)%6]
            hz=380+210*j+float(rng.uniform(-5,5))
            dt=float(rng.uniform(-0.3,0.3))
            msg=f'CQ K{1+i}Z{chr(65+j)}X FN{20+j}'
            y+=signal(msg,hz,dt)*rms*10**(db/20)
            targets[t].append((db,hz,msg,dt))
    gain=30000/np.max(abs(y))
    np.rint(y*gain).astype('<i2').tofile(path)
    manifest.append([t,'mixed' if i<6 else 'radio' if i==6 else 'noise',rms,gain,
                     hashlib.sha256(path.read_bytes()).hexdigest()])
save('manifest.csv','utc kind rms_2500 gain sha256',manifest)
save('truth.csv','utc db hz message dt',([t,*m] for t in targets for m in targets[t]))
results=[]
for version in (-1,26,31):
    start=time.monotonic()
    env=dict(os.environ,PRIME_LIVE_REPLAY='1',DECODIUM_FT8_PRIME_VERSION=str(version),
             DECODIUM_FT8_PRIMESYNC_RIEMANN='0')
    log=root/f'{version}.log'
    with log.open('wb') as stream:
        subprocess.run(['./prime31.exe',*files],env=env,stderr=stream,stdout=subprocess.DEVNULL,
                       check=True,timeout=240)
    parts=re.split(r'^SLOT (\d+)',log.read_text(errors='replace'),flags=re.M)
    assert list(map(int,parts[1::2]))==list(targets)
    hits=[]
    for label,block in zip(parts[1::2],parts[2::2]):
        t=int(label)
        assert len(re.findall(r'^PASS [012]',block,re.M))==3
        rows=re.findall(r'^ROW [^\r\n]*?\s(\d+)\s+~\s*([^\r\n]+)',block,re.M)
        assert len(rows)==len(re.findall(r'^ROW ',block,re.M))
        found={(int(h),m.strip()) for h,m in rows}
        for db,hz,msg,dt in targets[t]:
            ok=any(abs(h-hz)<=3 and m==msg for h,m in found)
            hits.append([version,t,db,hz,msg,dt,int(ok)])
        print(version,label,len(found),flush=True)
        if t>=110645 and found: print('noise decodes',found,flush=True)
    results.extend(hits)
    save('results.csv','version utc db hz message dt hit',results)
    print(version,'hits',[sum(r[-1] for r in hits if r[2]==d) for d in levels],
          'timeouts',log.read_text().count('[FT8 PrimeSync] timeout'),'seconds',round(time.monotonic()-start,1),flush=True)
