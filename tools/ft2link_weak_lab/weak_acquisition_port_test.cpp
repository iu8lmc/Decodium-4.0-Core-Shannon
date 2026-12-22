#include "lib/ft2link/FT2LinkWeakModem.hpp"
#include <cassert>
#include <cmath>
using namespace decodium::ft2link;
int main() { WeakData data {}; for(int i=0;i<24;++i)data[i]=i; std::vector<std::uint8_t> context {'O','P','E','N'}; auto packet=weakPack(65535,data,context);
for(int level=0;level<6;++level) for(int rv=0;rv<2;++rv) {auto w=weakModulate(packet,level,rv);std::vector<std::complex<double>> y(137); for(size_t i=0;i<w.size();++i)y.push_back(w[i]*std::polar(1.,0.7+2*3.141592653589793*1.25*i/1200)); y.resize(y.size()+100);
Fec64Payload result {}; WeakAcquisition a {}; assert(weakReceive(y,300,context,&result,&a)); assert(result==packet); assert(a.start==137); assert(a.level==level && a.redundancy==rv); assert(std::abs(a.frequencyHz-1.25)<.01); } }
