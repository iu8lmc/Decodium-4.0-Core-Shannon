// NumPy SeedSequence and PCG64-compatible arithmetic.
// Copyright (c) 2015 Melissa E. O'Neill
// Copyright (c) 2019 NumPy Developers
// SPDX-License-Identifier: MIT
// The full licence is in licenses/FT2Link-NumPy-PCG-MIT.txt.
#include "lib/ft2link/FT2LinkAck.hpp"
#include <array>
#include <algorithm>
#include <complex>
#include <numeric>
#include <cmath>
#include <cstdint>
#include <stdexcept>
namespace decodium { namespace ft2link { namespace {
struct UInt128 {std::uint64_t high,low;};
UInt128 multiply(UInt128 a,UInt128 b) {
 std::uint64_t x0=static_cast<std::uint32_t>(a.low),x1=a.low>>32,y0=static_cast<std::uint32_t>(b.low),y1=b.low>>32;
 std::uint64_t w0=x0*y0,t=x1*y0+(w0>>32),w1=t&0xffffffffu,w2=t>>32;w1+=x0*y1;
 return {x1*y1+w2+(w1>>32)+a.high*b.low+a.low*b.high,a.low*b.low};
}
UInt128 add(UInt128 a,UInt128 b) {auto lo=a.low+b.low;return {a.high+b.high+(lo<a.low),lo};}
struct Generator {
 UInt128 state{},inc{};
 void step(){state=add(multiply(state,{2549297995355413924ull,4865540595714422341ull}),inc);}
 std::uint64_t next(){step();auto x=state.high^state.low;unsigned rot=state.high>>58;return (x>>rot)|(x<<((-rot)&63));}
};
std::array<std::uint64_t,4> seed(Fec64Payload const& packet,int level) {
 std::array<std::uint32_t,32> entropy{};entropy[0]=0x41434b;entropy[1]=level;
 for(int i=0;i<30;++i)entropy[i+2]=packet[i];
 std::uint32_t hash=0x43b0d7e5;
 auto mixHash=[&](std::uint32_t x){x^=hash;hash*=0x931e8875u;x*=hash;return x^(x>>16);};
 auto mix=[](std::uint32_t x,std::uint32_t y){auto z=0xca01f9ddu*x-0x4973f715u*y;return z^(z>>16);};
 std::array<std::uint32_t,4> pool{};for(int i=0;i<4;++i)pool[i]=mixHash(entropy[i]);
 for(int src=0;src<4;++src)for(int dst=0;dst<4;++dst)if(src!=dst)pool[dst]=mix(pool[dst],mixHash(pool[src]));
 for(int src=4;src<32;++src)for(int dst=0;dst<4;++dst)pool[dst]=mix(pool[dst],mixHash(entropy[src]));
 std::uint32_t h=0x8b51f9dd;std::array<std::uint32_t,8> words{};
 for(int i=0;i<8;++i){auto value=pool[i%4]^h;h*=0x58f38dedu;value*=h;words[i]=value^(value>>16);}
 std::array<std::uint64_t,4> result{};for(int i=0;i<4;++i)result[i]=words[2*i]|(static_cast<std::uint64_t>(words[2*i+1])<<32);return result;
}
std::array<double,61> taps() {
 std::array<double,61> h{};constexpr double pi=3.14159265358979323846,beta=.35;double power=0.;
 for(int i=0;i<61;++i){double t=(i-30)/5.;h[i]=i==30?1-beta+4*beta/pi:(std::sin(pi*t*(1-beta))+4*beta*t*std::cos(pi*t*(1+beta)))/(pi*t*(1-16*beta*beta*t*t));power+=h[i]*h[i];}
 for(auto& x:h){x/=std::sqrt(power);}
 return h;
}

// A 12 kHz capture need not start on the 1200 Hz envelope clock. At high
// SNR even half a sample of misalignment dominates the residual noise.
// Refine timing only AFTER a valid ACK. Neither score nor acceptance changes.
double alignedProjection(std::vector<std::complex<double>> const& samples,
                         std::size_t start, double frequency,
                         std::vector<double> const& ref, double initial) {
 constexpr double pi=3.14159265358979323846;
 std::array<std::complex<double>,7> correlations{};
 std::complex<double> phase(1.,0.);
 auto step=std::polar(1.,-2*pi*frequency/1200.);
 for(std::size_t i=0;i<ref.size();++i) {
   auto x=samples[start+i]*phase;
   phase*=step;
   for(int j=0;j<7;++j)
     if(i+j>=3 && i+j-3<ref.size()) correlations[j]+=x*ref[i+j-3];
 }
 double const centre=std::norm(correlations[3]);
 double const left=std::norm(correlations[2]),right=std::norm(correlations[4]);
 double const curvature=2*centre-left-right;
 if(!(curvature>0.))return initial;
 // Fit the peak, then interpolate the known reference with a seven-point
 // Lagrange polynomial. Normalise by the actual energy of the shifted pulse.
 double const delta=std::clamp(.5*(right-left)/curvature,-.5,.5);
 std::array<double,7> weight{};
 std::complex<double> dot{};
 for(int j=0;j<7;++j) {
   double w=1.;
   for(int k=0;k<7;++k) if(j!=k) w*=(delta+3-k)/(j-k);
   weight[j]=w;
   dot+=w*correlations[j];
 }
 double norm=0.;
 for(std::size_t i=0;i<ref.size();++i) {
   double x=0.;
   for(int j=0;j<7;++j)
     if(i+j>=3 && i+j-3<ref.size()) x+=weight[j]*ref[i+j-3];
   norm+=x*x;
 }
 return norm>0. ? std::max(initial,std::norm(dot)/norm) : initial;
}
}
std::vector<double> acknowledgementWave(Fec64Payload const& token,int level) {
 static constexpr std::array<int,6> counts{{120,180,300,540,840,1188}};
 if(level<0 || level>=6)throw std::invalid_argument("invalid acknowledgement level");
 auto seq=seed(token,level);Generator g;g.inc={seq[2]<<1 | seq[3]>>63,(seq[3]<<1)|1};g.step();g.state=add(g.state,{seq[0],seq[1]});g.step();
 auto h=taps();std::vector<double> out(counts[level]*5+60,0.);std::uint64_t random=0;
 for(int chip=0;chip<counts[level];++chip){if(chip%2==0)random=g.next();std::uint32_t word=chip%2?random>>32:random;double value=(word>>31)?1.:-1.;for(int i=0;i<61;++i)out[chip*5+i]+=value*h[i];}
 return out;
}
bool acknowledgementDetect(std::vector<std::complex<double>> const& samples, std::size_t maxStart,
                           Fec64Payload const& token,int level,double bandwidthHz,AckDetection* result) {
 if (!result || !std::isfinite(bandwidthHz) || bandwidthHz<=0.) return false;
 auto const ref=acknowledgementWave(token,level); auto const n=ref.size();
 if(samples.size()<n) return false;
 maxStart=std::min(maxStart,samples.size()-n);
 double refPower=0.;for(auto x:ref) refPower+=x*x;
 double best=0.,bestFrequency=0.;std::size_t bestStart=0;
 constexpr double pi=3.14159265358979323846;
 auto score=[&](std::size_t lag,double hz) {
   std::complex<double> sum{},phase(1.,0.);auto step=std::polar(1.,-2*pi*hz/1200.);
   for(std::size_t i=0;i<n;++i){sum+=samples[lag+i]*ref[i]*phase;phase*=step;}
   return std::norm(sum);
 };
 // Cumulative power permits normalisation for each possible position.
 std::vector<double> power(samples.size()+1,0.);
 for(std::size_t i=0;i<samples.size();++i){if(!std::isfinite(samples[i].real())||!std::isfinite(samples[i].imag()))return false;power[i+1]=power[i]+std::norm(samples[i]);}
 auto evaluate=[&](std::size_t lag,double hz){double energy=power[lag+n]-power[lag];if(!(energy>0))return;double v=score(lag,hz)*n/(energy*refPower);if(v>best){best=v;bestStart=lag;bestFrequency=hz;}};
 // All trial starts share the oscillators. Each +/- pair uses conjugate
 // rotations. Tile the time axis to bound scratch space at about 72 KiB
 // even on long ACKs. Keep every time sum and the tie order unchanged.
 constexpr int bins = 28;
 constexpr std::size_t tile = 32, batch = 64;
 using Row = std::array<double,bins>;
 struct Rotations { Row c,s; };
 struct Sums { Row posRe,posIm,negRe,negIm; std::complex<double> dc; };
 std::array<Rotations, tile> rotations;
 std::array<std::complex<double>,bins> steps;
 for (int j=0;j<bins;++j)
   steps[j]=std::polar(1.,-2*pi*((j+1)*.125)/1200.);

 std::vector<Sums> sums;
 for (std::size_t start=0;start<=maxStart;start+=5*batch) {
   sums.assign(std::min(batch,(maxStart-start)/5+1),Sums{});
   std::array<std::complex<double>,bins> phases;
   phases.fill({1.,0.});
   for (std::size_t t=0;t<n;t+=tile) {
     auto count=std::min(n-t,tile);
     for (std::size_t k=0;k<count;++k) {
       for (int j=0;j<bins;++j) {
         rotations[k].c[j]=phases[j].real();
         rotations[k].s[j]=phases[j].imag();
         phases[j]*=steps[j];
       }
     }
     for (std::size_t l=0;l<sums.size();++l) {
       auto const lag=start+5*l;
       if (!(power[lag+n]>power[lag])) continue;
       auto& row=sums[l];
       for (std::size_t k=0;k<count;++k) {
         auto value=samples[lag+t+k]*ref[t+k];
         row.dc+=value;
         auto const& rot=rotations[k];
         for (int j=0;j<bins;++j) {
           double xc=value.real()*rot.c[j], ys=value.imag()*rot.s[j];
           double yc=value.imag()*rot.c[j], xs=value.real()*rot.s[j];
           row.posRe[j]+=xc-ys;
           row.posIm[j]+=yc+xs;
           row.negRe[j]+=xc+ys;
           row.negIm[j]+=yc-xs;
         }
       }
     }
   }
   for (std::size_t l=0;l<sums.size();++l) {
     auto const lag=start+5*l;
     double energy=power[lag+n]-power[lag];
     if (!(energy>0)) continue;
     auto const& row=sums[l];
     auto consider=[&](int bin,std::complex<double> sum) {
       double v=std::norm(sum)*n/(energy*refPower);
       if (v>best) { best=v; bestStart=lag; bestFrequency=bin*.125; }
     };
     for (int j=bins-1;j>=0;--j) consider(-j-1,{row.negRe[j],row.negIm[j]});
     consider(0,row.dc);
     for (int j=0;j<bins;++j) consider(j+1,{row.posRe[j],row.posIm[j]});
   }
 }
 if(best<19.)return false;
 auto coarseStart=bestStart;auto coarseFreq=bestFrequency;
 auto first=coarseStart>4?coarseStart-4:0;auto last=std::min(maxStart,coarseStart+4);
 for(std::size_t lag=first;lag<=last;++lag)evaluate(lag,coarseFreq);
 for(int bin=-25;bin<=25;++bin)evaluate(bestStart,coarseFreq+bin*.005);
 auto energy=power[bestStart+n]-power[bestStart];double samplePower=energy/n;
 auto projection=score(bestStart,bestFrequency)/refPower;
 auto h=taps();double chipPower=0.;std::size_t chips=0;
 for(std::size_t pos=0;pos+60<n;pos+=5){std::complex<double> sum{};for(int j=0;j<61;++j){auto at=pos+j;sum+=samples[bestStart+at]*h[j]*std::polar(1.,-2*pi*bestFrequency*at/1200.);}chipPower+=std::norm(sum);++chips;}
 if(!chips)return false;
 chipPower/=chips;
 double ratio=1200./std::min(1200.,bandwidthHz);double threshold=chipPower>1.5*ratio*samplePower?40.:23.;
 if(!(projection>threshold*std::max(samplePower,chipPower)))return false;
 if(projection>.85*energy)
   projection=alignedProjection(samples,bestStart,bestFrequency,ref,projection);
 double noise=std::max((energy-projection)/(n-1),samplePower*1e-10);
 double signal=(projection-noise)/n;
 if(!(signal>0.) || !(noise>0.))return false;
 // Noise is measured after the caller's filter. Refer it back to the
 // standard 2500 Hz bandwidth before feeding it to the rate controller.
 *result={bestStart,bestFrequency,best,10*std::log10(signal/noise*std::min(1200.,bandwidthHz)/2500.)};return true;
}

}}
