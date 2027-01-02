#ifndef DECODIUM_FT2LINK_WEAK_AUDIO_HPP
#define DECODIUM_FT2LINK_WEAK_AUDIO_HPP
#include "lib/ft2link/FT2LinkWeakModem.hpp"
namespace decodium { namespace ft2link {
// Mono 12 kHz PCM in the range [-1,1], carrier centred at 1500 Hz.
std::vector<float> weakEnvelopeToAudio(std::vector<double> const& envelope, int sampleRate = 12000);
std::vector<float> weakAudioEncode(Fec64Payload const& packet, int level, int redundancy, int sampleRate = 12000);
std::vector<std::complex<double>> weakAudioBaseband(std::vector<float> const& audio);
bool weakAudioReceive(std::vector<float> const& audio, std::size_t maxStartSamples,
                      std::vector<std::uint8_t> const& context, Fec64Payload* output,
                      WeakAcquisition* acquisition);
}}
#endif
