#ifndef DECODIUM_FT2LINK_BURST_AUDIO_HPP
#define DECODIUM_FT2LINK_BURST_AUDIO_HPP
#include "lib/ft2link/FT2LinkBurstSender.hpp"
#include "lib/ft2link/FT2LinkAck.hpp"
#include <memory>
namespace decodium { namespace ft2link {
std::vector<float> burstAttemptAudio(BurstAttempt const& attempt,int sampleRate=48000);
std::vector<float> burstReplyAudio(BurstReply const& reply,int level,int sampleRate=48000);
// Apply uniform headroom and short silent guards before handing audio to TX.
std::vector<float> prepareBurstAudioForTx(std::vector<float> const& audio,int sampleRate);
bool burstConfirmAudio(BurstSender* sender,BurstAttempt const& attempt,std::vector<float> const& audio,std::size_t maxStartSamples,AckDetection* detection);
bool burstReceiveAudio(BurstReceiver* receiver,std::vector<float> const& audio,std::size_t maxStartSamples,bool wide,BurstReply* reply);
// Keeps the preceding transfer long enough to acknowledge late retransmissions.
class BurstInbox {
public:
 BurstInbox(BurstId source,BurstId destination,std::uint16_t session);
 bool receive(std::vector<float> const& audio,std::size_t maxStartSamples,bool wide,BurstReply* reply,std::vector<std::uint8_t>* delivered);
 bool acceptWeakPacket(Fec64Payload const& packet,int level,BurstReply* reply,std::vector<std::uint8_t>* delivered);
 bool acceptHighPacket(std::vector<std::uint8_t> const& packet,bool wide,BurstReply* reply,std::vector<std::uint8_t>* delivered);
 std::vector<std::vector<std::uint8_t>> weakContexts() const;
private:
 BurstId source_,destination_; std::uint16_t session_;
 std::unique_ptr<BurstReceiver> current_,previous_;
 std::vector<std::vector<std::uint8_t>> pendingSegments_; bool pendingWide_ {false};
};
}}
#endif
