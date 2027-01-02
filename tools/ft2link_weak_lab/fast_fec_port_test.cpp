#include "lib/ft2link/FT2LinkFastFec.hpp"
#include <cassert>
#include <iostream>
using namespace decodium::ft2link;
int main(){for(int n:{0,222,223,1134,1135,4096,4098}){std::vector<std::uint8_t> data(n);for(int i=0;i<n;++i)data[i]=static_cast<std::uint8_t>(i*197+11);auto coded=fastFecEncode(data);std::cout.write(reinterpret_cast<char const*>(coded.data()),coded.size());std::vector<float> likelihood(coded.size());for(size_t i=0;i<coded.size();++i)likelihood[i]=coded[i]?-4.f:4.f;std::vector<std::uint8_t> decoded;assert(fastFecDecode(likelihood,&decoded));assert(decoded==data);for(size_t i=0;i<10;++i)likelihood[i]=-likelihood[i];assert(fastFecDecode(likelihood,&decoded));assert(decoded==data);}}
