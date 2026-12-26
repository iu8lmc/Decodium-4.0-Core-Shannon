#pragma once
#include "preview10.hpp"
namespace decodium::prime8 {
struct Known11 {float hz,dt; std::array<signed char,77> bits;};
struct Packet11 : PreviewPacket {
  int knownCount{}, skipped{};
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
