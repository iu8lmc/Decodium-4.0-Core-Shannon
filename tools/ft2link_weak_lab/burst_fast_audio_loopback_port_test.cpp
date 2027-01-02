#include "lib/ft2link/FT2LinkWeakAudio.hpp"
#include "lib/ft2link/FT2LinkBurstSession.hpp"
#include "lib/ft2link/FT2LinkMidModem.hpp"
#include "lib/ft2link/FT2LinkFastAudio.hpp"
#include "lib/ft2link/FT2LinkAck.hpp"
#include <cassert>
#include <iostream>
using namespace decodium::ft2link;
int main(){BurstId src{{'T','X','1'}},dst{{'R','X','1'}};for(int mode=6;mode<=15;++mode){
 std::vector<std::uint8_t> message(200);for(int i=0;i<200;++i)message[i]=i*197+11;auto hello=burstHello(65529,src,dst,message);BurstReceiver receiver(src,dst);
 auto opening=weakAudioEncode(hello,0,0);std::vector<float> audio(4200);audio.insert(audio.end(),opening.begin(),opening.end());audio.resize(audio.size()+12000);Fec64Payload decoded{};WeakAcquisition acquisition{};assert(weakAudioReceive(audio,12000,{'O','P','E','N'},&decoded,&acquisition));assert(receiver.accept(decoded).accepted);
 auto segments=burstSegments(hello,message,9,mode);assert(segments.size()==1);auto segment=segments.front();std::vector<float> wave;bool wide=mode>=14;
 if(mode<12){auto n=segment.size()<=56?56:segment.size()<=116?116:segment.size()<=236?236:960;segment.resize(n,0);wave=midAudioEncode(segment,mode-6);}else wave=fastAudioEncode(segment,mode%2?8:6,wide);
 audio.assign(4200,0);audio.insert(audio.end(),wave.begin(),wave.end());audio.resize(audio.size()+12000);std::vector<std::uint8_t> received;
 if(mode<12){MidAcquisition found{};assert(midAudioReceive(audio,12000,&received,&found));assert(found.level==mode-6);}else{FastAcquisition found{};assert(fastAudioReceive(audio,12000,wide,&received,&found));assert(found.bits==(mode%2?8:6));}
 auto response=receiver.acceptSegments({received},wide);assert(response.accepted&&response.complete&&receiver.message()==message);auto expected=burstAckToken(hello,message,message.size());assert(response.token==expected);
 // Lost confirmation leads to retransmission without duplicate delivery.
 auto repeated=receiver.acceptSegments({received},wide);assert(repeated.accepted&&repeated.duplicate&&repeated.complete);assert(repeated.token==expected);assert(receiver.message()==message);
 auto acknowledgement=weakEnvelopeToAudio(acknowledgementWave(response.token,0),12000);audio.assign(1130,0);audio.insert(audio.end(),acknowledgement.begin(),acknowledgement.end());audio.resize(audio.size()+12000);auto base=weakAudioBaseband(audio);AckDetection detected{};assert(acknowledgementDetect(base,1200,expected,0,1200,&detected));auto wrong=expected;wrong[4]^=1;assert(!acknowledgementDetect(base,1200,wrong,0,1200,&detected));std::cout<<"mode="<<mode<<" bytes="<<message.size()<<" confirmed\n";
}}
