#include "lib/ft2link/FT2LinkBurstOutbound.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>
namespace decodium { namespace ft2link {
BurstOutbound::BurstOutbound(std::uint16_t session,BurstId source,BurstId destination,bool wide,bool qam1024)
 :session_(session),source_(source),destination_(destination),wide_(wide),qam1024_(wide && qam1024){}
bool BurstOutbound::begin(std::vector<std::uint8_t> message){
 if((state_!=BurstOutboundState::Idle && state_!=BurstOutboundState::Delivered && state_!=BurstOutboundState::Failed) || message.empty() || message.size()>65535 || nextTransferId_>65535)return false;
 auto sender=std::unique_ptr<BurstSender>(new BurstSender(session_,source_,destination_,std::move(message),wide_,recentMode_,static_cast<int>(nextTransferId_),qam1024_));
 ++nextTransferId_;sender_=std::move(sender);deadlineMs_=0;state_=BurstOutboundState::Ready;return true;
}
bool BurstOutbound::prepare(BurstAttempt* attempt,std::vector<float>* audio,int sampleRate){
 if(!attempt || !audio || !beginPreparation(attempt))return false;
 try {auto samples=burstAttemptAudio(*attempt,sampleRate);if(samples.empty()){finishPreparation(false);return false;}*audio=std::move(samples);return finishPreparation(true);}
 catch(std::invalid_argument const&){finishPreparation(false);return false;}
}
bool BurstOutbound::beginPreparation(BurstAttempt* attempt){
 if(state_!=BurstOutboundState::Ready || !attempt || !sender_)return false;
 BurstAttempt candidate{};if(!sender_->prepare(&candidate))return false;
 *attempt=candidate;attempt_=std::move(candidate);state_=BurstOutboundState::Preparing;return true;
}
bool BurstOutbound::finishPreparation(bool success){
 if(state_!=BurstOutboundState::Preparing)return false;
 state_=success?BurstOutboundState::Queued:BurstOutboundState::Failed;return success;
}
bool BurstOutbound::playbackFinished(std::uint64_t nowMs,std::uint64_t turnaroundAllowanceMs){
 if(state_!=BurstOutboundState::Queued)return false;
 // Include the complete confirmation on air, in addition to switching and scheduling delays.
 auto ack=acknowledgementWave(attempt_.expectedAck,std::max(0,5-attempt_.mode));
 std::uint64_t duration=(ack.size()*1000u+1199u)/1200u;
 auto maximum=std::numeric_limits<std::uint64_t>::max();
 if(turnaroundAllowanceMs>maximum-duration || nowMs>maximum-duration-turnaroundAllowanceMs)deadlineMs_=maximum;
 else deadlineMs_=nowMs+duration+turnaroundAllowanceMs;
 state_=BurstOutboundState::AwaitingAck;return true;
}
void BurstOutbound::retry(){sender_->timeout();deadlineMs_=0;state_=sender_->failed()?BurstOutboundState::Failed:BurstOutboundState::Ready;}
bool BurstOutbound::playbackFailed(){if(state_!=BurstOutboundState::Queued)return false;retry();return true;}
bool BurstOutbound::receiveAck(std::vector<float> const& audio,std::size_t maxStartSamples,AckDetection* detection){
 if(state_!=BurstOutboundState::AwaitingAck || !burstConfirmAudio(sender_.get(),attempt_,audio,maxStartSamples,detection))return false;
 deadlineMs_=0;recentMode_=sender_->chosenMode();state_=sender_->complete()?BurstOutboundState::Delivered:BurstOutboundState::Ready;return true;
}
bool BurstOutbound::confirmDetected(double snrDb){
 if(state_!=BurstOutboundState::AwaitingAck || !sender_->confirm(attempt_.expectedAck,snrDb))return false;
 deadlineMs_=0;recentMode_=sender_->chosenMode();state_=sender_->complete()?BurstOutboundState::Delivered:BurstOutboundState::Ready;return true;
}
bool BurstOutbound::expire(std::uint64_t nowMs){if(state_!=BurstOutboundState::AwaitingAck || nowMs<deadlineMs_)return false;retry();return true;}
}}
