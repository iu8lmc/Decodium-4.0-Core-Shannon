#include "lib/ft2link/FT2LinkFastModem.hpp"
#include <complex>
#include <iostream>
using namespace decodium::ft2link;
int main(){for(int bits:{6,8})for(int n:{0,222,223,1134,1135,4096,4098}){std::vector<std::uint8_t> data(n);for(int i=0;i<n;++i)data[i]=static_cast<std::uint8_t>(i*197+11);auto wave=fastModulate(data,bits);for(auto x:wave){double re=x.real(),im=x.imag();std::cout.write(reinterpret_cast<char const*>(&re),sizeof(re));std::cout.write(reinterpret_cast<char const*>(&im),sizeof(im));}}}
