#include "lib/ft2link/FT2LinkMidModem.hpp"
#include <cassert>
#include <iostream>
using namespace decodium::ft2link;
int main(){for(int rate:{12000,48000})for(int level=0;level<6;++level){std::vector<std::uint8_t> data(236);for(int i=0;i<236;++i)data[i]=i*197+11;auto wave=midAudioEncode(data,level,rate);std::vector<float> audio(4200);for(size_t i=0;i<wave.size();i+=rate/12000)audio.push_back(wave[i]);audio.resize(audio.size()+12000);std::vector<std::uint8_t> out;MidAcquisition a{};bool ok=midAudioReceive(audio,12000,&out,&a);std::cerr<<rate<<" "<<level<<" "<<ok<<"\n";assert(ok && out==data);}}
