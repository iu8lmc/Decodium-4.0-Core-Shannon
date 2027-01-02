#include "lib/ft2link/FT2LinkFastModem.hpp"
#include <cassert>
#include <complex>
#include <vector>
using namespace decodium::ft2link;
int main(){for(int bits:{6,8})for(int n:{0,222,223,1134,1135,4096,4098}){std::vector<std::uint8_t> data(n);for(int i=0;i<n;++i)data[i]=static_cast<std::uint8_t>(i*197+11);auto wave=fastModulate(data,bits);std::vector<std::complex<double>> input(17);for(auto x:wave)input.push_back(x*std::polar(.7,.82));std::vector<std::uint8_t> recovered;int words=n<=222?1:n<=1134?5:18;assert(fastDecodeAcquired(input,17,bits,words,&recovered));assert(recovered==data);assert(!fastDecodeAcquired(input,18,bits,words,&recovered));}}
