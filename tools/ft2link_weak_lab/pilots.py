from pathlib import Path
exec(Path(__file__).with_name('ideal.py').read_text().split('for snr in (-18')[0])

def candidate(snr,repeat=8,ideal=False):
 data=rng.integers(0,2,192,dtype=np.int32)
 bits=np.concatenate((data,np.zeros(6,dtype=np.int32)))
 s=0; coded=[]
 for b in bits:
  reg=(s<<1)|int(b)
  coded.extend((1-2*((reg&0o171).bit_count()%2),1-2*((reg&0o133).bit_count()%2)))
  s=reg&63
 coded=np.repeat(coded,repeat)
 # Ideal carrier frequency, pilot-aided phase, known burst timing.
 positions=np.arange(len(coded))//64*16+np.arange(len(coded))+16
 symbols=np.ones(len(coded)+16*((len(coded)+63)//64+1));symbols[positions]=coded
 pilot=np.ones(len(symbols),dtype=bool);pilot[positions]=False
 t=np.arange(len(symbols)); phase0=rng.uniform(-np.pi,np.pi)
 sigma=np.sqrt(144/(2*2500*10**(snr/10)))
 y=symbols*np.exp(1j*phase0)+rng.normal(0,sigma,len(t))+1j*rng.normal(0,sigma,len(t))
 if ideal: phase=np.full(len(positions),phase0)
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
for snr in (-19,-20,-21,-22,-23):
 successes=[0,0]; lost=0
 for _ in range(500):
  saved=copy.deepcopy(rng.bit_generator.state)
  a=candidate(snr,8,True)
  rng.bit_generator.state=copy.deepcopy(saved)
  b=candidate(snr,8,False)
  successes[0]+=a;successes[1]+=b;lost+=a and not b
 print(f'{snr},{successes[0]},{successes[1]},{lost},500',flush=True)
