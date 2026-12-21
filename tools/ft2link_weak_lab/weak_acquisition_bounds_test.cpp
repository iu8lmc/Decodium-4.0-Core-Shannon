#include "lib/ft2link/FT2LinkWeakModem.hpp"
#include <cassert>
#include <limits>
using namespace decodium::ft2link;
int main(){for(size_t n: {0u,599u,600u,700u,1200u,4859u,4860u,6000u})for(size_t start: {0ul,1ul,99ul,std::numeric_limits<size_t>::max()}){std::vector<std::complex<double>> x(n);WeakAcquisition a{};assert(!weakAcquire(x,start,&a));}}
