#ifndef DECODIUM_FT2LINK_WEAK_MODEM_HPP
#define DECODIUM_FT2LINK_WEAK_MODEM_HPP
#include "lib/ft2link/FT2LinkWeakPacket.hpp"
#include <vector>
#include <complex>
#include <cstddef>
namespace decodium { namespace ft2link {
// 1200 Hz complex-envelope waveform, real-valued before carrier mixing.
std::vector<double> weakModulate(Fec64Payload const& packet, int level, int redundancy);
// Decode an acquired, carrier-corrected complex baseband burst. The caller
// supplies the preamble start and waveform profile. CRC is checked separately.
bool weakDecodeAcquired(std::vector<std::complex<double>> const& samples, std::size_t start, int level, int redundancy, Fec64Payload* output);
struct WeakAcquisition { std::size_t start {}; int level {}; int redundancy {}; double frequencyHz {}; double score {}; };
// Number of complex samples at 1200 Hz, including pulse-shaping tail.
std::size_t weakFrameSampleCount(int level, int redundancy);
std::size_t weakPreambleSampleCount(int level, int redundancy);
bool weakAcquire(std::vector<std::complex<double>> const& samples, std::size_t maxStart, WeakAcquisition* result);
// Search a contiguous subset of levels when their preambles are ready.
bool weakAcquireLevels(std::vector<std::complex<double>> const& samples, std::size_t maxStart,
                       int firstLevel, int lastLevel, WeakAcquisition* result);
bool weakReceiveAcquired(std::vector<std::complex<double>> const& samples, WeakAcquisition const& acquisition, std::vector<std::uint8_t> const& context, Fec64Payload* output, WeakAcquisition* refined);
bool weakReceive(std::vector<std::complex<double>> const& samples, std::size_t maxStart, std::vector<std::uint8_t> const& context, Fec64Payload* output, WeakAcquisition* acquisition);
// Returns a packet only after its context-bound CRC has been verified.
bool weakDecodeChecked(std::vector<std::complex<double>> const& samples, std::size_t start, int level, int redundancy, std::vector<std::uint8_t> const& context, Fec64Payload* output);
}}
#endif
