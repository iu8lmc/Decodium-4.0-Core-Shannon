#ifndef DECODIUM_FT2LINK_MID_MODEM_HPP
#define DECODIUM_FT2LINK_MID_MODEM_HPP
#include <complex>
#include <cstddef>
#include <cstdint>
#include <vector>
namespace decodium { namespace ft2link {
// Pulse-shaped complex baseband at 1200 samples/s and 400 symbols/s.
std::vector<std::complex<double>> midModulate(std::vector<std::uint8_t> const& payload,int level);
struct MidAcquisition {std::size_t start {}; std::size_t length {}; int level {}; double frequencyHz {}; double score {};};
bool midAcquire(std::vector<std::complex<double>> const& samples,std::size_t maxStart,MidAcquisition* acquisition);
std::size_t midFrameSampleCount(std::size_t length,int level);
bool midReceiveAcquired(std::vector<std::complex<double>> const& samples,MidAcquisition const& acquisition,std::vector<std::uint8_t>* payload,MidAcquisition* refined);
bool midReceive(std::vector<std::complex<double>> const& samples,std::size_t maxStart,std::vector<std::uint8_t>* payload,MidAcquisition* acquisition);
std::vector<float> midAudioEncode(std::vector<std::uint8_t> const& payload,int level,int sampleRate=12000);
bool midAudioReceive(std::vector<float> const& audio,std::size_t maxStartSamples,std::vector<std::uint8_t>* payload,MidAcquisition* acquisition);
// Decode an acquired, carrier-corrected frame and validate its CRC.
bool midDecodeAcquired(std::vector<std::complex<double>> const& samples,std::size_t start,std::size_t length,int level,std::vector<std::uint8_t>* payload);
}}
#endif
