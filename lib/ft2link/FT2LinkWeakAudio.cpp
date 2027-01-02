#include "lib/ft2link/FT2LinkWeakAudio.hpp"
#include <array>
#include <algorithm>
#include <cmath>
#include <complex>
#include <stdexcept>
namespace decodium { namespace ft2link { namespace {
constexpr double pi=3.14159265358979323846;
constexpr int factor=10;
// Windowed-sinc interpolation retains the root-raised-cosine waveform.
double sinc(double x) { return std::abs(x)<1e-14 ? 1. : std::sin(pi*x)/(pi*x); }
std::array<double,161> lowpass() {
 std::array<double,161> taps {}; double total=0.;
 for(int i=0;i<161;++i) {
   int k=i-80; double window=.42+.5*std::cos(pi*k/80.)+.08*std::cos(2*pi*k/80.);
   taps[i]=2.*350./12000.*sinc(2.*350./12000.*k)*window; total+=taps[i];
 }
 for(auto& t:taps)t/=total;
 return taps;
}
}
std::vector<float> weakEnvelopeToAudio(std::vector<double> const& envelope,int sampleRate) {
 if(sampleRate!=12000 && sampleRate!=48000) throw std::invalid_argument("unsupported FT2-Link output rate");
 int const samplesPerEnvelope=sampleRate/1200;
 // All samples use one of forty possible interpolation phases. Keep
 // both factors so the original order of floating point operations is exact.
 struct Tap {double pulse,window;};
 static auto const table=[] {
   std::array<std::array<Tap,21>,40> phases{};
   for(std::size_t p=0;p<phases.size();++p)for(int k=-10;k<=10;++k) {
     double d=static_cast<double>(p)/phases.size()-k;
     phases[p][k+10]={sinc(d),std::abs(d)>10. ? 0. : .42+.5*std::cos(pi*d/10.)+.08*std::cos(2*pi*d/10.)};
   }
   return phases;
 }();
 std::vector<float> result(envelope.size()*samplesPerEnvelope);
 for(std::size_t centre=0;centre<envelope.size();++centre) {
   auto const first=centre>10?centre-10:0;
   auto const last=std::min(centre+11,envelope.size());
   for(int p=0;p<samplesPerEnvelope;++p) {
     auto const& taps=table[p*(40/samplesPerEnvelope)];
     double value=0.;
     for(auto j=first;j<last;++j) {
       auto const& tap=taps[j+10-centre];
       value+=envelope[j]*tap.pulse*tap.window;
     }
     auto i=centre*samplesPerEnvelope+p;
     result[i]=static_cast<float>(value*std::cos(2*pi*1500.*i/sampleRate));
   }
 }
 return result;
}
std::vector<float> weakAudioEncode(Fec64Payload const& packet,int level,int redundancy,int sampleRate) {
 return weakEnvelopeToAudio(weakModulate(packet,level,redundancy),sampleRate);
}
std::vector<std::complex<double>> weakAudioBaseband(std::vector<float> const& audio) {
 static const auto taps=lowpass();
 static const std::array<std::complex<double>,8> mixer {{
   {1.,0.}, {std::sqrt(.5),-std::sqrt(.5)}, {0.,-1.}, {-std::sqrt(.5),-std::sqrt(.5)},
   {-1.,0.}, {-std::sqrt(.5),std::sqrt(.5)}, {0.,1.}, {std::sqrt(.5),std::sqrt(.5)} }};
 std::vector<std::complex<double>> out((audio.size()+factor-1)/factor);
 for(std::size_t sample=0;sample<out.size();++sample) {
   auto centre=static_cast<long>(sample*factor); std::complex<double> sum {};
   for(int j=0;j<161;++j) {
     auto index=centre+j-80; if(index<0 || static_cast<std::size_t>(index)>=audio.size())continue;
     double value=audio[index]; if(!std::isfinite(value)) throw std::invalid_argument("non-finite FT2-Link audio");
     sum+=2.*taps[j]*value*mixer[static_cast<std::size_t>(index)%mixer.size()];
   }
   out[sample]=sum;
 }
 return out;
}
bool weakAudioReceive(std::vector<float> const& audio,std::size_t maxStartSamples,
                      std::vector<std::uint8_t> const& context,Fec64Payload* output,
                      WeakAcquisition* acquisition) {
 if(!output || audio.empty())return false;
 try {auto base=weakAudioBaseband(audio); return weakReceive(base,maxStartSamples/factor,context,output,acquisition);}
 catch(std::invalid_argument const&) {return false;}
}
}}
