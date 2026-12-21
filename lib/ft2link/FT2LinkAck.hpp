#ifndef DECODIUM_FT2LINK_ACK_HPP
#define DECODIUM_FT2LINK_ACK_HPP
#include "lib/ft2link/FT2LinkFec64.hpp"
#include <vector>
#include <complex>
#include <cstddef>
namespace decodium { namespace ft2link {
// Pulse-shaped 1200 Hz baseband confirmation, keyed by a full token.
std::vector<double> acknowledgementWave(Fec64Payload const& token, int level);
struct AckDetection {std::size_t start {}; double frequencyHz {}; double score {}; double snrDb {};};
bool acknowledgementDetect(std::vector<std::complex<double>> const& samples, std::size_t maxStart, Fec64Payload const& token, int level, double bandwidthHz, AckDetection* result);
}}
#endif
