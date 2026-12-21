#ifndef DECODIUM_FT2LINK_FAST_FEC_HPP
#define DECODIUM_FT2LINK_FAST_FEC_HPP
#include <cstddef>
#include <cstdint>
#include <vector>
namespace decodium { namespace ft2link {
int fastFecWords(std::size_t bytes);
std::vector<std::uint8_t> fastFecEncode(std::vector<std::uint8_t> const& payload);
bool fastFecDecode(std::vector<float> const& likelihoods, std::vector<std::uint8_t>* payload, int maxIterations=18);
}}
#endif
