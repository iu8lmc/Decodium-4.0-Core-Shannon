#include "lib/ft2link/FT2LinkHighStream.hpp"
#include "lib/ft2link/FT2LinkFastAudio.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
namespace decodium { namespace ft2link {
void HighAudioStream::clear(){samples_.clear();candidates_.clear();base_=0;narrowScan_=0;wideScan_=0;nextMid_=nextNarrow_=nextWide_=0;}
bool HighAudioStream::push(std::vector<float> const& input,bool wideEnabled,std::vector<HighStreamPacket>* output){
 if(!output)return false;
 for(float x:input)if(!std::isfinite(x))return false;
 auto const initialOutputSize=output->size();
 if(input.size()>std::numeric_limits<std::uint64_t>::max()-base_-samples_.size())return false;
 samples_.insert(samples_.end(),input.begin(),input.end());
 std::uint64_t end=base_+samples_.size();
 auto nextStart=[&](Candidate const& c)->std::uint64_t&{return c.intermediate?nextMid_:(c.wide?nextWide_:nextNarrow_);};
 auto add=[&](Candidate c){auto const start=c.origin+(c.intermediate?c.mid.start*10:(c.fast.start*12000/(c.wide?5400:1200)));
  // A preamble centred on a scan boundary can peak in both adjacent
  // windows. Remember a successful delivery even after erasing it below.
  if(start<nextStart(c))return;
  for(auto const& old:candidates_){auto pos=old.origin+(old.intermediate?old.mid.start*10:(old.fast.start*12000/(old.wide?5400:1200)));if(old.intermediate==c.intermediate && old.wide==c.wide && (pos>start?pos-start:start-pos)<1200)return;}
  candidates_.push_back(c);if(candidates_.size()>16)candidates_.erase(candidates_.begin());};
 // Scan each possible start once. The long preamble is 684 baseband
 // samples on both paths, i.e. 570 ms at 1200 Hz but only 127 ms at
 // 5400 Hz. Waiting for the narrow path would delay wide ACKs. Neither
 // start interval can contain two consecutive frames, even at 1024-QAM.
 auto scan=[&](std::uint64_t& cursor,bool wide){
  auto const step=wide?1800u:3000u; // 150 or 250 ms, aligned to the mixer.
  auto const rate=wide?5400u:1200u;
  auto const preamble=(684u*12000u+rate-1)/rate;
  auto const window=step+preamble+100u; // FIR lookahead in input samples.
  auto const limit=step*rate/12000u-1;
  while(end-cursor>=window){
   auto const offset=static_cast<std::size_t>(cursor-base_);
   std::vector<float> pcm(samples_.begin()+offset,samples_.begin()+offset+window);
   std::vector<std::complex<double>> env;
   if(complexAudioBaseband(pcm,wide,&env)){
    if(!wide){
     MidAcquisition mid{};
     if(midAcquire(env,limit,&mid))add({cursor,false,true,{},mid});
    }
    FastAcquisition fast{};
    if(fastAcquire(env,limit,&fast))add({cursor,wide,false,fast,{}});
   }
   cursor+=step;
  }
 };
 scan(narrowScan_,false);
 if(wideEnabled)scan(wideScan_,true);
 else wideScan_=narrowScan_;
 for(auto it=candidates_.begin();it!=candidates_.end();){
  auto needed=it->intermediate?midFrameSampleCount(it->mid.length,it->mid.level):fastFrameSampleCount(it->fast.bits,it->fast.words);
  auto start=it->intermediate?it->mid.start:it->fast.start;auto rate=it->wide?5400u:1200u;
  auto required=((start+needed)*12000u+rate-1)/rate+250;
  if(it->origin>end || required>end-it->origin){++it;continue;}
  auto offset=static_cast<std::size_t>(it->origin-base_);auto count=static_cast<std::size_t>(required);
  std::vector<float> pcm(samples_.begin()+offset,samples_.begin()+offset+count);std::vector<std::complex<double>> env;std::vector<std::uint8_t> payload;
  bool ok=complexAudioBaseband(pcm,it->wide,&env) && (it->intermediate?midReceiveAcquired(env,it->mid,&payload,nullptr):fastReceiveAcquired(env,it->fast,&payload,nullptr));
  if(ok){
   auto pos=it->origin+start*12000u/rate;
   output->push_back({std::move(payload),it->wide,it->intermediate,pos});
   nextStart(*it)=std::max(nextStart(*it),pos+1200);
  }
  it=candidates_.erase(it);
 }
 std::stable_sort(output->begin()+initialOutputSize,output->end(),[](HighStreamPacket const& a,HighStreamPacket const& b){return a.audioStart<b.audioStart;});
 auto keep=std::min(narrowScan_,wideScan_);for(auto const& c:candidates_)keep=std::min(keep,c.origin);
 auto drop=static_cast<std::size_t>(keep-base_);if(drop){samples_.erase(samples_.begin(),samples_.begin()+drop);base_=keep;}
 return true;
}
}}
