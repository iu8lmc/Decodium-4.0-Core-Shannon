#include "lib/ft2link/FT2LinkWeakAudio.hpp"
#include "lib/ft2link/FT2LinkAck.hpp"
#include <cassert>
#include <cmath>
#include <iostream>
#include <random>
using namespace decodium::ft2link;
int main(){std::mt19937 rng(48152);std::normal_distribution<double> gauss;Fec64Payload key{};for(int i=0;i<30;i++)key[i]=i;for(int level=0;level<6;level++){double snrs[]{-11,-14,-17,-20,-22,-24};auto wave=weakEnvelopeToAudio(acknowledgementWave(key,level),12000);double power=0;for(auto x:wave)power+=x*x;power/=wave.size();double sigma=std::sqrt(power*12000./(2*2500.)*std::pow(10.,-snrs[level]/10));int a=0,b=0,falseNoise=0,falseToken=0; double meanSnr=0.; auto wrong=key; wrong[4]^=1;for(int trial=0;trial<20;trial++){std::vector<float> audio(4200+wave.size()+12000);for(auto& x:audio)x=sigma*gauss(rng);auto noise=weakAudioBaseband(audio); AckDetection d{}; falseNoise+=acknowledgementDetect(noise,1200,key,level,700,&d); for(size_t i=0;i<wave.size();i++)audio[4200+i]+=wave[i];auto base=weakAudioBaseband(audio); falseToken+=acknowledgementDetect(base,1200,wrong,level,700,&d);a+=acknowledgementDetect(base,1200,key,level,1200,&d);if(acknowledgementDetect(base,1200,key,level,700,&d)){++b;meanSnr+=d.snrDb;}}std::cout<<level<<" unfilteredAssumption="<<a<<" matchedBandwidth="<<b<<"/20 input_snr="<<snrs[level]<<" measured_snr="<<(meanSnr/b)<<" false_noise="<<falseNoise<<" false_token="<<falseToken<<std::endl; assert(!falseNoise && !falseToken);}}
