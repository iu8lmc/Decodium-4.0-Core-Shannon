#include "lib/ft2link/FT2LinkMidModem.hpp"
#include <cassert>
#include <cmath>
#include <iostream>
#include <random>
using namespace decodium::ft2link;
int main(){std::mt19937 rng(48152);std::normal_distribution<double> normal(0.,1.);double snrs[]{-10,-7,-4,0,5,10};for(int level=0;level<6;++level)for(bool echo:{false,true}){std::vector<std::uint8_t> data(236);for(auto& x:data)x=rng();auto wave=midAudioEncode(data,level);double power=0;for(auto x:wave)power+=x*x;power/=wave.size();double sigma=std::sqrt(power*12000./(2*2500.)*std::pow(10.,-snrs[level]/10));int ok=0,bad=0;for(int trial=0;trial<10;++trial){std::vector<float> audio(4200+wave.size()+12000);for(auto& x:audio)x=static_cast<float>(sigma*normal(rng));for(size_t i=0;i<wave.size();i++){audio[4200+i]+=wave[i];if(echo)audio[4200+i+18]+=.23f*wave[i];}std::vector<std::uint8_t> out;MidAcquisition acq{};bool got=midAudioReceive(audio,12000,&out,&acq);ok+=got&&out==data;bad+=got&&out!=data;}std::cout<<level<<" echo="<<echo<<" correct="<<ok<<" wrong="<<bad<<"/10"<<std::endl;assert(!bad);}}
