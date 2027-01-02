#include "lib/ft2link/FT2LinkFastAudio.hpp"
#include <cassert>
#include <iostream>
using namespace decodium::ft2link;
int main(){for(bool wide:{false,true})for(int bits:{6,8})for(int n:{33,960,4096}){std::vector<std::uint8_t> data(n);for(int i=0;i<n;++i)data[i]=i*197+11;auto wave=fastAudioEncode(data,bits,wide);std::vector<float> audio(4200);audio.insert(audio.end(),wave.begin(),wave.end());audio.resize(audio.size()+12000);std::vector<std::uint8_t> out;FastAcquisition a{};bool ok=fastAudioReceive(audio,12000,wide,&out,&a);std::cerr<<wide<<" "<<bits<<" "<<n<<" "<<ok<<"\n";assert(ok && out==data);}}
