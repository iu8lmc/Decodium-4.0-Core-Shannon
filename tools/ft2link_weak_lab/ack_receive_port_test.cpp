#include "lib/ft2link/FT2LinkAck.hpp"
#include <cassert>
#include <cmath>
#include <complex>
#include <iostream>
#include <random>
using namespace decodium::ft2link;
int main(){std::mt19937 rng(81544);std::normal_distribution<double> gaussian(0,1);Fec64Payload key{};for(int i=0;i<30;++i)key[i]=i;auto wrong=key;wrong[4]^=1;
 double const snrs[]{-11,-14,-17,-20,-22,-24};for(int level=0;level<6;++level){int ok=0,bad=0,noise=0,strong=0,tone=0;auto wave=acknowledgementWave(key,level);double sigma=std::sqrt(1200./(2*2500.)*std::pow(10.,-snrs[level]/10));for(int t=0;t<10;++t){std::vector<std::complex<double>> x(wave.size()+1500);for(auto& v:x)v={sigma*gaussian(rng),sigma*gaussian(rng)};auto n=x;for(size_t i=0;i<wave.size();++i)x[113+i]+=std::sqrt(5.)*wave[i]*std::polar(1.,.75+2*3.141592653589793*1.37*i/1200.);AckDetection d{};ok+=acknowledgementDetect(x,1200,key,level,1200,&d);bad+=acknowledgementDetect(x,1200,wrong,level,1200,&d);noise+=acknowledgementDetect(n,1200,key,level,1200,&d);
 auto other=acknowledgementWave(wrong,level);auto high=n;for(size_t i=0;i<other.size();++i)high[113+i]+=100.*other[i]*std::polar(1.,.4+2*3.141592653589793*.7*i/1200.);
 strong+=acknowledgementDetect(high,1200,key,level,1200,&d);
 for(size_t i=0;i<n.size();++i)n[i]+=(100.*std::polar(1.,2*3.141592653589793*23.*i/1200.));
 tone+=acknowledgementDetect(n,1200,key,level,1200,&d);}std::cout<<level<<" correct="<<ok<<" wrong="<<bad<<" noise="<<noise<<" strong="<<strong<<" tone="<<tone<<std::endl;assert(!bad&&!noise&&!strong&&!tone);}}
