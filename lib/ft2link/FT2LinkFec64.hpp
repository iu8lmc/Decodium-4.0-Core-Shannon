#ifndef DECODIUM_FT2LINK_FEC64_HPP
#define DECODIUM_FT2LINK_FEC64_HPP
#include <array>
#include <cstdint>
namespace decodium { namespace ft2link {
using Fec64Payload = std::array<std::uint8_t, 30>;
using Fec64Codeword = std::array<std::uint8_t, 80>;
Fec64Codeword fec64Encode(Fec64Payload const& payload);
using Fec64Scores = std::array<std::array<double, 64>, 80>;
bool fec64Decode(Fec64Scores const& scores, Fec64Payload* output, int maxIterations = 25);
bool fec64Valid(Fec64Codeword const& word);
}}
#endif
