#include "lib/ft2link/FT2LinkWeakStream.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
namespace decodium { namespace ft2link {
void WeakAudioStream::clear(){samples_.clear();candidates_.clear();base_=0;shortScan_=0;scan_=0;}
bool WeakAudioStream::push(std::vector<float> const& input,std::vector<std::uint8_t> const& context,std::vector<WeakStreamPacket>* decoded){
 return pushContexts(input,{context},decoded);
}
bool WeakAudioStream::pushContexts(std::vector<float> const& input,std::vector<std::vector<std::uint8_t>> const& contexts,std::vector<WeakStreamPacket>* decoded){
 if(!decoded)return false;
 for(float x:input)if(!std::isfinite(x))return false;
 if(input.size()>std::numeric_limits<std::uint64_t>::max()-base_-samples_.size())return false;
 samples_.insert(samples_.end(),input.begin(),input.end());
 constexpr std::uint64_t step=12000;
 std::uint64_t end=base_+samples_.size();
 // Level 0 takes 3.12 s including its tail, less than the longest preamble.
 // Scan it as soon as its own preamble fits. Both searches still cover
 // each possible start exactly once, with 50 ms of filter headroom.
 auto scanLevels = [&](std::uint64_t& cursor, int first, int last) {
   auto window = step + 10*weakPreambleSampleCount(last,0) + 600;
   while (end - cursor >= window) {
     auto offset = static_cast<std::size_t>(cursor-base_);
     std::vector<float> audio(samples_.begin()+offset,samples_.begin()+offset+window);
     auto envelope = weakAudioBaseband(audio);
     WeakAcquisition found{};
     if (weakAcquireLevels(envelope,step/10-1,first,last,&found)) {
       auto start = cursor + found.start*10;
       auto nearby = std::find_if(candidates_.begin(),candidates_.end(),[&](Candidate const& c) {
         auto distance = c.start > start ? c.start-start : start-c.start;
         return c.acquisition.level == found.level && distance < 2400;
       });
       if (nearby != candidates_.end()) {
         if (nearby->acquisition.score < found.score) *nearby = {start,found};
       } else {
         candidates_.push_back({start,found});
         if (candidates_.size()>8) {
           auto weakest = std::min_element(candidates_.begin(),candidates_.end(),
             [](Candidate const& a,Candidate const& b){return a.acquisition.score<b.acquisition.score;});
           candidates_.erase(weakest);
         }
       }
     }
     cursor += step;
   }
 };
 scanLevels(shortScan_,0,0);
 scanLevels(scan_,1,5);
 for(auto it=candidates_.begin();it!=candidates_.end();){
  std::uint64_t required=weakFrameSampleCount(it->acquisition.level,it->acquisition.redundancy)*10;
  if(it->start>end || required>end-it->start){++it;continue;}
  // Include filter pre-roll while keeping the decimation phase unchanged.
  auto sliceStart=std::max(base_,it->start>=100?it->start-100:0);
  sliceStart-=sliceStart%10;if(sliceStart<base_)sliceStart=base_;
  auto offset=static_cast<std::size_t>(sliceStart-base_);
  auto count=static_cast<std::size_t>(it->start+required-sliceStart);
  std::vector<float> audio(samples_.begin()+offset,samples_.begin()+offset+count);
  auto envelope=weakAudioBaseband(audio);WeakAcquisition local=it->acquisition;local.start=(it->start-sliceStart)/10;
  Fec64Payload packet{};WeakAcquisition refined{};
  for(auto const& context:contexts)if(weakReceiveAcquired(envelope,local,context,&packet,&refined)){decoded->push_back({packet,refined,it->start});break;}
  it=candidates_.erase(it);
 }
 auto keep=scan_;for(auto const& c:candidates_)keep=std::min(keep,c.start>=100?c.start-100:0);
 keep=std::max(base_,keep-keep%10);auto drop=static_cast<std::size_t>(keep-base_);
 if(drop){samples_.erase(samples_.begin(),samples_.begin()+drop);base_=keep;}
 return true;
}
}}
