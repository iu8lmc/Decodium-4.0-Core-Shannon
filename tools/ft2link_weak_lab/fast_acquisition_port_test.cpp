#include "lib/ft2link/FT2LinkFastModem.hpp"
#include <cassert>
#include <cmath>
#include <complex>
using namespace decodium::ft2link;
int main(){for(int bits:{6,8})for(int n:{0,222,223,1134,1135,4096,4098}){std::vector<std::uint8_t> data(n);for(int i=0;i<n;++i)data[i]=i*197+11;auto wave=fastModulate(data,bits);std::vector<std::complex<double>> input(137);for(size_t i=0;i<wave.size();++i)input.push_back(wave[i]*std::polar(.7,.82+2*3.141592653589793*1.37*i/1200));input.resize(input.size()+1200);FastAcquisition acq{};std::vector<std::uint8_t> result;assert(fastReceive(input,1200,&result,&acq));assert(result==data);assert(acq.start==137);assert(acq.bits==bits);assert(acq.words==(n<=222?1:n<=1134?5:18));}}
