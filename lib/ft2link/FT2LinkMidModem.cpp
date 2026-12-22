#include "lib/ft2link/FT2LinkMidModem.hpp"
#include "lib/ft2link/FT2LinkPreambleSearch.hpp"
#include "lib/ft2link/FT2LinkFec64.hpp"
#include "lib/ft2link/FT2LinkFastAudio.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
namespace decodium { namespace ft2link { namespace {
#include "lib/ft2link/FT2LinkMidTables.inc"
struct Layout {unsigned char const* phase;unsigned short const* order;};
#define E(n,l) Layout{midPhase##n##_##l,midOrder##n##_##l}
Layout layout(std::size_t n,int level){static const std::array<std::array<Layout,6>,4> all{{{{E(56,0),E(56,1),E(56,2),E(56,3),E(56,4),E(56,5)}},{{E(116,0),E(116,1),E(116,2),E(116,3),E(116,4),E(116,5)}},{{E(236,0),E(236,1),E(236,2),E(236,3),E(236,4),E(236,5)}},{{E(960,0),E(960,1),E(960,2),E(960,3),E(960,4),E(960,5)}}}};int size=n==56?0:n==116?1:n==236?2:n==960?3:-1;if(size<0 || level<0 || level>5)throw std::invalid_argument("invalid intermediate modem profile");return all[size][level];}
#undef E
std::complex<double> phase(unsigned p){static const std::array<std::complex<double>,4> v{{{1,0},{0,1},{-1,0},{0,-1}}};return v[p];}
std::uint32_t crc(std::vector<std::uint8_t> const& data){std::uint32_t c=0xffffffffu;for(auto b:data){c^=b;for(int j=0;j<8;++j)c=(c>>1)^((c&1u)?0xedb88320u:0u);}return c^0xffffffffu;}
std::array<double,49> filter(){constexpr double pi=3.14159265358979323846,beta=.25;std::array<double,49> h{};double power=0.;for(int i=0;i<49;++i){double t=(i-24)/3.;h[i]=i==24?1-beta+4*beta/pi:std::abs(std::abs(4*beta*t)-1)<1e-14?beta/std::sqrt(2.)*((1+2/pi)*std::sin(pi/(4*beta))+(1-2/pi)*std::cos(pi/(4*beta))):(std::sin(pi*t*(1-beta))+4*beta*t*std::cos(pi*t*(1+beta)))/(pi*t*(1-16*beta*beta*t*t));power+=h[i]*h[i];}for(auto& x:h)x/=std::sqrt(power);return h;}
}
std::vector<std::complex<double>> midModulate(std::vector<std::uint8_t> const& payload,int level){
 auto l=layout(payload.size(),level);int nwords=(payload.size()+4+29)/30;int keep=level<4?80:62;int dimensions=level==0?10:level<3?6:level==3?4:level==4?3:2;
 double const* alphabets[]{midAlphabet0,midAlphabet1,midAlphabet2,midAlphabet3,midAlphabet4,midAlphabet5};auto alpha=alphabets[level];
 auto data=payload;auto c=crc(data);for(int i=0;i<4;++i)data.push_back((c>>(24-i*8))&255);data.resize(nwords*30,0);
 std::vector<std::uint8_t> labels;labels.reserve(nwords*80);for(int w=0;w<nwords;++w){Fec64Payload p{};std::copy_n(data.begin()+w*30,30,p.begin());auto coded=fec64Encode(p);labels.insert(labels.end(),coded.begin(),coded.end());}
 std::vector<double> axes;axes.reserve(nwords*keep*dimensions);for(int i=0;i<nwords*keep;++i){auto symbol=labels[l.order[i]];for(int j=0;j<dimensions;++j)axes.push_back(alpha[symbol*dimensions+j]);}
 std::size_t count=level<2?axes.size():axes.size()/2;std::vector<std::complex<double>> symbols;symbols.reserve(144+count+(count+15)/16);
 for(int i=0;i<144;++i)symbols.push_back(phase(l.phase[i]));
 std::size_t dataPos=0;for(std::size_t i=0;dataPos<count;++i){auto rotation=phase(l.phase[144+i]);if(i%17==0)symbols.push_back(rotation);else {std::complex<double> v=level<2?std::complex<double>(axes[dataPos],0):std::complex<double>(axes[2*dataPos],axes[2*dataPos+1]);symbols.push_back(rotation*v);++dataPos;}}
 auto h=filter();std::vector<std::complex<double>> out(symbols.size()*3+48);for(std::size_t i=0;i<symbols.size();++i)for(std::size_t j=0;j<h.size();++j)out[i*3+j]+=symbols[i]*h[j];return out;
}
namespace {
bool decodeMidValues(std::vector<std::complex<double>> const& values,std::size_t length,int level,std::vector<std::uint8_t>* payload){
 auto l=layout(length,level);int nwords=(length+4+29)/30;int keep=level<4?80:62;int dimensions=level==0?10:level<3?6:level==3?4:level==4?3:2;double const* alphabets[]{midAlphabet0,midAlphabet1,midAlphabet2,midAlphabet3,midAlphabet4,midAlphabet5};auto alpha=alphabets[level];auto axesCount=static_cast<std::size_t>(nwords*keep*dimensions);auto dataCount=level<2?axesCount:axesCount/2;auto bodyCount=dataCount+(dataCount+15)/16;
 std::complex<double> gain{};for(std::size_t i=0;i<144;++i)gain+=values[i];gain/=144.;
 if(!std::isfinite(gain.real()) || !std::isfinite(gain.imag()) || std::norm(gain)<1e-20)return false;
 double noise=0.;std::size_t pilots=0;for(std::size_t i=0;i<bodyCount;i+=17){noise+=std::norm(values[144+i]-gain);++pilots;}noise=std::max(noise/std::max<std::size_t>(1,pilots),.001);
 std::vector<double> axes;axes.reserve(axesCount);for(std::size_t i=0;i<bodyCount;++i)if(i%17){auto value=values[144+i]*std::conj(gain);axes.push_back(value.real());if(level>=2)axes.push_back(value.imag());}
 if(axes.size()!=axesCount)return false;
 std::vector<Fec64Scores> scores(nwords);
 for(int k=0;k<nwords*keep;++k){auto word=l.order[k]/80,symbol=l.order[k]%80;for(int hypothesis=0;hypothesis<64;++hypothesis){double metric=0.;for(int j=0;j<dimensions;++j){double a=alpha[hypothesis*dimensions+j];metric+=2*axes[k*dimensions+j]*a-std::norm(gain)*a*a;}scores[word][symbol][hypothesis]=metric/noise;}}
 std::vector<std::uint8_t> decoded;decoded.reserve(nwords*30);for(auto const& block:scores){Fec64Payload word{};if(!fec64Decode(block,&word))return false;decoded.insert(decoded.end(),word.begin(),word.end());}
 std::vector<std::uint8_t> candidate(decoded.begin(),decoded.begin()+length);auto expected=crc(candidate);for(int i=0;i<4;++i)if(decoded[length+i]!=((expected>>(24-i*8))&255))return false;
 *payload=std::move(candidate);return true;
}
}
bool midDecodeAcquired(std::vector<std::complex<double>> const& samples,std::size_t start,std::size_t length,int level,std::vector<std::uint8_t>* payload){
 if(!payload || (length!=56 && length!=116 && length!=236 && length!=960) || level<0 || level>5)return false;
 auto l=layout(length,level);int nwords=(length+4+29)/30;int keep=level<4?80:62;int dimensions=level==0?10:level<3?6:level==3?4:level==4?3:2;
 auto axesCount=static_cast<std::size_t>(nwords*keep*dimensions);auto dataCount=level<2?axesCount:axesCount/2;auto bodyCount=dataCount+(dataCount+15)/16;auto symbolCount=144+bodyCount;
 if(start>samples.size() || samples.size()-start<symbolCount*3+48)return false;
 auto h=filter();std::vector<std::complex<double>> values(symbolCount);
 for(std::size_t k=0;k<symbolCount;++k){for(std::size_t j=0;j<h.size();++j)values[k]+=samples[start+k*3+j]*h[j];values[k]*=std::conj(phase(l.phase[k]));}
 if(decodeMidValues(values,length,level,payload))return true;
 // Seven-sample fractionally-spaced filter, trained on the known symbols.
 constexpr int width=7, centre=3;using Complex=std::complex<double>;
 std::array<std::array<Complex,width+1>,width> matrix{};
 auto sample=[&](std::size_t symbol,int tap){long idx=static_cast<long>(start+symbol*3+24)+tap-centre;Complex sum{};for(int j=0;j<49;++j){long at=idx+j-24;if(at>=0 && static_cast<std::size_t>(at)<samples.size())sum+=samples[at]*h[j];}return sum;};
 for(std::size_t k=0;k<symbolCount;++k){if(k>=144 && (k-144)%17)continue;std::array<Complex,width> x{};for(int j=0;j<width;++j)x[j]=sample(k,j);auto desired=phase(l.phase[k]);for(int a=0;a<width;++a){matrix[a][width]+=std::conj(x[a])*desired;for(int b=0;b<width;++b)matrix[a][b]+=std::conj(x[a])*x[b];}}
 double diagonal=0.;for(int i=0;i<width;++i)diagonal+=matrix[i][i].real();if(!(diagonal>0.) || !std::isfinite(diagonal))return false;for(int i=0;i<width;++i)matrix[i][i]+=diagonal*1.e-5;
 for(int i=0;i<width;++i){int pivot=i;for(int j=i+1;j<width;++j)if(std::abs(matrix[j][i])>std::abs(matrix[pivot][i]))pivot=j;if(std::abs(matrix[pivot][i])<1e-14)return false;std::swap(matrix[pivot],matrix[i]);auto scale=matrix[i][i];for(int j=i;j<=width;++j)matrix[i][j]/=scale;for(int row=0;row<width;++row)if(row!=i){auto factor=matrix[row][i];for(int j=i;j<=width;++j)matrix[row][j]-=factor*matrix[i][j];}}
 for(std::size_t k=0;k<symbolCount;++k){values[k]={};for(int j=0;j<width;++j)values[k]+=sample(k,j)*matrix[j][width];values[k]*=std::conj(phase(l.phase[k]));}
 if(decodeMidValues(values,length,level,payload))return true;
 // A changing carrier leaves a curved phase even after a good average
 // frequency estimate. Fit phase on the preamble and known pilots only.
 // One additional CRC-checked decode, never an open-ended frequency sweep.
 constexpr double pi=3.14159265358979323846;
 double sumW=0.,sumX=0.,sumXX=0.,sumXXX=0.,sumXXXX=0.;
 double sumY=0.,sumXY=0.,sumXXY=0.,previous=0.;
 auto observe=[&](std::size_t start,std::size_t stride,std::size_t count){
  Complex sum{};
  for(std::size_t i=0;i<count;++i)sum+=values[start+i*stride];
  double x=(start+.5*(count-1)*stride)/symbolCount;
  double y=previous+std::remainder(std::arg(sum)-previous,2*pi);
  previous=y;
  double w=std::abs(sum);
  sumW+=w;sumX+=w*x;sumXX+=w*x*x;sumXXX+=w*x*x*x;sumXXXX+=w*x*x*x*x;
  sumY+=w*y;sumXY+=w*x*y;sumXXY+=w*x*x*y;
 };
 for(std::size_t k=0;k<144;k+=12)observe(k,1,12);
 auto pilots=(bodyCount+16)/17;
 for(std::size_t k=0;k<pilots;k+=4)observe(144+k*17,17,std::min<std::size_t>(4,pilots-k));
 if(!(sumW>0.))return false;
 double xx=sumXX-sumX*sumX/sumW,xy=sumXY-sumX*sumY/sumW;
 if(!(xx>0.))return false;
 double linear=xy/xx,quadratic=0.;
 if(pilots>=24){
  auto xz=sumXXX-sumX*sumXX/sumW,zz=sumXXXX-sumXX*sumXX/sumW;
  auto zy=sumXXY-sumXX*sumY/sumW,det=xx*zz-xz*xz;
  if(!(det>0.))return false;
  linear=(xy*zz-zy*xz)/det;quadratic=(zy*xx-xy*xz)/det;
 }
 if(!std::isfinite(linear) || !std::isfinite(quadratic))return false;
 for(std::size_t k=0;k<symbolCount;++k){
  auto x=static_cast<double>(k)/symbolCount;
  values[k]*=std::polar(1.,-x*(linear+x*quadratic));
 }
 return decodeMidValues(values,length,level,payload);
}

std::size_t midFrameSampleCount(std::size_t length,int level){
 if((length!=56 && length!=116 && length!=236 && length!=960) || level<0 || level>5)return 0;
 int words=(length+33)/30;int keep=level<4?80:62;int dim=level==0?10:level<3?6:level==3?4:level==4?3:2;auto axes=static_cast<std::size_t>(words*keep*dim);auto data=level<2?axes:axes/2;auto body=data+(data+15)/16;return (144+body)*3+48;
}
bool midAcquire(std::vector<std::complex<double>> const& samples,std::size_t maxStart,MidAcquisition* acquisition){
 if(!acquisition || samples.size()<480)return false;
 auto h=filter();auto available=samples.size()-48;maxStart=std::min(maxStart,available-432);
 std::vector<std::complex<double>> matched(std::min(available,maxStart+432));for(std::size_t i=0;i<matched.size();++i)for(int j=0;j<49;++j)matched[i]+=samples[i+j]*h[j];
 constexpr double pi=3.14159265358979323846;MidAcquisition best{};double bestScore=0.;
 auto evaluate=[&](std::size_t lag,std::size_t length,int level,double hz){auto l=layout(length,level);std::complex<double> sum{},rot(1.,0.);auto step=std::polar(1.,-2*pi*hz/400.);double power=0.;for(int k=0;k<144;++k){auto v=matched[lag+k*3];power+=std::norm(v);sum+=v*std::conj(phase(l.phase[k]))*rot;rot*=step;}if(!(power>0.) || !std::isfinite(power))return;auto score=std::norm(sum)/power;if(score>bestScore){bestScore=score;best={lag,length,level,hz,score};}};
 detail::PreambleSearch<144> search(matched,maxStart);
 for(int n:{56,116,236,960})for(int level=0;level<6;++level){
  search.scan(layout(n,level).phase,[&](std::size_t lag,double hz,double score){
   if(score>bestScore){bestScore=score;best={lag,static_cast<std::size_t>(n),level,hz,score};}
  });
 }
 if(bestScore<18.)return false;
 auto coarse=best;auto first=coarse.start>2?coarse.start-2:0;auto last=std::min(maxStart,coarse.start+2);for(std::size_t lag=first;lag<=last;++lag)for(int f=-25;f<=25;++f)evaluate(lag,coarse.length,coarse.level,coarse.frequencyHz+f*.01);
 *acquisition=best;return true;
}
bool midReceive(std::vector<std::complex<double>> const& samples,std::size_t maxStart,std::vector<std::uint8_t>* payload,MidAcquisition* acquisition){
 MidAcquisition found{};if(!payload || !midAcquire(samples,maxStart,&found))return false;return midReceiveAcquired(samples,found,payload,acquisition);
}
bool midReceiveAcquired(std::vector<std::complex<double>> const& samples,MidAcquisition const& initial,std::vector<std::uint8_t>* payload,MidAcquisition* acquisition){
 auto needed=midFrameSampleCount(initial.length,initial.level);if(!payload || !needed || initial.start>samples.size() || !std::isfinite(initial.frequencyHz))return false;
 auto best=initial;auto h=filter();constexpr double pi=3.14159265358979323846;
 auto l=layout(best.length,best.level);auto body=(needed-48)/3-144;
 if(samples.size()-best.start<needed)return false;
 std::vector<std::complex<double>> corrected(samples.size()-best.start);auto rot=std::complex<double>(1.,0.),step=std::polar(1.,-2*pi*best.frequencyHz/1200.);for(std::size_t i=0;i<corrected.size();++i){corrected[i]=samples[best.start+i]*rot;rot*=step;}
 std::vector<std::complex<double>> anchors;for(std::size_t k=0;k<body;k+=17){std::complex<double> value{};auto at=(144+k)*3;for(int j=0;j<49;++j)value+=corrected[at+j]*h[j];anchors.push_back(value*std::conj(phase(l.phase[144+k])));}
 auto pilotPower=[&](double hz){
  auto rotation=std::complex<double>(1.,0.),increment=std::polar(1.,-2*pi*hz*17./400.);
  std::complex<double> sum{};
  for(auto a:anchors){sum+=a*rotation;rotation*=increment;}
  return std::norm(sum);
 };
 double power=0.,residual=0.,spacing=400./(anchors.size()*17.*8.);
 int extent=static_cast<int>(std::ceil(.6/spacing));
 for(int bin=-extent;bin<=extent;++bin){
  double hz=bin*spacing,score=pilotPower(hz);
  if(score>power){power=score;residual=hz;}
 }
 // Half a pilot bin still rotates the last symbol by up to 22.5 degrees.
 // Interpolate the peak before demodulating the high-order constellation.
 auto left=pilotPower(residual-spacing),right=pilotPower(residual+spacing);
 auto curvature=2.*power-left-right;
 if(curvature>0.)residual+=spacing*std::clamp(.5*(right-left)/curvature,-.5,.5);
 rot={1.,0.};step=std::polar(1.,-2*pi*residual/1200.);for(auto& x:corrected){x*=rot;rot*=step;}
 std::vector<std::uint8_t> result;if(!midDecodeAcquired(corrected,0,best.length,best.level,&result))return false;best.frequencyHz+=residual;*payload=std::move(result);if(acquisition)*acquisition=best;return true;
}

std::vector<float> midAudioEncode(std::vector<std::uint8_t> const& payload,int level,int sampleRate){return complexEnvelopeToAudio(midModulate(payload,level),false,sampleRate);}
bool midAudioReceive(std::vector<float> const& audio,std::size_t maxStartSamples,std::vector<std::uint8_t>* payload,MidAcquisition* acquisition){
 if(!payload)return false;
 std::vector<std::complex<double>> base;
 if(!complexAudioBaseband(audio,false,&base))return false;
 return midReceive(base,maxStartSamples/10,payload,acquisition);
}

}}
