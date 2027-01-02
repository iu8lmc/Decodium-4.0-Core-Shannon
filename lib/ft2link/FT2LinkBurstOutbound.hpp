#ifndef DECODIUM_FT2LINK_BURST_OUTBOUND_HPP
#define DECODIUM_FT2LINK_BURST_OUTBOUND_HPP
#include "lib/ft2link/FT2LinkBurstAudio.hpp"
#include <cstdint>
#include <memory>
namespace decodium { namespace ft2link {
// Called by the session owner, which serialises all methods on one thread.
enum class BurstOutboundState { Idle, Ready, Preparing, Queued, AwaitingAck, Delivered, Failed };
class BurstOutbound {
public:
 BurstOutbound(std::uint16_t session,BurstId source,BurstId destination,bool wide,bool qam1024=false);
 bool begin(std::vector<std::uint8_t> message);
 bool prepare(BurstAttempt* attempt,std::vector<float>* audio,int sampleRate=48000);
 bool beginPreparation(BurstAttempt* attempt);
 bool finishPreparation(bool success);
 // The timeout is armed only after actual playback has finished.
 bool playbackFinished(std::uint64_t nowMs,std::uint64_t turnaroundAllowanceMs);
 bool playbackFailed();
 bool receiveAck(std::vector<float> const& audio,std::size_t maxStartSamples,AckDetection* detection);
 bool confirmDetected(double snrDb);
 BurstAttempt const& currentAttempt() const { return attempt_; }
 bool expire(std::uint64_t nowMs);
 BurstOutboundState state() const { return state_; }
 std::uint64_t deadlineMs() const { return deadlineMs_; }
 std::size_t confirmedBytes() const { return sender_ ? sender_->confirmedBytes() : 0; }
 int chosenMode() const { return sender_ ? sender_->chosenMode() : recentMode_; }
private:
 void retry();
 std::uint16_t session_; BurstId source_,destination_; bool wide_,qam1024_;
 std::uint32_t nextTransferId_ {0}; int recentMode_ {5}; std::uint64_t deadlineMs_ {0};
 BurstOutboundState state_ {BurstOutboundState::Idle};
 std::unique_ptr<BurstSender> sender_; BurstAttempt attempt_ {};
};
}}
#endif
