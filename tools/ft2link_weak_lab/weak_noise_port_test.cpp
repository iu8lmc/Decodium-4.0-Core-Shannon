#include "lib/ft2link/FT2LinkWeakModem.hpp"
#include <cmath>
#include <complex>
#include <iostream>
#include <random>
using namespace decodium::ft2link;
int main(){std::mt19937 rng(48152);std::normal_distribution<double> normal(0.,1.); WeakData d{};for(int i=0;i<24;i++)d[i]=i;std::vector<std::uint8_t> ctx{'O','P','E','N'};auto p=weakPack(100,d,ctx);
for(double snr:{-18.,-21.,-24.}) {int ok=0,acq=0; for(int trial=0;trial<100;trial++){auto w=weakModulate(p,5,0);std::vector<std::complex<double>> y(420+w.size()+1200);double sigma=std::sqrt(1200./(2*2500.)*std::pow(10.,-snr/10));for(auto& x:y)x={sigma*normal(rng),sigma*normal(rng)};for(size_t i=0;i<w.size();i++)y[420+i]+=std::sqrt(5.)*w[i]*std::polar(1.,.6+2*3.141592653589793*1.37*i/1200);Fec64Payload out{};WeakAcquisition a{};acq+=weakAcquire(y,1200,&a)&&a.start>=418&&a.start<=422;ok+=weakReceive(y,1200,ctx,&out,&a)&&out==p;}std::cout<<snr<<" acquired="<<acq<<" decoded="<<ok<<"/100\n";}}
