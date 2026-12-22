import numpy as np
import sys
rng=np.random.default_rng(20261220)
state=np.arange(64,dtype=np.int32)
parity=lambda a: np.bitwise_xor.reduce(((a[:,None]>>np.arange(7))&1),axis=1)
pred0=state>>1
pred1=pred0+32
bit=state&1
outputs=[]
for pred in (pred0,pred1):
 reg=(pred<<1)|bit
 outputs.append(np.column_stack((1-2*parity(reg&0o171),1-2*parity(reg&0o133))))

def trial(snr, repeat=4):
 data=rng.integers(0,2,192,dtype=np.int32)
 bits=np.concatenate((data,np.zeros(6,dtype=np.int32)))
 s=0; coded=[]
 for b in bits:
  reg=(s<<1)|int(b)
  coded.extend((1-2*((reg&0o171).bit_count()%2),1-2*((reg&0o133).bit_count()%2)))
  s=reg&63
 coded=np.repeat(coded,repeat)
 # Matched filter outputs with noise in 2500 Hz, ideal carrier and timing.
 symbol_rate=144
 sigma=np.sqrt(symbol_rate/(2*2500*10**(snr/10)))
 obs=(coded+rng.normal(0,sigma,len(coded))).reshape(-1,2,repeat).sum(axis=2)
 metric=np.full(64,-1e30);metric[0]=0
 choices=np.empty((len(bits),64),dtype=np.bool_)
 for i,y in enumerate(obs):
  a=metric[pred0]+outputs[0]@y
  b=metric[pred1]+outputs[1]@y
  choices[i]=b>a
  metric=np.maximum(a,b)
 path=np.empty(len(bits),dtype=np.int32);s=0
 for i in range(len(bits)-1,-1,-1):
  path[i]=s&1
  s=(s>>1)+(32 if choices[i,s] else 0)
 return bool(np.array_equal(path[:192],data))
for snr in (-18,-19,-20,-21,-22,-23,-24):
 n=100
 for repeat in (4,8):
  ok=sum(trial(snr,repeat) for _ in range(n))
  print(f'{snr},{repeat},{ok},{n}',flush=True)
