#include "lib/ft2link/FT2LinkFastModem.hpp"
#include "lib/ft2link/FT2LinkPreambleSearch.hpp"
#include "lib/ft2link/FT2LinkFastFec.hpp"
#include <array>
#include <algorithm>
#include <limits>
#include <cmath>
#include <stdexcept>
namespace decodium { namespace ft2link { namespace {
#include "lib/ft2link/FT2LinkFastWaveTables.inc"
unsigned char const* phases(int bits,int words){
 if(bits==6){if(words==1)return fastPhases6_1;if(words==5)return fastPhases6_5;if(words==18)return fastPhases6_18;}
 if(bits==8){if(words==1)return fastPhases8_1;if(words==5)return fastPhases8_5;if(words==18)return fastPhases8_18;}
 if(bits==10){if(words==1)return fastPhases10_1;if(words==5)return fastPhases10_5;if(words==18)return fastPhases10_18;}
 throw std::invalid_argument("invalid QAM profile");
}
std::complex<double> phase(unsigned p){static const std::array<std::complex<double>,4> v{{{1,0},{0,1},{-1,0},{0,-1}}};return v[p];}
std::array<double,109> filter(){constexpr double pi=3.14159265358979323846,beta=.2;std::array<double,109> h{};double power=0.;for(int i=0;i<109;++i){double t=(i-54)/3.;h[i]=i==54?1-beta+4*beta/pi:(std::sin(pi*t*(1-beta))+4*beta*t*std::cos(pi*t*(1+beta)))/(pi*t*(1-16*beta*beta*t*t));power+=h[i]*h[i];}for(auto& x:h)x/=std::sqrt(power);return h;}
int inverseGray(int gray){int value=gray;while(gray>>=1)value^=gray;return value;}
}
std::vector<std::complex<double>> fastModulate(std::vector<std::uint8_t> const& payload,int bits){
 if(bits!=6 && bits!=8 && bits!=10)throw std::invalid_argument("invalid QAM bits per symbol");
 int words=fastFecWords(payload.size());auto coded=fastFecEncode(payload);int groups=(static_cast<int>(coded.size())+bits*30-1)/(bits*30);auto seq=phases(bits,words);
 std::vector<std::complex<double>> symbols;symbols.reserve(192+groups*32);for(int i=0;i<192;++i)symbols.push_back(phase(seq[i]));
 int levels=1<<(bits/2);double norm=std::sqrt((levels*levels-1)*2./3.);std::size_t offset=0;
 for(int group=0;group<groups;++group){symbols.push_back(1.15*phase(seq[192+2*group]));symbols.push_back(1.15*phase(seq[193+2*group]));for(int i=0;i<30;++i){int axes[2]{};for(int axis=0;axis<2;++axis)for(int b=0;b<bits/2;++b)axes[axis]=(axes[axis]<<1)|(offset<coded.size()?coded[offset++]:0);symbols.emplace_back((2*inverseGray(axes[0])+1-levels)/norm,(2*inverseGray(axes[1])+1-levels)/norm);}}
 auto h=filter();std::vector<std::complex<double>> out(symbols.size()*3+108);for(std::size_t i=0;i<symbols.size();++i)for(std::size_t j=0;j<h.size();++j)out[i*3+j]+=symbols[i]*h[j];return out;
}
namespace {
bool decodeFastValues(std::vector<std::complex<double>> const& values,int bits,int words,std::vector<std::uint8_t>* payload){
 int groups=(2280*words+bits*30-1)/(bits*30);auto seq=phases(bits,words);
 std::vector<std::complex<double>> anchors(groups),smooth(groups);
 for(int g=0;g<groups;++g){auto i=192+g*32;anchors[g]=(values[i]*std::conj(phase(seq[192+g*2]))+values[i+1]*std::conj(phase(seq[193+g*2])))/(2.*1.15);}
 static constexpr double kernel[]{-21,14,39,54,59,54,39,14,-21};
 for(int g=0;g<groups;++g)for(int j=0;j<9;++j)smooth[g]+=anchors[std::clamp(g+j-4,0,groups-1)]*(kernel[j]/231.);
 double err=0.,power=0.;for(int g=0;g<groups;++g){err+=std::norm(anchors[g]-smooth[g]);power+=std::norm(smooth[g]);}
 if(!(power>1e-20) || !std::isfinite(power) || err>.04*power)return false;
 int levels=1<<(bits/2);double norm=std::sqrt((levels*levels-1)*2./3.);std::vector<float> likelihood;likelihood.reserve(groups*30*bits);
 for(int g=0;g<groups;++g)for(int i=0;i<30;++i){
  // Match numpy interpolation at pilot pair centres, including the boundary.
  double where=(g*32.+2+i-.5)/32.;int a=std::clamp(static_cast<int>(std::floor(where)),0,groups-1);int b=std::min(a+1,groups-1);double frac=std::clamp(where-a,0.,1.);
  auto gain=smooth[a]*(1.-frac)+smooth[b]*frac;auto projection=values[192+g*32+2+i]*std::conj(gain);
  for(int axis=0;axis<2;++axis)for(int bit=0;bit<bits/2;++bit){double zero=std::numeric_limits<double>::infinity(),one=zero;for(int k=0;k<levels;++k){double amp=(2*k+1-levels)/norm;double cost=std::norm(gain)*amp*amp-2*(axis?projection.imag():projection.real())*amp;int label=k^(k>>1);if((label>>(bits/2-bit-1))&1)one=std::min(one,cost);else zero=std::min(zero,cost);}likelihood.push_back(static_cast<float>(one-zero));}
 }
 likelihood.resize(words*2280);return fastFecDecode(likelihood,payload);
}
}
bool fastDecodeAcquired(std::vector<std::complex<double>> const& samples,std::size_t start,int bits,int words,std::vector<std::uint8_t>* payload){
 if(!payload || (bits!=6 && bits!=8 && bits!=10) || (words!=1 && words!=5 && words!=18))return false;
 int groups=(2280*words+bits*30-1)/(bits*30);std::size_t symbols=192+groups*32;
 if(start>samples.size() || samples.size()-start<symbols*3+108)return false;
 auto h=filter();auto seq=phases(bits,words);std::vector<std::complex<double>> values(symbols);
 for(std::size_t k=0;k<symbols;++k)for(std::size_t j=0;j<h.size();++j)values[k]+=samples[start+k*3+j]*h[j];
 if(decodeFastValues(values,bits,words,payload))return true;
 // A fractionally-spaced equalizer is trained only after a CRC failure.
 constexpr int width=55, centre=27;using Complex=std::complex<double>;
 std::array<std::array<Complex,width+1>,width> matrix{};
 // Adjacent symbols share 52 of 55 tap positions. Convolve each only once.
 std::vector<Complex> filtered((symbols-1)*3+width);
 for(std::size_t i=0;i<filtered.size();++i) {
   auto const index=start+i;
   auto const first=index<centre ? centre-index : 0;
   auto const last=std::min(h.size(),samples.size()-index+centre);
   for(auto j=first;j<last;++j)filtered[i]+=samples[index+j-centre]*h[j];
 }
 auto sample=[&](std::size_t symbol,int tap){return filtered[symbol*3+tap];};
 for(int k=0;k<192;++k){std::array<Complex,width> x{};for(int j=0;j<width;++j)x[j]=sample(k,j);auto desired=phase(seq[k]);
   for(int a=0;a<width;++a){matrix[a][width]+=std::conj(x[a])*desired;for(int b=0;b<width;++b)matrix[a][b]+=std::conj(x[a])*x[b];}
 }
 double diagonal=0.;for(int i=0;i<width;++i)diagonal+=matrix[i][i].real();if(!(diagonal>0.) || !std::isfinite(diagonal))return false;
 for(int i=0;i<width;++i)matrix[i][i]+=diagonal*.001/width;
 for(int i=0;i<width;++i){int pivot=i;for(int j=i+1;j<width;++j)if(std::abs(matrix[j][i])>std::abs(matrix[pivot][i]))pivot=j;if(std::abs(matrix[pivot][i])<1e-14)return false;std::swap(matrix[pivot],matrix[i]);auto scale=matrix[i][i];for(int j=i;j<=width;++j)matrix[i][j]/=scale;for(int row=0;row<width;++row)if(row!=i){auto factor=matrix[row][i];for(int j=i;j<=width;++j)matrix[row][j]-=factor*matrix[i][j];}}
 for(std::size_t k=0;k<symbols;++k){values[k]={};for(int j=0;j<width;++j)values[k]+=sample(k,j)*matrix[j][width];}
 return decodeFastValues(values,bits,words,payload);
}

std::size_t fastFrameSampleCount(int bits,int words){
 if((bits!=6 && bits!=8 && bits!=10) || (words!=1 && words!=5 && words!=18))return 0;
 int groups=(2280*words+bits*30-1)/(bits*30);return static_cast<std::size_t>(192+groups*32)*3+108;
}
bool fastAcquire(std::vector<std::complex<double>> const& samples,std::size_t maxStart,FastAcquisition* acquisition){
 if(!acquisition || samples.size()<684)return false;
 auto h=filter();auto available=samples.size()-108;maxStart=std::min(maxStart,available-576);
 std::vector<std::complex<double>> matched(std::min(available,maxStart+576));
 for(std::size_t i=0;i<matched.size();++i)for(int j=0;j<109;++j)matched[i]+=samples[i+j]*h[j];
 constexpr double pi=3.14159265358979323846;FastAcquisition best{};double bestScore=0.;
 auto evaluate=[&](std::size_t lag,int bits,int words,double hz){
  auto seq=phases(bits,words);std::complex<double> sum{},rot(1.,0.);auto step=std::polar(1.,-2*pi*hz/400.);double power=0.;
  for(int k=0;k<192;++k){auto v=matched[lag+k*3];power+=std::norm(v);sum+=v*std::conj(phase(seq[k]))*rot;rot*=step;}
  if(!(power>0.) || !std::isfinite(power))return;
  auto score=std::norm(sum)/power;
  if(score>bestScore){bestScore=score;best={lag,bits,words,hz,score};}
 };
 detail::PreambleSearch<192> search(matched,maxStart);
 for(int bits:{6,8,10})for(int words:{1,5,18}){
  search.scan(phases(bits,words),[&](std::size_t lag,double hz,double score){
   if(score>bestScore){bestScore=score;best={lag,bits,words,hz,score};}
  });
 }
 if(bestScore<18.)return false;
 auto coarseLag=best.start;auto coarseHz=best.frequencyHz;auto left=coarseLag>2?coarseLag-2:0;auto right=std::min(maxStart,coarseLag+2);
 for(std::size_t lag=left;lag<=right;++lag)for(int f=-25;f<=25;++f)evaluate(lag,best.bits,best.words,coarseHz+f*.01);
 *acquisition=best;return true;
}
bool fastReceive(std::vector<std::complex<double>> const& samples,std::size_t maxStart,std::vector<std::uint8_t>* payload,FastAcquisition* acquisition){
 FastAcquisition found{};if(!payload || !fastAcquire(samples,maxStart,&found))return false;return fastReceiveAcquired(samples,found,payload,acquisition);
}
bool fastReceiveAcquired(std::vector<std::complex<double>> const& samples,FastAcquisition const& initial,std::vector<std::uint8_t>* payload,FastAcquisition* acquisition){
 std::size_t needed=fastFrameSampleCount(initial.bits,initial.words);if(!payload || !needed || initial.start>samples.size() || !std::isfinite(initial.frequencyHz))return false;
 auto best=initial;auto h=filter();constexpr double pi=3.14159265358979323846;
 int groups=(2280*best.words+best.bits*30-1)/(best.bits*30);
 if(samples.size()-best.start<needed)return false;
 auto seq=phases(best.bits,best.words);std::vector<std::complex<double>> corrected(std::min(samples.size()-best.start,needed+54));auto rot=std::complex<double>(1.,0.),step=std::polar(1.,-2*pi*best.frequencyHz/1200.);
 for(std::size_t i=0;i<corrected.size();++i){corrected[i]=samples[best.start+i]*rot;rot*=step;}
 std::vector<std::complex<double>> anchors(groups);
 for(int g=0;g<groups;++g)for(int k=0;k<2;++k){std::complex<double> sum{};auto index=static_cast<std::size_t>(192+g*32+k)*3;for(int j=0;j<109;++j)sum+=corrected[index+j]*h[j];anchors[g]+=sum*std::conj(phase(seq[192+g*2+k]));}
 double power=0.,residual=0.,spacing=400./(groups*32.*8.);int extent=static_cast<int>(std::ceil(.6/spacing));
 for(int bin=-extent;bin<=extent;++bin){auto hz=bin*spacing;auto rotation=std::complex<double>(1.,0.);auto increment=std::polar(1.,-2*pi*hz*32./400.);std::complex<double> sum{};for(auto a:anchors){sum+=a*rotation;rotation*=increment;}if(std::norm(sum)>power){power=std::norm(sum);residual=hz;}}
 rot={1.,0.};step=std::polar(1.,-2*pi*residual/1200.);for(auto& x:corrected){x*=rot;rot*=step;}
 std::vector<std::uint8_t> result;
 if(!fastDecodeAcquired(corrected,0,best.bits,best.words,&result)) {
   // Estimate timing drift from the two known pilots in each group. Their
   // channel gain is approximately equal over the 2.5 ms separating them.
   std::vector<std::complex<double>> timing(corrected.size());
   for(std::size_t n=54;n+54<corrected.size();++n)for(int j=0;j<109;++j)timing[n]+=corrected[n+j-54]*h[j];
   auto interpolate=[&](double pos){auto at=static_cast<long>(std::llround(pos));if(at<1 || static_cast<std::size_t>(at+1)>=timing.size())return std::complex<double>{};double d=pos-at;auto left=timing[at-1],mid=timing[at],right=timing[at+1];return mid+.5*d*(right-left+d*(right+left-2.*mid));};
   std::array<double,33> error{};
   for(int k=0;k<33;++k){double rate=(k-16)*5.e-6;for(int g=0;g<groups;++g){std::complex<double> pilot[2];for(int j=0;j<2;++j){double nominal=(192+g*32+j)*3.+54.;double pos=nominal+rate*(nominal-342.);pilot[j]=interpolate(pos)*std::conj(phase(seq[192+g*2+j]));}error[k]+=std::norm(pilot[0]-pilot[1]);}}
   int index=static_cast<int>(std::min_element(error.begin(),error.end())-error.begin());
   if(!(error[index]<.9*error[16]))return false;
   double rate=(index-16)*5.e-6;
   if(index>0 && index<32){auto a=error[index-1],b=error[index],c=error[index+1];if(a+c>2*b)rate+=5.e-6*.5*(a-c)/(a+c-2*b);}
   auto sinc=[](double x){constexpr double pi2=3.14159265358979323846;return std::abs(x)<1.e-14?1.:std::sin(pi2*x)/(pi2*x);};
   std::vector<std::complex<double>> retimed(corrected.size());
   for(std::size_t i=0;i<retimed.size();++i){double pos=i+rate*(static_cast<double>(i)-342.);long center=static_cast<long>(std::floor(pos));double weight=0.;for(int tap=-5;tap<=6;++tap){long n=center+tap;if(n<0 || static_cast<std::size_t>(n)>=corrected.size())continue;double d=pos-n;double w=sinc(d)*sinc(d/6.);retimed[i]+=corrected[n]*w;weight+=w;}if(std::abs(weight)>1.e-12)retimed[i]/=weight;}
   if(!fastDecodeAcquired(retimed,0,best.bits,best.words,&result))return false;
 }
 best.frequencyHz+=residual;*payload=std::move(result);if(acquisition)*acquisition=best;return true;
}

}}
