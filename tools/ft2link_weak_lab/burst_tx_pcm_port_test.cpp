#include "lib/ft2link/FT2LinkBurstAudio.hpp"
#include "lib/ft2link/FT2LinkWeakAudio.hpp"
#include <cassert>
#include <cmath>
#include <iostream>
using namespace decodium::ft2link;
static std::vector<float> pcm(std::vector<float> const& audio){std::vector<float> result(2400,0);for(float x:audio){assert(std::abs(x)<=.90001f);result.push_back(static_cast<float>(std::lround(x*32767.f))/32767.f);}result.resize(result.size()+12000,0);return result;}
int main(){BurstId src{{'T','X','1'}},dst{{'R','X','1'}};std::vector<std::uint8_t> message(200);for(int i=0;i<200;++i)message[i]=i*197+11;auto hello=burstHello(123,src,dst,message,0);std::size_t oldClip=0;
 for(int mode=0;mode<16;++mode){BurstAttempt attempt{};attempt.mode=mode;attempt.weakPacket=hello;if(mode>=6)attempt.segments=burstSegments(hello,message,9,mode);
  auto raw=burstAttemptAudio(attempt,12000);for(float x:raw)if(std::abs(x)>1)++oldClip;auto guarded=prepareBurstAudioForTx(raw,12000);auto samples=pcm(guarded);
  if(mode==0 || mode==5 || mode==6 || mode==9 || mode==12 || mode==15){BurstReceiver receiver(src,dst,123);if(mode>=6)assert(receiver.accept(hello).accepted);BurstReply reply{};assert(burstReceiveAudio(&receiver,samples,12000,mode>=14,&reply));assert(reply.accepted);if(mode>=6)assert(reply.complete && receiver.message()==message);}
 }
 assert(oldClip>0);
 for(int level=0;level<6;++level){BurstReply reply{};reply.accepted=true;reply.token=hello;auto samples=pcm(prepareBurstAudioForTx(burstReplyAudio(reply,level,12000),12000));auto base=weakAudioBaseband(samples);AckDetection detected{};assert(acknowledgementDetect(base,1200,hello,level,700.,&detected));}
 std::cout<<"all 16 modes and six ACK levels within PCM headroom; original samples clipped="<<oldClip<<"\n";
}
