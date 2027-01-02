#include "lib/ft2link/FT2LinkMidModem.hpp"
#include <cassert>
#include <complex>
using namespace decodium::ft2link;
int main(){for(int n:{56,116,236,960})for(int level=0;level<6;++level){std::vector<std::uint8_t> data(n);for(int i=0;i<n;++i)data[i]=i*197+11;auto wave=midModulate(data,level);std::vector<std::complex<double>> input(137);for(size_t i=0;i<wave.size();++i)input.push_back(wave[i]*std::polar(.7,.82+2*3.141592653589793*1.37*i/1200));input.resize(input.size()+1200);MidAcquisition acq{};std::vector<std::uint8_t> result;assert(midReceive(input,1200,&result,&acq));assert(result==data);assert(acq.start==137);assert(acq.level==level && acq.length==static_cast<size_t>(n));}}
