#include "lib/ft2link/FT2LinkWeakAudio.hpp"
#include <cmath>
#include <iostream>
#include <random>
using namespace decodium::ft2link;
int main(){std::mt19937 rng(48152);std::normal_distribution<double> normal(0.,1.);WeakData data{};for(int i=0;i<24;i++)data[i]=i;std::vector<std::uint8_t> ctx{'O','P','E','N'};auto p=weakPack(100,data,ctx);auto wave=weakAudioEncode(p,5,0);double power=0.;for(auto x:wave)power+=x*x;power/=wave.size();for(double snr:{-18.,-21.,-24.}){int ok=0;for(int trial=0;trial<20;trial++){double sigma=std::sqrt(power*12000./(2*2500.)*std::pow(10.,-snr/10));std::vector<float> audio(4200+wave.size()+12000);for(auto& x:audio)x=static_cast<float>(sigma*normal(rng));for(size_t i=0;i<wave.size();i++)audio[4200+i]+=wave[i];Fec64Payload out{};WeakAcquisition a{};ok+=weakAudioReceive(audio,12000,ctx,&out,&a)&&out==p;}std::cout<<snr<<" decoded="<<ok<<"/20"<<std::endl;}}
