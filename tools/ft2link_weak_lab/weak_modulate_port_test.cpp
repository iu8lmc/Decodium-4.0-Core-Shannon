#include "lib/ft2link/FT2LinkWeakModem.hpp"
#include <iostream>
using namespace decodium::ft2link;
int main() { Fec64Payload p {}; for(int i=0;i<30;++i) p[i]=i; for(int l=0;l<6;++l) for(int r=0;r<2;++r) { auto w=weakModulate(p,l,r); std::cout.write(reinterpret_cast<char const*>(w.data()),w.size()*sizeof(double)); } }
