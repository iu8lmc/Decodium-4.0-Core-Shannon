#include "lib/ft2link/FT2LinkBurstAudio.hpp"
#include <cassert>
#include <iostream>
using namespace decodium::ft2link;
int main() {
 BurstId src{{'T','X','1'}},dst{{'R','X','1'}};
 std::vector<std::uint8_t> message(200); for(int i=0;i<200;++i)message[i]=i*197+11;
 auto hello=burstHello(123,src,dst,message);
 std::vector<std::uint8_t> packet(hello.begin(),hello.end());packet.insert(packet.end(),message.begin()+9,message.end());
 for (int mode : {6, 12, 14}) {
  BurstReceiver receiver(src,dst,123); BurstAttempt opening{};opening.mode=mode;opening.opening=true;opening.segments={packet};
  auto tx=burstAttemptAudio(opening,12000);std::vector<float> audio(4200);audio.insert(audio.end(),tx.begin(),tx.end());audio.resize(audio.size()+12000);
  BurstReply first{},retry{};assert(burstReceiveAudio(&receiver,audio,12000,mode>=14,&first));assert(first.complete);
  assert(burstReceiveAudio(&receiver,audio,12000,mode>=14,&retry));assert(retry.duplicate&&retry.complete&&retry.token==first.token);assert(receiver.message()==message);
  auto changed=packet;changed[40]^=1;assert(!receiver.acceptFastGreeting(changed).accepted);assert(receiver.message()==message);
  auto foreign=burstHello(124,src,dst,message);std::copy(foreign.begin(),foreign.end(),changed.begin());assert(!receiver.acceptFastGreeting(changed).accepted);assert(receiver.complete());
  std::cout<<"mode="<<mode<<" repeated greeting acknowledged, corrupted and foreign rejected\n";
 }
 BurstReceiver restricted(src,dst,123);auto foreign=burstHello(124,src,dst,message);
 assert(!restricted.accept(foreign).accepted);std::vector<std::uint8_t> fastForeign(foreign.begin(),foreign.end());fastForeign.insert(fastForeign.end(),message.begin()+9,message.end());
 assert(!restricted.acceptFastGreeting(fastForeign).accepted);assert(!restricted.opened());
 auto firstTransfer=burstHello(123,src,dst,message,0);
 auto secondTransfer=burstHello(123,src,dst,message,1);
 assert(firstTransfer!=secondTransfer);
 assert(burstAckToken(firstTransfer,message,9)!=burstAckToken(secondTransfer,message,9));
 BurstReceiver firstReceiver(src,dst,123),secondReceiver(src,dst,123);
 assert(firstReceiver.accept(firstTransfer).accepted);
 assert(secondReceiver.accept(secondTransfer).accepted);
 assert(!firstReceiver.accept(secondTransfer).accepted);
 BurstSender firstSender(123,src,dst,message,false,5,0),secondSender(123,src,dst,message,false,5,1);
 BurstAttempt firstAttempt{},secondAttempt{};assert(firstSender.prepare(&firstAttempt)&&secondSender.prepare(&secondAttempt));
 assert(!secondSender.confirm(firstAttempt.expectedAck,-10.));
 BurstInbox inbox(src,dst,123);std::vector<std::uint8_t> delivered;BurstReply inboxReply{};
 auto makeOpening=[&](Fec64Payload const& header){BurstAttempt attempt{};attempt.mode=6;attempt.opening=true;attempt.segments.emplace_back(header.begin(),header.end());attempt.segments.back().insert(attempt.segments.back().end(),message.begin()+9,message.end());auto wave=burstAttemptAudio(attempt,12000);std::vector<float> audio(4200);audio.insert(audio.end(),wave.begin(),wave.end());audio.resize(audio.size()+12000);return audio;};
 auto firstAudio=makeOpening(firstTransfer),secondAudio=makeOpening(secondTransfer);
 assert(inbox.receive(firstAudio,12000,false,&inboxReply,&delivered)&&delivered==message);
 assert(inbox.receive(firstAudio,12000,false,&inboxReply,&delivered)&&inboxReply.duplicate&&delivered.empty());
 assert(inbox.receive(secondAudio,12000,false,&inboxReply,&delivered)&&delivered==message);
 assert(inbox.receive(firstAudio,12000,false,&inboxReply,&delivered)&&inboxReply.duplicate&&delivered.empty());
 auto skippedAudio=makeOpening(burstHello(123,src,dst,message,3));
 assert(!inbox.receive(skippedAudio,12000,false,&inboxReply,&delivered));
 for(int mode : {0, 5}) {
  BurstReceiver receiver(src,dst,123);BurstAttempt attempt{};attempt.mode=mode;attempt.opening=true;attempt.weakPacket=hello;
  auto tx=burstAttemptAudio(attempt,12000);std::vector<float> audio(4200);audio.insert(audio.end(),tx.begin(),tx.end());audio.resize(audio.size()+12000);
  BurstReply reply{};assert(burstReceiveAudio(&receiver,audio,12000,false,&reply));assert(reply.ackLevel==5-mode);
  std::cout<<"weak mode="<<mode<<" acknowledgement level="<<reply.ackLevel<<'\n';
 }
}
