from pathlib import Path
import os,hashlib,subprocess,wave,sys,concurrent.futures as cf,ctypes
ctypes.windll.kernel32.SetErrorMode(1)
os.chdir(Path(__file__).parent)
os.environ.update(OMP_NUM_THREADS="1",OMP_THREAD_LIMIT="1",DECODIUM_FT8_PRIME_TRACE="1",QT_FORCE_STDERR_LOGGING="1")
out=Path(sys.argv[3]);out.mkdir(exist_ok=True)
files=sorted(Path('ft8_onair_1h').glob('*.wav'))+[Path('crowded_band/ft8_full_band_16.wav')]
assert len(files)==241
def job(i):
 f=files[i]
 with wave.open(str(f)) as w:
  assert w.getparams()[:4]==(1,2,12000,180000)
  b=w.readframes(180000)
 pcm=out/(f.stem+'.pcm');pcm.write_bytes(b)
 utc=f.stem[-6:] if i<240 else '120000'
 modes=['OFF','ON']
 if (i%2==1) ^ ('repeat' in str(out)):modes.reverse()
 for mode in modes:
  env=dict(os.environ,DECODIUM_FT8_PRIMESYNC_V19=str(int(mode=='ON')))
  p=subprocess.run([str(Path('replay.exe').resolve()),str(pcm),utc],capture_output=True,env=env,timeout=35)
  (out/(f.stem+'_'+mode+'.txt')).write_bytes(p.stdout+b'\n'+p.stderr)
  assert p.returncode==0 and b'END\t' in p.stdout,(i,p.returncode,p.stderr[:300])
 pcm.unlink()
with cf.ThreadPoolExecutor(int(sys.argv[4])) as pool:
 list(pool.map(job,range(int(sys.argv[1]),int(sys.argv[2]))))
