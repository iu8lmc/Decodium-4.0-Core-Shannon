#include "lib/ft2link/FT2LinkWeakPacket.hpp"
#include <cassert>
using namespace decodium::ft2link;
int main() {
 WeakData data {}; for(int i=0;i<24;++i)data[i]=i;
 std::vector<std::uint8_t> context {'O','P','E','N'};
 auto packet=weakPack(65535,data,context);
 assert(packet[26]==0xd0 && packet[27]==0xce && packet[28]==0x70 && packet[29]==0x40);
 assert(weakCheck(packet,context)); assert(!weakCheck(packet));
 for(int i=0;i<30;++i) {auto bad=packet; bad[i]^=1; assert(!weakCheck(bad,context));}
}
