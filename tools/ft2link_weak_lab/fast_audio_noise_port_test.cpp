#include "lib/ft2link/FT2LinkFastAudio.hpp"
#include <cassert>
#include <cmath>
#include <iostream>
#include <random>
using namespace decodium::ft2link;
int main(){std::mt19937 rng(48152);std::normal_distribution<double> normal(0.,1.);for(bool wide:{false,true})for(int bits:{6,8})for(bool echo:{false,true}){std::vector<std::uint8_t> data(4096);for(auto& x:data)x=rng();auto wave=fastAudioEncode(data,bits,wide);double power=0.;for(auto x:wave)power+=x*x;power/=wave.size();double snr=wide?(bits==8?30:24):(bits==8?25:16);int ok=0,bad=0;for(int trial=0;trial<10;++trial){double sigma=std::sqrt(power*12000./(2*2500.)*std::pow(10.,-snr/10));std::vector<float> audio(4200+wave.size()+12000);for(auto& x:audio)x=static_cast<float>(sigma*normal(rng));for(size_t i=0;i<wave.size();i++){audio[4200+i]+=wave[i];if(echo)audio[4200+i+18]+=.23f*wave[i];}std::vector<std::uint8_t> out;FastAcquisition acq{};bool got=fastAudioReceive(audio,12000,wide,&out,&acq);ok+=got&&out==data;bad+=got&&out!=data;}std::cout<<wide<<" "<<bits<<" echo="<<echo<<" snr="<<snr<<" correct="<<ok<<" wrong="<<bad<<"/10"<<std::endl;assert(!bad);}}
