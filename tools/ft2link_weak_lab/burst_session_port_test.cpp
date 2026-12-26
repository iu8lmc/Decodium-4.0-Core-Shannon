#include "lib/ft2link/FT2LinkBurstSession.hpp"
#include <cassert>
#include <string>
using namespace decodium::ft2link;
Fec64Payload fromhex(std::string const& h){Fec64Payload p{};for(size_t i=0;i<30;i++)p[i]=std::stoul(h.substr(i*2,2),nullptr,16);return p;}
int main(){BurstId src{{'T','X','1'}},dst{{'R','X','1'}};std::vector<std::uint8_t> data(33);for(int i=0;i<33;++i)data[i]=i;
 auto h=burstHello(65529,src,dst,data);assert(h==fromhex("fff9a054583152583100210021e4908305000102030405060708d96bf0a5"));
 auto p=burstData(65529,h,data,9);assert(p==fromhex("0003090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20c182096f"));
 BurstReceiver r(src,dst);assert(!r.accept(p).accepted);auto a=r.accept(h);assert(a.accepted&&!a.complete);assert(a.token==fromhex("463341434bfff9a054583152583100210021e49083050009bce143020000"));assert(r.accept(h).duplicate);
 auto other=burstHello(3,src,dst,std::vector<std::uint8_t>(33,42));assert(!r.accept(other).accepted);auto bad=p;bad[3]^=1;assert(!r.accept(bad).accepted);
 auto b=r.accept(p);assert(b.accepted&&b.complete);assert(b.token==fromhex("463341434bfff9a054583152583100210021e49083050021e49083050000"));assert(r.message()==data);assert(r.accept(p).duplicate);
}
