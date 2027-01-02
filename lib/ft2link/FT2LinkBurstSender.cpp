#include "lib/ft2link/FT2LinkBurstSender.hpp"
#include <algorithm>
#include <cmath>
#include <utility>
namespace decodium { namespace ft2link {
BurstSender::BurstSender(std::uint16_t session,BurstId source,BurstId destination,std::vector<std::uint8_t> message,bool wide,int recentMode,int transferId,bool qam1024)
 :session_(session),message_(std::move(message)),hello_(burstHello(session,source,destination,message_,transferId)),rate_(wide,recentMode,message_.size(),qam1024){}
bool BurstSender::prepare(BurstAttempt* result){
 if(!result || complete() || failed_)return false;
 if(!pending_){
  BurstAttempt next{};next.opening=offset_==0;next.offset=offset_;next.mode=rate_.retryMode(retry_,next.opening);next.redundancy=retry_%2;
  if(next.opening && next.mode>=6){std::vector<std::uint8_t> packet(hello_.begin(),hello_.end());if(message_.size()>9)packet.insert(packet.end(),message_.begin()+9,message_.end());next.segments.push_back(std::move(packet));next.bytes=message_.size();}
  else if(next.mode>=6){next.segments=burstSegments(hello_,message_,offset_,next.mode);for(auto const& p:next.segments)next.bytes+=p.size()-10;}
  else if(next.opening){next.weakPacket=hello_;next.bytes=std::min<std::size_t>(9,message_.size());}
  else {next.weakPacket=burstData(session_,hello_,message_,offset_);next.bytes=std::min<std::size_t>(24,message_.size()-offset_);}
  next.expectedAck=burstAckToken(hello_,message_,offset_+next.bytes);current_=std::move(next);pending_=true;
 }
 *result=current_;return true;
}
bool BurstSender::confirm(Fec64Payload const& token,double snr){
 if(!pending_ || !std::isfinite(snr) || token!=current_.expectedAck)return false;
 rate_.confirmed(snr,current_.mode,retry_,current_.opening);offset_+=current_.bytes;retry_=0;pending_=false;return true;
}
void BurstSender::timeout(){if(!pending_)return;pending_=false;if(++retry_>=4)failed_=true;}
}}
