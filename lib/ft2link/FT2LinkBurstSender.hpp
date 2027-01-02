#ifndef DECODIUM_FT2LINK_BURST_SENDER_HPP
#define DECODIUM_FT2LINK_BURST_SENDER_HPP
#include "lib/ft2link/FT2LinkAdaptiveRate.hpp"
#include "lib/ft2link/FT2LinkBurstSession.hpp"
namespace decodium { namespace ft2link {
struct BurstAttempt {
 int mode {}; int redundancy {}; bool opening {}; std::size_t offset {}; std::size_t bytes {};
 Fec64Payload weakPacket {}; std::vector<std::vector<std::uint8_t>> segments; Fec64Payload expectedAck {};
};
class BurstSender {
public:
 BurstSender(std::uint16_t session,BurstId source,BurstId destination,std::vector<std::uint8_t> message,bool wide,int recentMode=5,int transferId=-1,bool qam1024=false);
 bool prepare(BurstAttempt* attempt);
 bool confirm(Fec64Payload const& token,double snr);
 void timeout();
 bool complete() const { return offset_==message_.size(); }
 bool failed() const { return failed_; }
 std::size_t confirmedBytes() const { return offset_; }
 int chosenMode() const { return rate_.chosen(); }
private:
 std::uint16_t session_;std::vector<std::uint8_t> message_;Fec64Payload hello_;AdaptiveRate rate_;
 std::size_t offset_ {0};int retry_ {0};bool pending_ {false},failed_ {false};BurstAttempt current_ {};
};
}}
#endif
