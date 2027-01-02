#include "lib/ft2link/FT2LinkWeakStream.hpp"
#include <cassert>
#include <chrono>
#include <iostream>
#include <random>
using namespace decodium::ft2link;
int main(){WeakData data{};for(int i=0;i<24;i++)data[i]=i*7;std::vector<std::uint8_t> context{'O','P','E','N'};auto packet=weakPack(123,data,context);
 for(int level=0;level<6;level++){
  auto begin=std::chrono::steady_clock::now();auto wave=weakAudioEncode(packet,level,0,12000);std::vector<float> audio(36000,0);audio.insert(audio.end(),wave.begin(),wave.end());audio.resize(audio.size()+72000,0);
  WeakAudioStream receiver;std::vector<WeakStreamPacket> decoded;std::size_t maximum=0;
  for(std::size_t i=0;i<audio.size();i+=6000){auto last=std::min(i+6000,audio.size());assert(receiver.push(std::vector<float>(audio.begin()+i,audio.begin()+last),context,&decoded));maximum=std::max(maximum,receiver.bufferedSamples());}
  assert(decoded.size()==1 && decoded.front().payload==packet && decoded.front().acquisition.level==level);
  auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-begin).count();
  std::cout<<"level="<<level<<" signal_seconds="<<wave.size()/12000.0<<" max_samples="<<maximum<<" elapsed_ms="<<ms<<'\n';
 }
 // Compare the streamed path with whole-buffer acquisition in seeded AWGN.
 auto wave=weakAudioEncode(packet,5,0,12000);double power=0.;for(float v:wave)power+=v*v;power/=wave.size();
 double sigma=std::sqrt(power*12000./(2*2500.)*std::pow(10.,24./10.));
 std::mt19937 rng(48152);std::normal_distribution<double> normal;
 std::vector<float> noisy(18000+wave.size()+12000);for(float& v:noisy)v=static_cast<float>(sigma*normal(rng));
 for(std::size_t i=0;i<wave.size();++i)noisy[18000+i]+=wave[i];
 Fec64Payload baseline{};WeakAcquisition acquisition{};bool whole=weakAudioReceive(noisy,24000,context,&baseline,&acquisition)&&baseline==packet;
 WeakAudioStream receiver;std::vector<WeakStreamPacket> streamed;
 for(std::size_t i=0;i<noisy.size();i+=6000){auto last=std::min(i+6000,noisy.size());assert(receiver.push(std::vector<float>(noisy.begin()+i,noisy.begin()+last),context,&streamed));}
 bool streaming=streamed.size()==1 && streamed.front().payload==packet;
 std::cout<<"awgn_snr_2500=-24 baseline="<<whole<<" stream="<<streaming<<'\n';assert(whole&&streaming);
}
