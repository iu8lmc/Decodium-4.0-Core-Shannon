#!/usr/bin/env python3
"""Offline complex-baseband acquisition experiment, no radio or app integration."""
import numpy as np

rng = np.random.default_rng(20261221)
fs, baud, sps = 2880, 144, 20
ref_bw = 2500
maxlead = 720
preamble_bits = rng.choice((-1., 1.), 256)
preamble = np.repeat(preamble_bits, sps)
length = len(preamble)
t = np.arange(length) / fs
bins = np.arange(-0.2, 0.201, 0.05)
nfft = 1 << (maxlead + 2 * length - 2).bit_length()
templates = [np.fft.fft(np.conj((preamble*np.exp(2j*np.pi*f*t))[::-1]), nfft) for f in bins]
for snr in (-19,-20,-21,-22,-23):
 ok=0; freq_ok=0; count=100; false=0
 sigma=np.sqrt(fs/(2*ref_bw*10**(snr/10)))
 for trial in range(count):
  lead=int(rng.integers(0,maxlead+1)); offset=rng.uniform(-0.15,0.15); phase=rng.uniform(-np.pi,np.pi)
  y=sigma*(rng.standard_normal(maxlead+length)+1j*rng.standard_normal(maxlead+length))
  y[lead:lead+length]+=preamble*np.exp(1j*(phase+2*np.pi*offset*t))
  best=(-1,None,None)
  yf = np.fft.fft(y, nfft)
  for f,template in zip(bins,templates):
   correlation=np.abs(np.fft.ifft(yf * template)[length-1:len(y)])
   at=int(np.argmax(correlation));score=correlation[at]
   if score>best[0]: best=(score,at,f)
  correct=abs(best[1]-lead)<=sps//4
  ok+=correct;freq_ok+=correct and abs(best[2]-offset)<=0.1
 print(f'{snr},{ok},{freq_ok},{count}',flush=True)
