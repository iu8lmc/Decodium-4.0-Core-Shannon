#pragma once
#include "preview10.hpp"
namespace decodium::prime8 {
struct Known11 {float hz,dt; std::array<signed char,77> bits;};
struct Packet11 : PreviewPacket {
  int knownCount{}, skipped{};
  bool boost{};
  int profile{};
  int residualCount{};
  std::array<Candidate,12> residualAttempts{};
  std::array<float,180000> residual{};
  template<class IsKnown>
  void selectMisses(Queue& q,int lo,int hi,IsKnown knownSignal, bool rankPilots=false) {
    std::stable_sort(q.misses.begin(),q.misses.end(),[](auto const& a,auto const& b){
      return a.matches!=b.matches ? a.matches>b.matches : a.values[2]>b.values[2];
    });
    const int limit=boost ? int(attempts.size()) : 48;
    const bool sic=boost && q.residual.size()==residual.size() && !q.removedHz.empty();
    for(auto const& m:q.misses){
      const auto& c=m.values;
      if(c[0]<lo || c[0]>hi || std::abs(c[1])>=10) continue;
      auto duplicate=[&](auto const& a){
        return std::abs(a.values[0]-c[0])<2.f && std::abs(a.values[1]-c[1])<.16f;
      };
      if(sic && residualCount<int(residualAttempts.size()) && m.matches>=12 &&
         std::any_of(q.removedHz.begin(),q.removedHz.end(),[&](float f){
           float gap=std::abs(f-c[0]); return gap>=1.5f && gap<=25.f;
         }) && !std::any_of(residualAttempts.begin(),residualAttempts.begin()+residualCount,duplicate))
        residualAttempts[residualCount++]=m;
      float radius=boost && m.matches>=14 ? 1.5f : 3.f;
      if(count<limit && !knownSignal(c[0],radius) &&
         !std::any_of(attempts.begin(),attempts.begin()+count,duplicate)) attempts[count++]=m;
      if(count==limit && (!sic || residualCount==int(residualAttempts.size()))) break;
    }
    // Retain the strongest legacy candidates and the exact SIC shortlist.
    // Refill only the remaining positions, including previously excluded ranks.
    if(boost && rankPilots && count>32){
      auto ranked=q.misses;
      std::stable_sort(ranked.begin(),ranked.end(),[](auto const& a,auto const& b){
        return a.matches+a.pilotScore > b.matches+b.pilotScore;
      });
      const auto baseline=attempts;
      const int original=count;
      count=32;
      for(const auto& m:ranked){
        const auto& c=m.values;
        if(c[0]<lo || c[0]>hi || std::abs(c[1])>=10 ||
           knownSignal(c[0],m.matches>=14 ? 1.5f : 3.f)) continue;
        if(std::any_of(attempts.begin(),attempts.begin()+count,[&](auto const& a){
          return std::abs(a.values[0]-c[0])<2.f && std::abs(a.values[1]-c[1])<.16f;
        })) continue;
        attempts[count++]=m;
        if(count==original) break;
      }
      if(count<original){ attempts=baseline; count=original; }
    }
    if(residualCount) std::copy(q.residual.begin(),q.residual.end(),residual.begin());
  }
  std::array<Known11,200> known{};
  void remember(float hz,float dt,const signed char* bits){
    if(knownCount>=int(known.size()) || !std::isfinite(hz) || !std::isfinite(dt))return;
    if(!std::all_of(bits,bits+77,[](auto x){return x==0 || x==1;}) ||
       std::none_of(bits,bits+77,[](auto x){return x==1;}))return;
    auto& k=known[knownCount++];
    k.hz=hz;k.dt=dt;
    std::copy_n(bits,77,k.bits.begin());
  }
};
static_assert(std::is_trivially_copyable_v<Packet11>);
inline thread_local Packet11* checking11=nullptr;
}
