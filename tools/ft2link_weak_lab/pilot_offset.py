from pathlib import Path
exec(Path(__file__).with_name('ideal.py').read_text().split('for snr in (-18')[0])

def candidate(snr,repeat=8,ideal=False,pilots=16):
 data=rng.integers(0,2,192,dtype=np.int32)
 bits=np.concatenate((data,np.zeros(6,dtype=np.int32)))
 s=0; coded=[]
 for b in bits:
  reg=(s<<1)|int(b)
  coded.extend((1-2*((reg&0o171).bit_count()%2),1-2*((reg&0o133).bit_count()%2)))
  s=reg&63
 coded=np.repeat(coded,repeat)
 # Ideal carrier frequency, pilot-aided phase, known burst timing.
 positions=np.arange(len(coded))//64*pilots+np.arange(len(coded))+pilots
 symbols=np.ones(len(coded)+pilots*((len(coded)+63)//64+1));symbols[positions]=coded
 pilot=np.ones(len(symbols),dtype=bool);pilot[positions]=False
 t=np.arange(len(symbols)); phase0=rng.uniform(-np.pi,np.pi); freq=rng.uniform(-0.15,0.15); actual_phase=phase0+2*np.pi*freq*t/144
 sigma=np.sqrt(144/(2*2500*10**(snr/10)))
 y=symbols*np.exp(1j*actual_phase)+rng.normal(0,sigma,len(t))+1j*rng.normal(0,sigma,len(t))
 if ideal: phase=actual_phase[positions]
 else:
  chunks=np.split(np.flatnonzero(pilot),np.where(np.diff(np.flatnonzero(pilot))>1)[0]+1)
  ptime=np.array([np.mean(c) for c in chunks]);pval=np.unwrap(np.array([np.angle(np.sum(y[c])) for c in chunks]))
  phase=np.interp(positions,ptime,pval)
 obs=np.real(y[positions]*np.exp(-1j*phase)).reshape(-1,2,repeat).sum(axis=2)
 metric=np.full(64,-1e30);metric[0]=0;choices=np.empty((len(bits),64),dtype=bool)
 for i,v in enumerate(obs):
  a=metric[pred0]+outputs[0]@v;b=metric[pred1]+outputs[1]@v
  choices[i]=b>a;metric=np.maximum(a,b)
 path=np.empty(len(bits),dtype=np.int32);s=0
 for i in range(len(bits)-1,-1,-1):path[i]=s&1;s=(s>>1)+(32 if choices[i,s] else 0)
 return bool(np.array_equal(path[:192],data))
import copy
for snr in (-20,-21,-22,-23):
 sums=[0,0,0];count=300
 for _ in range(count):
  saved=copy.deepcopy(rng.bit_generator.state)
  for i,p in enumerate((16,32,64)):
   rng.bit_generator.state=copy.deepcopy(saved)
   sums[i]+=candidate(snr,8,False,p)
 print(f"{snr},{sums[0]},{sums[1]},{sums[2]},{count}",flush=True)
