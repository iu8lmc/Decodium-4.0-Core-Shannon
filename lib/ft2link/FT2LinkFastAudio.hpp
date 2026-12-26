#ifndef DECODIUM_FT2LINK_FAST_AUDIO_HPP
#define DECODIUM_FT2LINK_FAST_AUDIO_HPP
#include "lib/ft2link/FT2LinkFastModem.hpp"
namespace decodium { namespace ft2link {
std::vector<float> complexEnvelopeToAudio(std::vector<std::complex<double>> const& envelope,bool wide,int sampleRate=12000);
bool complexAudioBaseband(std::vector<float> const& audio,bool wide,std::vector<std::complex<double>>* output);
std::vector<float> fastAudioEncode(std::vector<std::uint8_t> const& payload,int bits,bool wide,int sampleRate=12000);
bool fastAudioReceiveGroup(std::vector<float> const& audio,std::size_t maxStartSamples,bool wide,std::vector<std::vector<std::uint8_t>>* payloads,FastAcquisition* acquisition);
bool fastAudioReceive(std::vector<float> const& audio,std::size_t maxStartSamples,bool wide,std::vector<std::uint8_t>* payload,FastAcquisition* acquisition);
}}
#endif
