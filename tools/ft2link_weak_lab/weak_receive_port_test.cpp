#include "lib/ft2link/FT2LinkWeakModem.hpp"
#include <cassert>
#include <complex>
using namespace decodium::ft2link;
int main() {
 WeakData data {}; for(int i=0;i<24;++i)data[i]=i;
 std::vector<std::uint8_t> context {'O','P','E','N'};
 auto packet=weakPack(65535,data,context);
 for(int l=0;l<6;++l) for(int r=0;r<2;++r) {
   auto x=weakModulate(packet,l,r);
   std::vector<std::complex<double>> y(35);
   for(auto v:x)y.emplace_back(v*0.6,v*0.8);
   Fec64Payload result {}; result.fill(42);
   assert(weakDecodeChecked(y,35,l,r,context,&result)); assert(packet==result);
   result.fill(42); assert(!weakDecodeChecked(y,35,l,r,{},&result));
   for(auto v:result)assert(v==42);
   assert(!weakDecodeChecked(y,36,l,r,context,&result));
 }
}
