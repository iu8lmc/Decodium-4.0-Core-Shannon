#include "lib/ft2link/FT2LinkWeakAudio.hpp"
#include <cassert>
#include <vector>
using namespace decodium::ft2link;
int main() {
 WeakData data{};for(int i=0;i<24;++i)data[i]=i;
 std::vector<std::uint8_t> context{'O','P','E','N'};auto packet=weakPack(123,data,context);
 for(int level=0;level<6;++level)for(int rv=0;rv<2;++rv){
   auto tx=weakAudioEncode(packet,level,rv);std::vector<float> audio(4200);audio.insert(audio.end(),tx.begin(),tx.end());audio.resize(audio.size()+12000);
   Fec64Payload out{};WeakAcquisition acquisition{};
   assert(weakAudioReceive(audio,12000,context,&out,&acquisition));assert(out==packet);assert(acquisition.start==420);assert(acquisition.level==level && acquisition.redundancy==rv);
 }
}
