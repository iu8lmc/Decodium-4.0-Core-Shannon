#include "lib/ft2link/FT2LinkWeakAudio.hpp"
#include "lib/ft2link/FT2LinkBurstSession.hpp"
#include "lib/ft2link/FT2LinkAck.hpp"
#include <cassert>
#include <cmath>
#include <iostream>
using namespace decodium::ft2link;
int main(){BurstId src{{'T','X','1'}},dst{{'R','X','1'}};std::vector<std::uint8_t> message(33);for(int i=0;i<33;++i)message[i]=i;auto hello=burstHello(65529,src,dst,message);BurstReceiver receiver(src,dst);
for(int stage=0;stage<2;++stage){auto packet=stage?burstData(65529,hello,message,9):hello;auto tx=weakAudioEncode(packet,0,0);std::vector<float> audio(4200);audio.insert(audio.end(),tx.begin(),tx.end());audio.resize(audio.size()+12000);
std::vector<std::uint8_t> context=stage?std::vector<std::uint8_t>{'D','A','T','A'}:std::vector<std::uint8_t>{'O','P','E','N'};if(stage)context.insert(context.end(),hello.begin(),hello.begin()+26);Fec64Payload decoded{};WeakAcquisition acquisition{};assert(weakAudioReceive(audio,12000,context,&decoded,&acquisition));assert(decoded==packet);auto reply=receiver.accept(decoded);assert(reply.accepted);auto expected=burstAckToken(hello,message,stage?33:9);assert(reply.token==expected);
auto ack=weakEnvelopeToAudio(acknowledgementWave(reply.token,0),12000);std::vector<float> ackPcm(1130);ackPcm.insert(ackPcm.end(),ack.begin(),ack.end());ackPcm.resize(ackPcm.size()+12000);auto ackAudio=weakAudioBaseband(ackPcm);AckDetection detected{};assert(acknowledgementDetect(ackAudio,1200,expected,0,1200,&detected));auto wrong=expected;wrong[4]^=1;assert(!acknowledgementDetect(ackAudio,1200,wrong,0,1200,&detected));}
assert(receiver.complete() && receiver.message()==message);std::cout<<"two frames, two confirmed acknowledgements, 33 exact bytes\n";}
