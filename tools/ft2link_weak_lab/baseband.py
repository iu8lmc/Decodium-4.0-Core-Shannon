#!/usr/bin/env python3
"""Experimental coherent baseband link, acquisition + pilots + Viterbi.
Not integrated into Decodium. Rectangular pulses and ideal AWGN channel.
"""
import sys
import binascii
wide = "--hf" in sys.argv
npilots = next((int(x.split("=", 1)[1]) for x in sys.argv if x.startswith("--pilots=")), 64)
if npilots not in (16, 32, 64): raise SystemExit("supported pilot lengths are 16, 32, 64")
repeat = next((int(x.split("=", 1)[1]) for x in sys.argv if x.startswith("--repeat=")), 8)
if repeat not in (2, 4, 8): raise SystemExit("supported repeat factors are 2, 4, 8")
from pathlib import Path
exec(Path(__file__).with_name('ideal.py').read_text().split('for snr in (-18')[0])
fs=2880; sps=20; baud=144; ref_bw=2500; maxlead=720
preamble=np.repeat(rng.choice((-1.,1.),256),sps); plen=len(preamble)
tpre=np.arange(plen)/fs
bins=np.arange(-1.6,1.601,0.1) if wide else np.arange(-0.2,0.201,0.05)
nfft=1<<(maxlead+2*plen-2).bit_length()
templates=[np.fft.fft(np.conj((preamble*np.exp(2j*np.pi*f*tpre))[::-1]),nfft) for f in bins]
def run(snr,pilots=64,noise_only=False):
 data=rng.integers(0,2,192,dtype=np.int32); crc=binascii.crc_hqx(np.packbits(data).tobytes(),0xffff); crc_bits=np.array([(crc >> i) & 1 for i in range(15,-1,-1)],dtype=np.int32); bits=np.concatenate((data,crc_bits,np.zeros(6,dtype=np.int32)))
 s=0; coded=[]
 for b in bits:
  reg=(s<<1)|int(b);coded.extend((1-2*((reg&0o171).bit_count()%2),1-2*((reg&0o133).bit_count()%2)));s=reg&63
 coded=np.repeat(coded,repeat);pos=np.arange(len(coded))//64*pilots+np.arange(len(coded))+pilots
 symbols=np.ones(len(coded)+pilots*((len(coded)+63)//64+1));symbols[pos]=coded
 pilot=np.ones(len(symbols),dtype=bool);pilot[pos]=False
 tx=np.concatenate((preamble,np.repeat(symbols,sps)))
 lead=int(rng.integers(0,maxlead+1));freq=rng.uniform(-1.5,1.5) if wide else rng.uniform(-0.15,0.15);phase=rng.uniform(-np.pi,np.pi)
 sigma=np.sqrt(fs/(2*ref_bw*10**(snr/10)))
 y=sigma*(rng.standard_normal(maxlead+len(tx))+1j*rng.standard_normal(maxlead+len(tx)))
 if not noise_only:
  if wide:
   # Fixed multipath and slow fading, scaled for equal average signal power.
   delayed=np.concatenate((np.zeros(4),tx[:-4]))
   tx=(tx+0.23*delayed)*(0.8+0.2*np.cos(2*np.pi*0.36*np.arange(len(tx))/fs))
   tx=tx/np.sqrt(np.mean(np.abs(tx)**2))
  y[lead:lead+len(tx)]+=tx*np.exp(1j*(phase+2*np.pi*freq*np.arange(len(tx))/fs))
 yf=np.fft.fft(y[:maxlead+plen],nfft);best=(-1,0,0.)
 for f,template in zip(bins,templates):
  corr=np.abs(np.fft.ifft(yf*template)[plen-1:maxlead+plen]);at=int(np.argmax(corr));score=corr[at]
  if score>best[0]:best=(score,at,f)
 start=best[1]+plen
 segment=y[start:start+len(symbols)*sps]
 if len(segment)!=len(symbols)*sps:return best[0],False,False,False
 mix=np.exp(-2j*np.pi*best[2]*np.arange(len(segment))/fs)
 received=(segment*mix).reshape(-1,sps).mean(axis=1)
 idx=np.flatnonzero(pilot);chunks=np.split(idx,np.where(np.diff(idx)>1)[0]+1)
 ptime=np.array([np.mean(c) for c in chunks]);pval=np.unwrap(np.array([np.angle(np.sum(received[c])) for c in chunks]))
 phases=np.interp(pos,ptime,pval);obs=np.real(received[pos]*np.exp(-1j*phases)).reshape(-1,2,repeat).sum(axis=2)
 metric=np.full(64,-1e30);metric[0]=0;choices=np.empty((len(bits),64),dtype=bool)
 for i,v in enumerate(obs):
  a=metric[pred0]+outputs[0]@v;b=metric[pred1]+outputs[1]@v;choices[i]=b>a;metric=np.maximum(a,b)
 path=np.empty(len(bits),dtype=np.int32);s=0
 for i in range(len(bits)-1,-1,-1):path[i]=s&1;s=(s>>1)+(32 if choices[i,s] else 0)
 decoded_crc=int.from_bytes(np.packbits(path[192:208]).tobytes(),'big')
 crc_ok=binascii.crc_hqx(np.packbits(path[:192]).tobytes(),0xffff)==decoded_crc
 same=bool(np.array_equal(path[:192],data))
 return best[0],abs(best[1]-lead)<=sps//4,(crc_ok if noise_only else bool(crc_ok and same)), bool(crc_ok and not same and not noise_only)
for snr in (-19,-20,-21,-22,-23):
 n=100 if wide else 300; sync=decoded=noise_crc=wrong=0;signals=[];noise=[]
 for _ in range(n):
  score,a,b,w=run(snr,pilots=npilots);signals.append(score);sync+=a;decoded+=b;wrong+=w
  score,_,noise_accepted,_=run(snr,pilots=npilots,noise_only=True);noise.append(score);noise_crc+=noise_accepted
 print(f'{snr},{sync},{decoded},{n},{np.percentile(signals,5):.1f},{np.percentile(noise,99):.1f},{max(noise):.1f},{noise_crc},{wrong}',flush=True)
