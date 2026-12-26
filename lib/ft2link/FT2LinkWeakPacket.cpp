#include "lib/ft2link/FT2LinkWeakPacket.hpp"
#include <algorithm>
namespace decodium { namespace ft2link { namespace {
std::uint32_t crc32(std::vector<std::uint8_t> const& context, Fec64Payload const& packet) {
 std::uint32_t c=0xffffffffu;
 auto append=[&](std::uint8_t b) { c^=b; for(int i=0;i<8;++i) c=(c>>1)^((c&1u)?0xedb88320u:0u); };
 for(auto b:context) append(b);
 for(int i=0;i<26;++i) append(packet[i]);
 return c^0xffffffffu;
}
}
Fec64Payload weakPack(std::uint16_t sequence, WeakData const& data, std::vector<std::uint8_t> const& context) {
 Fec64Payload packet {}; packet[0]=sequence>>8; packet[1]=sequence&255; std::copy(data.begin(),data.end(),packet.begin()+2);
 auto c=crc32(context,packet); for(int i=0;i<4;++i) packet[26+i]=(c>>(24-8*i))&255; return packet;
}
bool weakCheck(Fec64Payload const& packet, std::vector<std::uint8_t> const& context) {
 auto c=crc32(context,packet); for(int i=0;i<4;++i) if(packet[26+i]!=((c>>(24-8*i))&255)) return false; return true;
}
}}
