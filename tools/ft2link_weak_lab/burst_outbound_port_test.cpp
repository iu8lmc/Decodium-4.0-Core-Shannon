#include "lib/ft2link/FT2LinkBurstOutbound.hpp"
#include <cassert>
#include <iostream>
using namespace decodium::ft2link;
static std::vector<float> surround(std::vector<float> const& signal) {std::vector<float> a(4200);a.insert(a.end(),signal.begin(),signal.end());a.resize(a.size()+12000);return a;}
int main(){
 BurstId src{},dst{},reverseSource{},reverseDest{};
 assert(burstStationPair(" 9h1sr ","K1ABC/P",&src,&dst));
 assert(burstStationPair("k1abc/p","9H1SR",&reverseSource,&reverseDest));
 assert(src==reverseDest&&dst==reverseSource);
 assert(!burstStationPair("9H1SR","9h1sr",&reverseSource,&reverseDest));
 assert(!burstStationPair("9H1SR","INVALID CALL",&reverseSource,&reverseDest));
 // Different full calls that share the 24-bit identifier must not form a pair.
 assert(!burstStationPair("K41819","K58822",&reverseSource,&reverseDest));
 BurstOutbound sender(123,src,dst,false);BurstInbox receiver(src,dst,123);
 std::vector<std::uint8_t> message(33);for(int i=0;i<33;++i)message[i]=i+1;
 assert(sender.begin(message));assert(!sender.begin(message));BurstAttempt attempt{};std::vector<float> audio;
 assert(sender.prepare(&attempt,&audio,12000));assert(sender.state()==BurstOutboundState::Queued);
 assert(!sender.expire(100000000));assert(sender.deadlineMs()==0);assert(sender.playbackFinished(1000,1500));
 assert(sender.state()==BurstOutboundState::AwaitingAck);auto deadline=sender.deadlineMs();assert(deadline>2500);assert(!sender.expire(deadline-1));
 BurstReply reply{};std::vector<std::uint8_t> received;assert(receiver.receive(surround(audio),12000,false,&reply,&received));
 // Lose the first confirmation. The sender waits for the full deadline.
 assert(sender.expire(deadline));assert(sender.state()==BurstOutboundState::Ready);
 int iterations=0;while(sender.state()!=BurstOutboundState::Delivered){
  assert(sender.prepare(&attempt,&audio,12000));assert(sender.playbackFinished(10000+iterations*20000,1500));
  assert(receiver.receive(surround(audio),12000,false,&reply,&received));
  auto ack=surround(burstReplyAudio(reply,reply.ackLevel,12000));AckDetection d{};
  assert(sender.receiveAck(ack,12000,&d));assert(++iterations<10);
 }
 assert(sender.confirmedBytes()==message.size());assert(received==message);
 // The next identical message has its own transfer identity.
 assert(sender.begin(message));assert(sender.prepare(&attempt,&audio,12000));assert(sender.playbackFinished(90000,1500));
 assert(receiver.receive(surround(audio),12000,false,&reply,&received));assert(!reply.duplicate);
 while(sender.state()!=BurstOutboundState::Delivered){
  auto ack=surround(burstReplyAudio(reply,reply.ackLevel,12000));AckDetection d{};assert(sender.receiveAck(ack,12000,&d));
  if(sender.state()==BurstOutboundState::Delivered)break;
  assert(sender.prepare(&attempt,&audio,12000));assert(sender.playbackFinished(100000+iterations++*20000,1500));
  assert(receiver.receive(surround(audio),12000,false,&reply,&received));assert(iterations<20);
 }
 assert(received==message);std::cout<<"Two messages delivered; lost confirmation retried after playback deadline\n";
}
