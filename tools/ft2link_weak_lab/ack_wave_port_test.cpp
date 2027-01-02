#include "lib/ft2link/FT2LinkAck.hpp"
#include <iostream>
using namespace decodium::ft2link;
int main(){Fec64Payload p{};for(int i=0;i<30;++i)p[i]=i;for(int level=0;level<6;++level){auto x=acknowledgementWave(p,level);std::cout.write(reinterpret_cast<char const*>(x.data()),x.size()*sizeof(double));}}
