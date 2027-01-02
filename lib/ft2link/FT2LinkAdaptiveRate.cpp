#include "lib/ft2link/FT2LinkAdaptiveRate.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
namespace decodium { namespace ft2link {
AdaptiveRate::AdaptiveRate(bool wide,int recentMode,std::size_t bodyBytes,bool qam1024):wide_(wide),maximum_(wide?(qam1024?16:15):13),ceiling_(maximum_) {
 int recent=std::clamp(recentMode,0,ceiling_);
 // One fast opening can carry the entire message. Do not select a
 // larger FEC block when the short opening plus a small tail costs less.
 // Each opening occupies 30 bytes and includes the first nine body bytes.
 bool single=bodyBytes<=215;
 if(recent>=12) {
   single=bodyBytes<=201 || (bodyBytes>221 && bodyBytes<=1113)
       || (bodyBytes>1133 && bodyBytes<=4077 && (recent>=14 || bodyBytes>2257));
 } else if(recent>=8) {
   single=single || (bodyBytes>235 && bodyBytes<=939);
 }
 chosen_=recent<=5 || single ? recent : 5;
}
int AdaptiveRate::select(double snr,bool wide) {
 if(std::isnan(snr)) throw std::invalid_argument("invalid FT2-Link SNR");
 static constexpr std::array<double,16> floor {{-std::numeric_limits<double>::infinity(),-21.8,-19.8,-16.8,-13.1,-10.6,-9.8,-6.8,-3.8,.2,5.2,10.2,15.5,20.,22.,27.}};
 int chosen=0; for(int i=1;i<=(wide?15:13);++i) if(snr>=floor[i])chosen=i;
 return chosen;
}
int AdaptiveRate::retryMode(int retry,bool opening) const {
 if(retry<0 || retry>3)throw std::invalid_argument("invalid FT2-Link retry");
 int mode=retry==0 ? chosen_ : retry==1 ? std::max(0,chosen_-1) : retry==2 ? std::max(0,chosen_-3) : 0;
 if(retry==2 && chosen_>=15)mode=chosen_==16?14:10;
 if(opening && retry)mode=retry==1 && chosen_>5 ? 5 : 0;
 return mode;
}
void AdaptiveRate::confirmed(double snr,int mode,int retry,bool opening) {
 if(retry<0 || retry>3 || mode<0 || mode>maximum_) throw std::invalid_argument("invalid FT2-Link confirmation");
 // Use 1024-QAM only on a negotiated wide link with a strong return path.
 int const observed=(maximum_==16 && snr>=34.) ? 16 : select(snr,wide_);
 if(!opening && retry) {
   cooldown_=chosen_>=12 && mode>=10 ? (lastMiss_==chosen_ ? 16 : 3) : 3;
   lastMiss_=chosen_; ceiling_=mode; clean_=0;
   if(mode==0 && chosen_>=10)ceiling_=std::max(0,std::min(10,observed-4));
 } else if(!opening && mode==ceiling_) {
   if(++clean_==cooldown_) {ceiling_=std::min(ceiling_+1,maximum_);clean_=0;}
 }
 chosen_=std::min(ceiling_,observed);
}
}}
