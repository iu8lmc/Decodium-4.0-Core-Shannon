#pragma once
#include "Detector/Ft8PrimeCombine.hpp"
namespace decodium::prime8 {
struct Capture10 {
  int count{};
  std::array<Observation,16> peaks{};
};
struct PreviewPacket : Packet { Capture10 extra; };
static_assert(std::is_trivially_copyable_v<PreviewPacket>);
inline thread_local Capture10* active10=nullptr;
struct History10 {
  std::array<Window,2> regular, older;
  std::array<Window,6> coherent;
};
inline void diversity10(PreviewPacket& p, Window const& current, History10& h){
  Window now;
  now.slot=current.slot;
  now.dialHz=current.dialHz;
  now.session=current.session;
  now.samples=current.samples;
  now.misses.assign(p.extra.peaks.begin(),p.extra.peaks.begin()+p.extra.count);
  int budget=64;
  for(int gap:{2,4,6}){
    if(now.slot<gap) continue;
    auto const& old=h.coherent[(now.slot-gap)%6];
    if(old.slot!=now.slot-gap || old.dialHz!=now.dialHz || old.session!=now.session ||
       old.samples==now.samples) continue;
    for(auto const& a:now.misses){
      if(!budget || p.recovered>=int(p.hits.size())) break;
      if(std::any_of(p.hits.begin(),p.hits.begin()+p.recovered,
          [&](Hit const& r){return std::abs(r.frequency-a.hz)<3.f;})) continue;
      for(auto const& b:old.misses){
        if(!nearby(a,b) || std::abs(a.hz-b.hz)>2.f || std::abs(a.dt-b.dt)>.09f) continue;
        --budget;
        Hit hit{};
        if(combine(b,a,hit)){
          p.hits[p.recovered++]=hit;
          break;
        }
        if(!budget) break;
      }
    }
  }
  h.coherent[now.slot%6]=std::move(now);
}
}
