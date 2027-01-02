#ifndef DECODIUM_FT2LINK_HIGH_STREAM_HPP
#define DECODIUM_FT2LINK_HIGH_STREAM_HPP
#include "lib/ft2link/FT2LinkFastModem.hpp"
#include "lib/ft2link/FT2LinkMidModem.hpp"
namespace decodium { namespace ft2link {
struct HighStreamPacket { std::vector<std::uint8_t> payload; bool wide {false}; bool intermediate {false}; std::uint64_t audioStart {0}; };
// One instance per PCM stream, called exclusively on a decode worker.
class HighAudioStream {
public:
 bool push(std::vector<float> const& samples,bool wideEnabled,std::vector<HighStreamPacket>* output);
 void clear();
 std::size_t bufferedSamples() const { return samples_.size(); }
private:
 struct Candidate {std::uint64_t origin; bool wide; bool intermediate; FastAcquisition fast; MidAcquisition mid;};
 std::vector<float> samples_;
 std::uint64_t base_ {0},narrowScan_ {0},wideScan_ {0};
 std::uint64_t nextMid_ {0},nextNarrow_ {0},nextWide_ {0};
 std::vector<Candidate> candidates_;
};
}}
#endif
