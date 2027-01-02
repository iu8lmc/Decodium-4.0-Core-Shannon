#include "lib/ft2link/FT2LinkWeakAudio.hpp"
#include <cassert>
#include <stdexcept>
using namespace decodium::ft2link;
int main(){WeakData data{};for(int i=0;i<24;i++)data[i]=i;std::vector<std::uint8_t> ctx{'O','P','E','N'};auto p=weakPack(123,data,ctx);for(int l=0;l<6;++l)for(int r=0;r<2;++r){auto wave=weakAudioEncode(p,l,r,48000);std::vector<float> x(4200);for(size_t i=0;i<wave.size();i+=4)x.push_back(wave[i]);x.resize(x.size()+12000);Fec64Payload q{};WeakAcquisition a{};assert(weakAudioReceive(x,12000,ctx,&q,&a));assert(q==p);}bool raised=false;try{weakAudioEncode(p,0,0,44100);}catch(std::invalid_argument const&){raised=true;}assert(raised);}
