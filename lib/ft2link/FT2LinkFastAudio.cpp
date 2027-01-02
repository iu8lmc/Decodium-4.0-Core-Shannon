#include "lib/ft2link/FT2LinkFastAudio.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
namespace decodium { namespace ft2link { namespace {
constexpr double pi=3.14159265358979323846;
double sinc(double x){return std::abs(x)<1.e-14?1.:std::sin(pi*x)/(pi*x);}

// The complex envelope runs at 1200 or 5400 Hz. Relative to 48 kHz,
// the interpolator phases are multiples of 1/40 or 9/80 of a sample.
// 12 kHz playback uses every fourth phase of the same filter.
constexpr int txHalf=10,rxHalf=100;
struct AudioFilters {
 std::array<std::array<double,2*txHalf+1>,80> tx{};
 std::array<std::complex<double>,32> carrier{};
 struct Phase {
  std::array<double,2*rxHalf+1> taps{};
  double norm{};
 };
 // Downconversion at 12 kHz uses either 10 or 20/9 input samples
 // per output sample. Only the wide receiver has a fractional delay.
 Phase narrow;
 std::array<Phase,9> wide{};
 AudioFilters(){
  for(std::size_t p=0;p<tx.size();++p){
   for(int k=-txHalf;k<=txHalf;++k){
    double d=static_cast<double>(p)/tx.size()-k;
    double window=std::abs(d)>txHalf?0.:.42+.5*std::cos(pi*d/txHalf)+.08*std::cos(2*pi*d/txHalf);
    tx[p][k+txHalf]=sinc(d)*window;
   }
  }
  for(std::size_t p=0;p<carrier.size();++p)
   carrier[p]=std::polar(1.,2*pi*p/carrier.size());
  auto makePhase=[](Phase& phase,double fraction,double cutoff){
   for(int j=-rxHalf;j<=rxHalf;++j){
    double d=j-fraction;
    double window=std::abs(d)>rxHalf?0.:.42+.5*std::cos(pi*d/rxHalf)+.08*std::cos(2*pi*d/rxHalf);
    double tap=2*cutoff/12000.*sinc(2*cutoff*d/12000.)*window;
    phase.norm+=tap;
    phase.taps[j+rxHalf]=2*tap;
   }
  };
  makePhase(narrow,0.,500.);
  for(std::size_t p=0;p<wide.size();++p)makePhase(wide[p],static_cast<double>(p)/wide.size(),1100.);
 }
};
AudioFilters const& filters(){
 static const AudioFilters table;
 return table;
}
}
std::vector<float> complexEnvelopeToAudio(std::vector<std::complex<double>> const& envelope,bool wide,int sampleRate){
 if(sampleRate!=12000 && sampleRate!=48000)throw std::invalid_argument("unsupported FT2-Link output rate");
 int base=wide?5400:1200;
 auto count=static_cast<std::size_t>(std::llround(static_cast<double>(envelope.size())*sampleRate/base));
 std::vector<float> output(count);
 auto const& table=filters();
 auto const stride=48000/sampleRate;
 auto const increment=(wide?9:2)*stride;
 for(std::size_t i=0;i<count;++i){
  auto const position=i*increment;
  auto const centre=position/80;
  auto const& taps=table.tx[position%80];
  auto const first=centre>txHalf?centre-txHalf:0;
  auto const last=std::min(centre+txHalf+1,envelope.size());
  std::complex<double> value{};
  for(auto index=first;index<last;++index)value+=envelope[index]*taps[index+txHalf-centre];
  output[i]=static_cast<float>((value*table.carrier[(i*stride)%32]).real());
 }
 return output;
}
std::vector<float> fastAudioEncode(std::vector<std::uint8_t> const& payload,int bits,bool wide,int sampleRate){return complexEnvelopeToAudio(fastModulate(payload,bits),wide,sampleRate);}
bool complexAudioBaseband(std::vector<float> const& audio,bool wide,std::vector<std::complex<double>>* output){
 if(!output || audio.empty())return false;
 for(auto sample:audio)if(!std::isfinite(sample))return false;
 auto const& table=filters();
 auto const count=wide?audio.size()*9/20:audio.size()/10;
 std::vector<std::complex<double>> out(count);
 std::array<std::complex<double>,8> mixer{{{1.,0.},{std::sqrt(.5),-std::sqrt(.5)},{0.,-1.},{-std::sqrt(.5),-std::sqrt(.5)},{-1.,0.},{-std::sqrt(.5),std::sqrt(.5)},{0.,1.},{std::sqrt(.5),std::sqrt(.5)}}};
 for(std::size_t i=0;i<count;++i){
  auto const center=wide?(i*20/9):i*10;
  auto const& phase=wide?table.wide[(i*20)%9]:table.narrow;
  auto const first=center>rxHalf?center-rxHalf:0;
  auto const last=std::min(center+rxHalf+1,audio.size());
  std::complex<double> sum{};
  for(auto index=first;index<last;++index)
   sum+=phase.taps[index+rxHalf-center]*audio[index]*mixer[index%8];
  out[i]=sum/phase.norm;
 }
 *output=std::move(out);return true;
}
bool fastAudioReceive(std::vector<float> const& audio,std::size_t maxStartSamples,bool wide,std::vector<std::uint8_t>* payload,FastAcquisition* acquisition){
 if(!payload)return false;
 std::vector<std::complex<double>> out;
 if(!complexAudioBaseband(audio,wide,&out))return false;
 int base=wide?5400:1200;auto count=out.size();
 FastAcquisition info{};auto maxStart=std::min(count,static_cast<std::size_t>(std::ceil(static_cast<double>(maxStartSamples)*base/12000)));
 // The receiver's preamble scanner covers one second, in 1200-sample slices.
 for(std::size_t offset=0;offset<=maxStart;offset+=1100){std::vector<std::complex<double>> slice(out.begin()+offset,out.end());if(fastReceive(slice,std::min<std::size_t>(1200,maxStart-offset),payload,&info)){info.start+=offset;info.frequencyHz*=static_cast<double>(base)/1200.;if(acquisition)*acquisition=info;return true;}}
 return false;
}
bool fastAudioReceiveGroup(std::vector<float> const& audio,std::size_t maxStartSamples,bool wide,
                           std::vector<std::vector<std::uint8_t>>* payloads,FastAcquisition* acquisition){
 if(!payloads)return false;
 std::vector<std::complex<double>> out;
 if(!complexAudioBaseband(audio,wide,&out))return false;
 int base=wide?5400:1200;auto maxStart=std::min(out.size(),static_cast<std::size_t>(std::ceil(static_cast<double>(maxStartSamples)*base/12000)));
 FastAcquisition info{};std::vector<std::uint8_t> first;bool found=false;
 for(std::size_t offset=0;offset<=maxStart;offset+=1100){std::vector<std::complex<double>> slice(out.begin()+offset,out.end());if(fastReceive(slice,std::min<std::size_t>(1200,maxStart-offset),&first,&info)){info.start+=offset;found=true;break;}}
 if(!found || first.size()<10)return false;
 int mode=first[8],count=first[9];int expected=(wide?14:12)+(info.bits-6)/2;int limit=wide?5:info.bits==8?2:1;
 if((!wide && info.bits==10) || mode!=expected || count<1 || count>limit)return false;
 auto const initial=info;std::vector<std::vector<std::uint8_t>> received;received.push_back(first);
 auto next=info.start+fastFrameSampleCount(info.bits,info.words);
 for(int i=1;i<count;++i){auto begin=next>16?next-16:0;if(begin>=out.size())return false;std::vector<std::complex<double>> slice(out.begin()+begin,out.end());std::vector<std::uint8_t> part;FastAcquisition decoded{};
  if(!fastReceive(slice,std::min<std::size_t>(32,slice.size()),&part,&decoded) || decoded.bits!=initial.bits || part.size()<10 || part[8]!=mode || part[9]!=count-i)return false;
  next=begin+decoded.start+fastFrameSampleCount(decoded.bits,decoded.words);received.push_back(std::move(part));
 }
 info=initial;info.frequencyHz*=static_cast<double>(base)/1200.;*payloads=std::move(received);if(acquisition)*acquisition=info;return true;
}

}}
