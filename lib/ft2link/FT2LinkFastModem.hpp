#ifndef DECODIUM_FT2LINK_FAST_MODEM_HPP
#define DECODIUM_FT2LINK_FAST_MODEM_HPP
#include <complex>
#include <cstddef>
#include <cstdint>
#include <vector>
namespace decodium { namespace ft2link {
// 400 baud, 1200 complex samples/s. The same envelope is sent at 1800 baud
// by sampling it at 5400 complex samples/s for the wide channel.
std::vector<std::complex<double>> fastModulate(std::vector<std::uint8_t> const& payload,int bitsPerSymbol);
struct FastAcquisition {std::size_t start {}; int bits {}; int words {}; double frequencyHz {}; double score {};};
bool fastAcquire(std::vector<std::complex<double>> const& samples,std::size_t maxStart,FastAcquisition* acquisition);
std::size_t fastFrameSampleCount(int bits,int words);
bool fastReceiveAcquired(std::vector<std::complex<double>> const& samples,FastAcquisition const& acquisition,std::vector<std::uint8_t>* payload,FastAcquisition* refined);
bool fastReceive(std::vector<std::complex<double>> const& samples,std::size_t maxStart,std::vector<std::uint8_t>* payload,FastAcquisition* acquisition);
// Decode an acquired, carrier-corrected complex frame and validate its CRC.
bool fastDecodeAcquired(std::vector<std::complex<double>> const& samples,std::size_t start,int bitsPerSymbol,int words,std::vector<std::uint8_t>* payload);
}}
#endif
