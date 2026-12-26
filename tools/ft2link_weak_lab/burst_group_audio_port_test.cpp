#include "lib/ft2link/FT2LinkFastAudio.hpp"
#include "lib/ft2link/FT2LinkBurstSession.hpp"
#include <cassert>
#include <iostream>
using namespace decodium::ft2link;
int main(){BurstId src{{'T','X','1'}},dst{{'R','X','1'}};for(int mode:{13,14,15}){bool wide=mode>=14;int bits=mode%2?8:6;std::vector<std::uint8_t> data(20000);for(size_t i=0;i<data.size();++i)data[i]=i*197+11;auto hello=burstHello(65529,src,dst,data);BurstReceiver receiver(src,dst);assert(receiver.accept(hello).accepted);size_t pos=9;int groups=0;
 while(pos<data.size()){auto tx=burstSegments(hello,data,pos,mode);std::vector<float> audio(4200);for(auto const& segment:tx){auto wave=fastAudioEncode(segment,bits,wide);audio.insert(audio.end(),wave.begin(),wave.end());}audio.resize(audio.size()+12000);std::vector<std::vector<std::uint8_t>> rx;FastAcquisition a{};
 if(tx.size()>1){auto corrupted=audio;auto firstLength=fastAudioEncode(tx[0],bits,wide).size();auto secondLength=fastAudioEncode(tx[1],bits,wide).size();std::fill(corrupted.begin()+4200+firstLength,corrupted.begin()+4200+firstLength+secondLength,0.f);assert(!fastAudioReceiveGroup(corrupted,12000,wide,&rx,&a));assert(rx.empty());}
 bool ok=fastAudioReceiveGroup(audio,12000,wide,&rx,&a);std::cerr<<mode<<" group="<<groups<<" segments="<<tx.size()<<" ok="<<ok<<std::endl;assert(ok && rx==tx);auto reply=receiver.acceptSegments(rx,wide);assert(reply.accepted);for(auto const& packet:tx)pos+=packet.size()-10;assert(reply.token==burstAckToken(hello,data,pos));++groups;}
 assert(receiver.complete() && receiver.message()==data);std::cout<<"mode="<<mode<<" groups="<<groups<<" bytes="<<data.size()<<std::endl;}}
