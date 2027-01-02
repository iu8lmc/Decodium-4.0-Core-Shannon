#include "lib/ft2link/FT2LinkMidModem.hpp"
#include <cassert>
#include <complex>
using namespace decodium::ft2link;
int main(){for(int n:{56,116,236,960})for(int level=0;level<6;++level){std::vector<std::uint8_t> data(n);for(int i=0;i<n;++i)data[i]=i*197+11;auto wave=midModulate(data,level);std::vector<std::complex<double>> samples(17);for(auto x:wave)samples.push_back(x*std::polar(.7,.82));std::vector<std::uint8_t> out;assert(midDecodeAcquired(samples,17,n,level,&out));assert(out==data);assert(!midDecodeAcquired(samples,18,n,level,&out));}}
