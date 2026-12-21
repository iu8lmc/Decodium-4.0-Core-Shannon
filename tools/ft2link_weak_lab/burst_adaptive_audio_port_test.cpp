#include "lib/ft2link/FT2LinkBurstAudio.hpp"
#include <cassert>
#include <iostream>
using namespace decodium::ft2link;
int main(){BurstId src{{'T','X','1'}},dst{{'R','X','1'}};for(bool wide:{false,true}){std::vector<std::uint8_t> message(200);for(int i=0;i<200;++i)message[i]=i*197+11;BurstSender sender(65529,src,dst,message,wide);BurstReceiver receiver(src,dst);int turns=0;bool lost=false;
 while(!sender.complete()){BurstAttempt a{};assert(sender.prepare(&a));auto tx=burstAttemptAudio(a,12000);std::vector<float> audio(4200);audio.insert(audio.end(),tx.begin(),tx.end());audio.resize(audio.size()+12000);BurstReply reply{};bool got=burstReceiveAudio(&receiver,audio,12000,wide,&reply);std::cerr<<"wide="<<wide<<" mode="<<a.mode<<" opening="<<a.opening<<" got="<<got<<std::endl;assert(got && reply.accepted);
 if(turns==1&&!lost){sender.timeout();lost=true;continue;}
 auto ack=burstReplyAudio(reply,std::max(0,5-a.mode),12000);audio.assign(1130,0);audio.insert(audio.end(),ack.begin(),ack.end());audio.resize(audio.size()+12000);AckDetection detected{};assert(burstConfirmAudio(&sender,a,audio,12000,&detected));assert(++turns<10);}
 assert(!sender.failed()&&receiver.complete()&&receiver.message()==message&&lost);std::cout<<"wide="<<wide<<" exact_bytes="<<message.size()<<" confirmed_turns="<<turns<<std::endl;}}
