#ifndef DECODIUM_FT2LINK_BURST_SESSION_HPP
#define DECODIUM_FT2LINK_BURST_SESSION_HPP
#include "lib/ft2link/FT2LinkWeakPacket.hpp"
#include <array>
#include <cstdint>
#include <string>
#include <vector>
namespace decodium { namespace ft2link {
using BurstId = std::array<std::uint8_t,3>;
// Compact identifiers are scoped to a negotiated session. Both complete
// callsigns remain in the handshake; reject an ambiguous pair.
bool burstStationPair(std::string const& localCall,std::string const& remoteCall,BurstId* local,BurstId* remote);
struct BurstReply { bool accepted {false}; bool duplicate {false}; bool complete {false}; Fec64Payload token {}; int ackLevel {0}; };
// Binary kind 0. Compressed formats are rejected until their decoder is ported.
class BurstReceiver {
public:
 BurstReceiver(BurstId source, BurstId destination);
 BurstReceiver(BurstId source, BurstId destination, std::uint16_t expectedSession);
 BurstReply accept(Fec64Payload const& packet);
 BurstReply acceptFastGreeting(std::vector<std::uint8_t> const& packet);
 BurstReply acceptSegments(std::vector<std::vector<std::uint8_t>> const& segments, bool wide);
 std::vector<std::uint8_t> const& message() const { return received_; }
 bool complete() const { return complete_; }
 bool opened() const { return open_; }
 bool hasTransferId() const { return open_ && header_[2]==0xa1; }
 std::uint16_t transferId() const { return static_cast<std::uint16_t>((static_cast<std::uint16_t>(header_[11])<<8)|header_[12]); }
 std::vector<std::uint8_t> weakContext() const;
private:
 BurstReply append(std::size_t offset, std::uint8_t const* data, std::size_t length);
 BurstId source_,destination_; bool hasExpectedSession_ {false}; std::uint16_t expectedSession_ {0}; Fec64Payload header_ {}; std::uint16_t session_ {0};
 std::size_t size_ {0}; std::uint32_t expectedCrc_ {0}; bool open_ {false},complete_ {false};
 std::vector<std::uint8_t> received_;
};
std::vector<std::vector<std::uint8_t>> burstSegments(Fec64Payload const& hello, std::vector<std::uint8_t> const& message, std::size_t offset, int mode);
Fec64Payload burstAckToken(Fec64Payload const& hello, std::vector<std::uint8_t> const& message, std::size_t confirmedBytes);
Fec64Payload burstHello(std::uint16_t session, BurstId source, BurstId destination,
                        std::vector<std::uint8_t> const& message, int transferId = -1);
Fec64Payload burstData(std::uint16_t session, Fec64Payload const& hello,
                       std::vector<std::uint8_t> const& message, std::size_t offset);
}}
#endif
