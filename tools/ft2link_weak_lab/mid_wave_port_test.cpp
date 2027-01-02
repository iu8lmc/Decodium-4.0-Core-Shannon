#include "lib/ft2link/FT2LinkMidModem.hpp"
#include <iostream>
using namespace decodium::ft2link;
int main(){for(int n:{56,116,236,960})for(int level=0;level<6;++level){std::vector<std::uint8_t> data(n);for(int i=0;i<n;++i)data[i]=i*197+11;for(auto x:midModulate(data,level)){double re=x.real(),im=x.imag();std::cout.write(reinterpret_cast<char const*>(&re),sizeof(re));std::cout.write(reinterpret_cast<char const*>(&im),sizeof(im));}}}
