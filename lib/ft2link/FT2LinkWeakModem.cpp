#include "lib/ft2link/FT2LinkWeakModem.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <stdexcept>
namespace decodium { namespace ft2link { namespace {
#include "lib/ft2link/FT2LinkWeakLayouts.inc"
struct Layout { signed char const* pre; signed char const* spreading; signed char const* pilots; signed char const* alphabet; int preSize; int chips; int width; };
#define L(a,b,p,c,w) Layout{pre_##a##_##b,spreading_##a##_##b,pilots_##a##_##b,alphabet_##a##_##b,p,c,w}
Layout layout(int level,int rv) {
 static const std::array<std::array<Layout,2>,6> all {{
  {{L(0,0,96,6,8),L(0,1,96,6,8)}}, {{L(1,0,144,12,15),L(1,1,144,12,15)}},
  {{L(2,0,264,24,30),L(2,1,264,24,30)}}, {{L(3,0,480,48,60),L(3,1,480,48,60)}},
  {{L(4,0,720,72,90),L(4,1,720,72,90)}}, {{L(5,0,960,96,110),L(5,1,960,96,120)}}
 }};
 if(level<0 || level>5 || rv<0 || rv>1) throw std::invalid_argument("invalid weak modem profile");
 return all[level][rv];
}
#undef L
std::array<double,61> filter() {
 std::array<double,61> h {}; constexpr double pi=3.14159265358979323846; constexpr double beta=.35;
 double norm=0.;
 for(int i=0;i<61;++i) {
  double t=(i-30)/5.;
  h[i]=i==30 ? 1-beta+4*beta/pi : (std::sin(pi*t*(1-beta))+4*beta*t*std::cos(pi*t*(1+beta)))/(pi*t*(1-16*beta*beta*t*t));
  norm+=h[i]*h[i];
 }
 for(auto& x:h) x/=std::sqrt(norm);
 return h;
}
}
std::vector<double> weakModulate(Fec64Payload const& packet,int level,int redundancy) {
 auto l=layout(level,redundancy); auto word=fec64Encode(packet); std::vector<double> chips; chips.reserve(l.preSize+80*l.width);
 for(int i=0;i<l.preSize;++i) chips.push_back(l.pre[i]);
 for(int symbol=0;symbol<80;++symbol) { int data=0; for(int i=0;i<l.width;++i) {
  int x=l.spreading[symbol*l.width+i]; if(!l.pilots[i]) x*=l.alphabet[word[symbol]*l.chips+data++]; chips.push_back(x);
 }}
 auto h=filter(); std::vector<double> output(chips.size()*5+60,0.);
 for(std::size_t n=0;n<chips.size();++n) for(std::size_t j=0;j<h.size();++j) output[n*5+j]+=chips[n]*h[j];
 return output;
}
std::size_t weakFrameSampleCount(int level,int redundancy) { auto l=layout(level,redundancy);return static_cast<std::size_t>(l.preSize+80*l.width)*5+60; }
std::size_t weakPreambleSampleCount(int level,int redundancy) { auto l=layout(level,redundancy);return static_cast<std::size_t>(l.preSize)*5+60; }
bool weakDecodeAcquired(std::vector<std::complex<double>> const& samples, std::size_t start,
                        int level, int redundancy, Fec64Payload* output) {
 if (!output) return false;
 auto const l=layout(level,redundancy); auto const h=filter();
 auto const symbols=static_cast<std::size_t>(l.preSize+80*l.width);
 if (start>samples.size() || symbols>(samples.size()-start)/5 || samples.size()-start<symbols*5+60) return false;
 std::vector<std::complex<double>> matched(symbols);
 for(std::size_t i=0;i<symbols;++i) for(std::size_t j=0;j<h.size();++j)
   matched[i]+=samples[start+i*5+j]*h[j];
 std::complex<double> gain {}; int pilotCount=0;
 for(int symbol=0;symbol<80;++symbol) for(int j=0;j<l.width;++j) if(l.pilots[j]) {
   gain+=matched[l.preSize+symbol*l.width+j]*static_cast<double>(l.spreading[symbol*l.width+j]); ++pilotCount;
 }
 if(!pilotCount) return false;
 gain/=static_cast<double>(pilotCount);
 if(!std::isfinite(gain.real()) || !std::isfinite(gain.imag()) || std::norm(gain)<1e-20) return false;
 double noise=0.;
 for(int symbol=0;symbol<80;++symbol) for(int j=0;j<l.width;++j) if(l.pilots[j]) {
   auto value=matched[l.preSize+symbol*l.width+j]*static_cast<double>(l.spreading[symbol*l.width+j]);
   noise+=std::norm(value-gain);
 }
 noise=std::max(noise/pilotCount,1e-8);
 Fec64Scores scores {};
 for(int symbol=0;symbol<80;++symbol) {
   int data=0; for(int j=0;j<l.width;++j) if(!l.pilots[j]) {
     auto value=matched[l.preSize+symbol*l.width+j]*std::conj(gain)*static_cast<double>(l.spreading[symbol*l.width+j]);
     for(int x=0;x<64;++x) scores[symbol][x]+=2.*value.real()*l.alphabet[x*l.chips+data]/noise;
     ++data;
   }
 }
 return fec64Decode(scores,output);
}

bool weakDecodeChecked(std::vector<std::complex<double>> const& samples, std::size_t start,
                       int level, int redundancy, std::vector<std::uint8_t> const& context,
                       Fec64Payload* output) {
 if (!output) return false;
 Fec64Payload candidate {};
 if (!weakDecodeAcquired(samples,start,level,redundancy,&candidate) || !weakCheck(candidate,context)) return false;
 *output=candidate;
 return true;
}

namespace {
// A chip has the same phase at a given search frequency for every candidate
// lag and profile. Store just the positive offsets. The negative-frequency
// phasors are their conjugates, so each product contributes to two bins.
constexpr int sideBins = 28;
constexpr double binHz = .125;
constexpr std::size_t longestPreamble = std::size(pre_5_0);
struct PreamblePhases {
 using Bins = std::array<double,sideBins>;
 struct Row { Bins cosine, sine; };
 std::array<Row,longestPreamble> rows;
 PreamblePhases() {
  constexpr double pi = 3.14159265358979323846;
  for (int bin = 0; bin < sideBins; ++bin) {
   auto step = std::polar(1., -2*pi*(bin+1)*binHz/240.);
   std::complex<double> phase(1.,0.);
   for (auto& row : rows) {
    row.cosine[bin] = phase.real();
    row.sine[bin] = phase.imag();
    phase *= step;
   }
  }
 }
};

void searchPreamble(std::complex<double> const* start, Layout const& l,
                    double& bestScore, double& bestFrequency) {
 static const PreamblePhases phases;
 PreamblePhases::Bins xc{}, xs{}, yc{}, ys{};
 double x0 = 0., y0 = 0., energy = 0.;
 for (int k = 0; k < l.preSize; ++k) {
  auto v = start[5*k]*double(l.pre[k]);
  energy += std::norm(v);
  x0 += v.real();
  y0 += v.imag();
  auto const& row = phases.rows[k];
  for (int i = 0; i < sideBins; ++i) {
   xc[i] += v.real()*row.cosine[i];
   xs[i] += v.real()*row.sine[i];
   yc[i] += v.imag()*row.cosine[i];
   ys[i] += v.imag()*row.sine[i];
  }
 }
 if (!(energy > 0) || !std::isfinite(energy)) return;
 auto consider = [&](int bin, double x, double y) {
  double score = (x*x+y*y)/energy;
  if (score > bestScore) { bestScore = score; bestFrequency = bin*binHz; }
 };
 // Keep the original sweep order to break ties consistently.
 for (int i = sideBins-1; i >= 0; --i) consider(-i-1,xc[i]+ys[i],yc[i]-xs[i]);
 consider(0,x0,y0);
 for (int i = 0; i < sideBins; ++i) consider(i+1,xc[i]-ys[i],yc[i]+xs[i]);
}
}
bool weakAcquire(std::vector<std::complex<double>> const& samples, std::size_t maxStart,
                 WeakAcquisition* result) {
 return weakAcquireLevels(samples,maxStart,0,5,result);
}
bool weakAcquireLevels(std::vector<std::complex<double>> const& samples, std::size_t maxStart,
                       int firstLevel, int lastLevel, WeakAcquisition* result) {
 if (!result || samples.size()<600 || firstLevel<0 || firstLevel>lastLevel || lastLevel>=6) return false;
 auto const h=filter();
 // Only preamble positions are inspected. Keep the end bounded even if
 // callers pass a maximum start close to SIZE_MAX.
 maxStart=std::min(maxStart,samples.size()-1);
 auto const margin=longestPreamble*5;
 auto const matchedSize=std::min(samples.size()-60,
                                  maxStart > samples.size()-1-std::min(margin,samples.size()-1)
                                    ? samples.size()-60 : maxStart+margin);
 // Idle sound devices may provide exact digital silence for long intervals.
 if (std::all_of(samples.begin(),samples.begin()+matchedSize+60,
                 [](auto value){return value==std::complex<double>{};})) return false;
 std::vector<std::complex<double>> matched(matchedSize);
 for(std::size_t n=0;n<matchedSize;++n)
   for(int j=0;j<61;++j) matched[n]+=samples[n+j]*h[j];
 WeakAcquisition best {}; double bestScore=0.; constexpr double pi=3.14159265358979323846;
 // A preamble centred between coarse timing bins can fall below threshold.
 // Search an interleaved timing grid only if the original sweep missed.
 for (std::size_t phase : {0u,2u}) {
   for(int level=firstLevel;level<=lastLevel;++level) for(int rv=0;rv<2;++rv) {
     auto l=layout(level,rv); auto length=static_cast<std::size_t>(l.preSize)*5+60;
     if(samples.size()<length) continue;
     auto limit=std::min(maxStart,samples.size()-length);
     for(std::size_t lag=phase;lag<=limit;lag+=5) {
       double hz = 0., previous = bestScore;
       searchPreamble(matched.data()+lag,l,bestScore,hz);
       if (bestScore > previous) best={lag,level,rv,hz,bestScore};
     }
   }
   if(bestScore>=14.) break;
 }
 if(bestScore<14.) return false;
 // A final sample-resolution search keeps the frequency from the coarse grid.
 auto l=layout(best.level,best.redundancy);
 auto first=best.start>4?best.start-4:0; auto last=std::min(maxStart,std::min(samples.size()-(static_cast<std::size_t>(l.preSize)*5+60),best.start+4));
 for(std::size_t lag=first;lag<=last;++lag) {
   double energy=0.; std::complex<double> sum {},phase(1.,0.); auto step=std::polar(1.,-2*pi*best.frequencyHz/240.);
   for(int k=0;k<l.preSize;++k) {auto v=matched[lag+5*k]; energy+=std::norm(v); sum+=v*static_cast<double>(l.pre[k])*phase; phase*=step;}
   if(energy>0 && std::norm(sum)/energy>bestScore) {bestScore=std::norm(sum)/energy;best.start=lag;best.score=bestScore;}
 }
 // Refine the coarse bin using the selected preamble. The spacing scales
 // with observation length to keep the residual phase error bounded.
 double const coarse=best.frequencyHz;
 double const delta=std::min(.005, 240. / (32.*l.preSize));
 for(int bin=-static_cast<int>(std::ceil(.125/delta)); bin<=static_cast<int>(std::ceil(.125/delta)); ++bin) {
   double const hz=coarse+bin*delta;
   if(std::abs(hz)>3.5) continue;
   double energy=0.; std::complex<double> sum {},phase(1.,0.); auto step=std::polar(1.,-2*pi*hz/240.);
   for(int k=0;k<l.preSize;++k) {auto v=matched[best.start+5*k];energy+=std::norm(v);sum+=v*static_cast<double>(l.pre[k])*phase;phase*=step;}
   if(energy>0 && std::norm(sum)/energy>bestScore) {bestScore=std::norm(sum)/energy;best.frequencyHz=hz;best.score=bestScore;}
 }
 *result=best; return true;
}
bool weakReceive(std::vector<std::complex<double>> const& samples, std::size_t maxStart,
                 std::vector<std::uint8_t> const& context, Fec64Payload* output,
                 WeakAcquisition* acquisition) {
 if (!output) return false;
 WeakAcquisition found {}; if(!weakAcquire(samples,maxStart,&found)) return false;
 return weakReceiveAcquired(samples,found,context,output,acquisition);
}
bool weakReceiveAcquired(std::vector<std::complex<double>> const& samples,WeakAcquisition const& initial,
                         std::vector<std::uint8_t> const& context,Fec64Payload* output,
                         WeakAcquisition* acquisition) {
 if(!output || initial.start>samples.size() || initial.level<0 || initial.level>5 || initial.redundancy<0 || initial.redundancy>1 || !std::isfinite(initial.frequencyHz))return false;
 WeakAcquisition found=initial;
 constexpr double pi=3.14159265358979323846;
 std::vector<std::complex<double>> corrected(samples.size()-found.start);
 auto phase=std::complex<double>(1.,0.),step=std::polar(1.,-2*pi*found.frequencyHz/1200.);
 for(std::size_t i=0;i<corrected.size();++i) {corrected[i]=samples[found.start+i]*phase;phase*=step;}
 Fec64Payload candidate {};
 // A coarse preamble estimate may leave enough residual carrier error to
 // rotate a long frame. Estimate that residual from its known pilot chips.
 auto const l=layout(found.level,found.redundancy); auto const h=filter();
 auto const required=static_cast<std::size_t>(l.preSize+80*l.width)*5+60;
 if(corrected.size()<required) return false;
 std::array<std::complex<double>,80> anchors {};
 for(int block=0;block<80;++block) for(int j=0;j<l.width;++j) if(l.pilots[j]) {
   std::complex<double> sample {}; auto index=static_cast<std::size_t>(l.preSize+block*l.width+j)*5;
   for(int tap=0;tap<61;++tap) sample+=corrected[index+tap]*h[tap];
   anchors[block]+=sample*static_cast<double>(l.spreading[block*l.width+j]);
 }
 double bestPower=0., residual=0.;
 double const period=static_cast<double>(l.width)/240.;
 // Search one coherent bin per eight bins of the pilot observation.
 double const spacing=1./(80.*period*8.);
 for(int i=-static_cast<int>(std::ceil(.2/spacing));i<=static_cast<int>(std::ceil(.2/spacing));++i) {
   double const hz=i*spacing; auto turn=std::polar(1.,-2*pi*hz*period); auto rotation=std::complex<double>(1.,0.); std::complex<double> sum {};
   for(auto const& anchor:anchors) {sum+=anchor*rotation;rotation*=turn;}
   if(std::norm(sum)>bestPower) {bestPower=std::norm(sum);residual=hz;}
 }
 auto correction=std::complex<double>(1.,0.); auto correctionStep=std::polar(1.,-2*pi*residual/1200.);
 for(auto& value:corrected) {value*=correction;correction*=correctionStep;}
 if(!weakDecodeChecked(corrected,0,found.level,found.redundancy,context,&candidate)) return false;
 found.frequencyHz+=residual;
 *output=candidate; if(acquisition) *acquisition=found; return true;
}

}}
