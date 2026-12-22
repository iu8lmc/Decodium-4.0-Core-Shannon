#ifndef DECODIUM_FT2LINK_WEAK_STREAM_HPP
#define DECODIUM_FT2LINK_WEAK_STREAM_HPP
#include "lib/ft2link/FT2LinkWeakAudio.hpp"
#include <cstdint>
namespace decodium { namespace ft2link {
struct WeakStreamPacket { Fec64Payload payload {}; WeakAcquisition acquisition {}; std::uint64_t audioStart {}; };
// One instance per receive stream; invoke on a worker, not the UI thread.
class WeakAudioStream {
public:
 bool push(std::vector<float> const& samples,std::vector<std::uint8_t> const& context,std::vector<WeakStreamPacket>* decoded);
 bool pushContexts(std::vector<float> const& samples,std::vector<std::vector<std::uint8_t>> const& contexts,std::vector<WeakStreamPacket>* decoded);
 void clear();
 std::size_t bufferedSamples() const { return samples_.size(); }
private:
 struct Candidate {std::uint64_t start;WeakAcquisition acquisition;};
 std::vector<float> samples_;
 std::uint64_t base_ {0}, shortScan_ {0}, scan_ {0};
 std::vector<Candidate> candidates_;
};
}}
#endif
