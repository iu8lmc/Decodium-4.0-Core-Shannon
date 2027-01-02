#ifndef DECODIUM_FT2LINK_WEAK_PACKET_HPP
#define DECODIUM_FT2LINK_WEAK_PACKET_HPP
#include "lib/ft2link/FT2LinkFec64.hpp"
#include <array>
#include <cstdint>
#include <vector>
namespace decodium { namespace ft2link {
using WeakData = std::array<std::uint8_t,24>;
Fec64Payload weakPack(std::uint16_t sequence, WeakData const& data, std::vector<std::uint8_t> const& context = {});
bool weakCheck(Fec64Payload const& packet, std::vector<std::uint8_t> const& context = {});
}}
#endif
