#include "lib/ft2link/FT2LinkHighStream.hpp"
#include "lib/ft2link/FT2LinkBurstAudio.hpp"
#include <cassert>
#include <iostream>
using namespace decodium::ft2link;
int main(){BurstId src{{'T','X','1'}},dst{{'R','X','1'}};
 for(int mode:{13,15}){bool wide=mode>=14;std::vector<std::uint8_t> message(5000);for(std::size_t i=0;i<message.size();++i)message[i]=i*197+11;
  auto hello=burstHello(123,src,dst,message,0);auto segments=burstSegments(hello,message,9,mode);assert(segments.size()==2);
  BurstInbox inbox(src,dst,123);BurstReply reply{};std::vector<std::uint8_t> delivered;assert(inbox.acceptWeakPacket(hello,0,&reply,&delivered));
  assert(!inbox.acceptHighPacket(segments[1],wide,&reply,&delivered));assert(delivered.empty());
  BurstAttempt attempt{};attempt.mode=mode;attempt.segments=segments;auto wave=burstAttemptAudio(attempt,12000);
  std::vector<float> audio(18000,0);audio.insert(audio.end(),wave.begin(),wave.end());audio.resize(audio.size()+36000,0);
  HighAudioStream stream;int decoded=0,accepted=0;
  for(std::size_t i=0;i<audio.size();i+=6000){auto last=std::min(i+6000,audio.size());std::vector<HighStreamPacket> packets;assert(stream.push(std::vector<float>(audio.begin()+i,audio.begin()+last),wide,&packets));
   for(auto const& packet:packets){++decoded;if(inbox.acceptHighPacket(packet.payload,packet.wide,&reply,&delivered)){++accepted;assert(reply.complete && delivered==message);}}
  }
  assert(decoded==2 && accepted==1);assert(reply.token==burstAckToken(hello,message,message.size()));
  std::cout<<"mode="<<mode<<" group_frames="<<decoded<<" delivered="<<delivered.size()<<std::endl;
 }
}
