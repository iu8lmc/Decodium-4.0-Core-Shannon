#include "lib/ft2link/FT2LinkWeakStream.hpp"
#include "lib/ft2link/FT2LinkBurstAudio.hpp"
#include <cassert>
#include <iostream>
using namespace decodium::ft2link;
int main(){BurstId src{{'T','X','1'}},dst{{'R','X','1'}};std::vector<std::uint8_t> message(33);for(int i=0;i<33;++i)message[i]=i+1;
 BurstInbox inbox(src,dst,123);WeakAudioStream stream;auto hello=burstHello(123,src,dst,message,0);auto data=burstData(123,hello,message,9);int deliveredCount=0,accepted=0,duplicates=0;
 auto feed=[&](Fec64Payload const& packet){auto wave=weakAudioEncode(packet,0,0,12000);std::vector<float> audio(2400);audio.insert(audio.end(),wave.begin(),wave.end());audio.resize(audio.size()+72000,0);
  for(std::size_t offset=0;offset<audio.size();offset+=6000){auto last=std::min(offset+6000,audio.size());std::vector<WeakStreamPacket> packets;assert(stream.pushContexts(std::vector<float>(audio.begin()+offset,audio.begin()+last),inbox.weakContexts(),&packets));
   for(auto const& p:packets){BurstReply reply{};std::vector<std::uint8_t> delivered;if(inbox.acceptWeakPacket(p.payload,p.acquisition.level,&reply,&delivered)){++accepted;if(reply.duplicate)++duplicates;if(!delivered.empty()){assert(delivered==message);++deliveredCount;}}}
  }};
 feed(hello);feed(hello);feed(data);feed(data);
 assert(accepted==4 && duplicates==2 && deliveredCount==1);
 auto hello2=burstHello(123,src,dst,message,1);auto data2=burstData(123,hello2,message,9);feed(hello2);feed(data2);assert(deliveredCount==2);
 std::cout<<"two messages delivered; retransmissions acknowledged without duplicate delivery\n";
}
