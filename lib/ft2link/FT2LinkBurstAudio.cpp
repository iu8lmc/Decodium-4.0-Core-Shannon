#include "lib/ft2link/FT2LinkBurstAudio.hpp"
#include "lib/ft2link/FT2LinkWeakAudio.hpp"
#include "lib/ft2link/FT2LinkMidModem.hpp"
#include "lib/ft2link/FT2LinkFastAudio.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace decodium { namespace ft2link {
std::vector<float> burstAttemptAudio(BurstAttempt const& attempt,int sampleRate){
 if(attempt.mode<0 || attempt.mode>16)throw std::invalid_argument("invalid FT2-Link mode");
 if(attempt.mode<6)return weakAudioEncode(attempt.weakPacket,5-attempt.mode,attempt.redundancy,sampleRate);
 if(attempt.segments.empty())throw std::invalid_argument("missing FT2-Link segments");
 std::vector<std::complex<double>> waveform;
 for(auto segment:attempt.segments){std::vector<std::complex<double>> frame;
  if(attempt.mode<12){auto n=segment.size()<=56?56u:segment.size()<=116?116u:segment.size()<=236?236u:960u;if(segment.size()>n)throw std::invalid_argument("intermediate frame too large");segment.resize(n,0);frame=midModulate(segment,attempt.mode-6);}
  else frame=fastModulate(segment,attempt.mode==16?10:attempt.mode%2?8:6);
  waveform.insert(waveform.end(),frame.begin(),frame.end());
 }
 return complexEnvelopeToAudio(waveform,attempt.mode>=14,sampleRate);
}
std::vector<float> burstReplyAudio(BurstReply const& reply,int level,int sampleRate){
 if(!reply.accepted)throw std::invalid_argument("cannot confirm unaccepted data");
 return weakEnvelopeToAudio(acknowledgementWave(reply.token,level),sampleRate);
}
std::vector<float> prepareBurstAudioForTx(std::vector<float> const& audio,int sampleRate){
 if(audio.empty() || (sampleRate!=12000 && sampleRate!=48000))throw std::invalid_argument("invalid FT2-Link TX audio");
 double peak=0.;for(float value:audio){if(!std::isfinite(value))throw std::invalid_argument("non-finite FT2-Link TX audio");peak=std::max(peak,std::abs(static_cast<double>(value)));}
 if(!(peak>1.e-12))throw std::invalid_argument("silent FT2-Link TX audio");
 float const gain=static_cast<float>(std::min(1.,.90/peak));std::size_t const guard=static_cast<std::size_t>(sampleRate)*120/1000;
 std::vector<float> result;result.reserve(audio.size()+2*guard);result.insert(result.end(),guard,0.f);
 for(float value:audio){result.push_back(value*gain);}
 result.insert(result.end(),guard,0.f);
 return result;
}
bool burstConfirmAudio(BurstSender* sender,BurstAttempt const& attempt,std::vector<float> const& audio,std::size_t maxStartSamples,AckDetection* detection){
 if(!sender || audio.empty() || attempt.mode<0 || attempt.mode>16)return false;
 // weakAudioBaseband applies a 350 Hz low-pass to the complex envelope.
 // Its two-sided noise bandwidth is approximately 700 Hz, not 1200 Hz.
 try {auto base=weakAudioBaseband(audio);AckDetection candidate{};if(!acknowledgementDetect(base,maxStartSamples/10,attempt.expectedAck,std::max(0,5-attempt.mode),700.,&candidate))return false;if(!sender->confirm(attempt.expectedAck,candidate.snrDb))return false;if(detection)*detection=candidate;return true;}catch(std::invalid_argument const&){return false;}
}
bool burstReceiveAudio(BurstReceiver* receiver,std::vector<float> const& audio,std::size_t maxStartSamples,bool wide,BurstReply* reply){
 if(!receiver || !reply || audio.empty())return false;
 auto acceptFast=[&](bool isWide){std::vector<std::vector<std::uint8_t>> group;FastAcquisition acq{};BurstReply candidate{};
  if(receiver->opened() && fastAudioReceiveGroup(audio,maxStartSamples,isWide,&group,&acq))candidate=receiver->acceptSegments(group,isWide);
  if(!candidate.accepted){std::vector<std::uint8_t> packet;if(fastAudioReceive(audio,maxStartSamples,isWide,&packet,&acq))candidate=receiver->acceptFastGreeting(packet);}
  if(candidate.accepted){*reply=candidate;return true;}return false;};
 if(wide && acceptFast(true))return true;
 if(acceptFast(false))return true;
 std::vector<std::uint8_t> middle;MidAcquisition mid{};if(midAudioReceive(audio,maxStartSamples,&middle,&mid)){auto candidate=receiver->opened()?receiver->acceptSegments({middle},false):BurstReply{};if(!candidate.accepted)candidate=receiver->acceptFastGreeting(middle);if(candidate.accepted){*reply=candidate;return true;}}
 Fec64Payload packet{};WeakAcquisition weak{};auto context=receiver->weakContext();bool decoded=weakAudioReceive(audio,maxStartSamples,context,&packet,&weak);
 // A lost initial ACK may make the sender repeat the original greeting.
 if(!decoded && receiver->opened())decoded=weakAudioReceive(audio,maxStartSamples,{'O','P','E','N'},&packet,&weak);
 if(!decoded)return false;
 auto candidate=receiver->accept(packet);
 if(!candidate.accepted)return false;
 candidate.ackLevel=weak.level;
 *reply=candidate;
 return true;
}
BurstInbox::BurstInbox(BurstId source,BurstId destination,std::uint16_t session)
 :source_(source),destination_(destination),session_(session),current_(new BurstReceiver(source,destination,session)){}
std::vector<std::vector<std::uint8_t>> BurstInbox::weakContexts() const {
 std::vector<std::vector<std::uint8_t>> contexts{current_->weakContext()};
 if(previous_){auto context=previous_->weakContext();if(std::find(contexts.begin(),contexts.end(),context)==contexts.end())contexts.push_back(std::move(context));}
 std::vector<std::uint8_t> opening{'O','P','E','N'};if(std::find(contexts.begin(),contexts.end(),opening)==contexts.end())contexts.push_back(std::move(opening));return contexts;
}
bool BurstInbox::acceptWeakPacket(Fec64Payload const& packet,int level,BurstReply* reply,std::vector<std::uint8_t>* delivered){
 if(!reply || !delivered || level<0 || level>5)return false;
 delivered->clear();
 auto candidate=current_->accept(packet);
 if(candidate.accepted){
  if(!current_->hasTransferId()){current_.reset(new BurstReceiver(source_,destination_,session_));return false;}
  pendingSegments_.clear();
  candidate.ackLevel=level;
  if(candidate.complete && !candidate.duplicate)*delivered=current_->message();
  *reply=candidate;
  return true;
 }
 if(previous_){candidate=previous_->accept(packet);if(candidate.accepted){candidate.ackLevel=level;*reply=candidate;return true;}}
 if(!current_->complete() || !current_->hasTransferId() || current_->transferId()==65535)return false;
 std::unique_ptr<BurstReceiver> next(new BurstReceiver(source_,destination_,session_));candidate=next->accept(packet);
 if(!candidate.accepted || !next->hasTransferId() || next->transferId()!=current_->transferId()+1)return false;
 previous_=std::move(current_);current_=std::move(next);pendingSegments_.clear();candidate.ackLevel=level;
 if(candidate.complete && !candidate.duplicate)*delivered=current_->message();
 *reply=candidate;
 return true;
}
bool BurstInbox::acceptHighPacket(std::vector<std::uint8_t> const& packet,bool wide,BurstReply* reply,std::vector<std::uint8_t>* delivered){
 if(!reply || !delivered)return false;
 delivered->clear();
 auto candidate=current_->acceptFastGreeting(packet);
 if(candidate.accepted){
  if(!current_->hasTransferId()){current_.reset(new BurstReceiver(source_,destination_,session_));return false;}
  pendingSegments_.clear();
  if(candidate.complete && !candidate.duplicate)*delivered=current_->message();
  *reply=candidate;
  return true;
 }
 if(previous_){candidate=previous_->acceptFastGreeting(packet);if(candidate.accepted){*reply=candidate;return true;}}
 if(current_->complete() && current_->hasTransferId() && current_->transferId()!=65535){
  std::unique_ptr<BurstReceiver> next(new BurstReceiver(source_,destination_,session_));candidate=next->acceptFastGreeting(packet);
  if(candidate.accepted && next->hasTransferId() && next->transferId()==current_->transferId()+1){
   previous_=std::move(current_);
   current_=std::move(next);
   pendingSegments_.clear();
   if(candidate.complete && !candidate.duplicate)*delivered=current_->message();
   *reply=candidate;
   return true;
  }
 }
 if(!current_->opened() || packet.size()<10)return false;
 auto count=packet[9];auto mode=packet[8];
 if(mode<6 || mode>16 || (mode>=14)!=wide || count==0 || count>5)return false;
 if(!pendingSegments_.empty() && (pendingWide_!=wide || pendingSegments_.front()[8]!=mode || pendingSegments_.back()[9]!=count+1))pendingSegments_.clear();
 if(pendingSegments_.empty())pendingWide_=wide;
 pendingSegments_.push_back(packet);
 if(count!=1)return false;
 candidate=current_->acceptSegments(pendingSegments_,wide);
 if(!candidate.accepted && previous_)candidate=previous_->acceptSegments(pendingSegments_,wide);
 pendingSegments_.clear();
 if(!candidate.accepted)return false;
 if(candidate.complete && !candidate.duplicate)*delivered=current_->message();
 *reply=candidate;return true;
}
bool BurstInbox::receive(std::vector<float> const& audio,std::size_t maxStartSamples,bool wide,BurstReply* reply,std::vector<std::uint8_t>* delivered){
 if(!reply || !delivered)return false;
 delivered->clear();BurstReply candidate{};
 if(burstReceiveAudio(current_.get(),audio,maxStartSamples,wide,&candidate)){
  if(!current_->hasTransferId()){current_.reset(new BurstReceiver(source_,destination_,session_));return false;}
  if(candidate.complete && !candidate.duplicate)*delivered=current_->message();
  *reply=candidate;return true;
 }
 if(previous_ && burstReceiveAudio(previous_.get(),audio,maxStartSamples,wide,&candidate)){
  *reply=candidate;return true;
 }
 if(!current_->complete() || !current_->hasTransferId() || current_->transferId()==65535)return false;
 std::unique_ptr<BurstReceiver> next(new BurstReceiver(source_,destination_,session_));
 if(!burstReceiveAudio(next.get(),audio,maxStartSamples,wide,&candidate) || !next->hasTransferId() || next->transferId()!=current_->transferId()+1)return false;
 previous_=std::move(current_);current_=std::move(next);
 if(candidate.complete && !candidate.duplicate)*delivered=current_->message();
 *reply=candidate;return true;
}
}}
