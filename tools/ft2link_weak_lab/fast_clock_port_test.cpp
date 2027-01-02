#include "lib/ft2link/FT2LinkFastModem.hpp"
#include <cassert>
#include <cmath>
#include <complex>
#include <iostream>
#include <random>
using namespace decodium::ft2link;
int main(){std::mt19937 rng(48152);std::normal_distribution<double> normal;for(int bits:{6,8})for(double ppm:{-50.,-20.,0.,20.,50.}){int ok=0,bad=0;for(int t=0;t<10;++t){std::vector<std::uint8_t> data(4096);for(auto& x:data)x=rng();auto wave=fastModulate(data,bits);std::vector<std::complex<double>> input(wave.size()+1500);double snr=bits==6?16:25;double power=0;for(auto x:wave)power+=std::norm(x);power/=wave.size();double sigma=std::sqrt(power*1200./(2*2500.)*std::pow(10.,-snr/10));for(auto& x:input)x={sigma*normal(rng),sigma*normal(rng)};for(size_t i=0;i<wave.size()-1;++i){double pos=i*(1.+ppm*1e-6);auto k=static_cast<size_t>(pos);if(k+1>=wave.size())break;double f=pos-k;input[137+i]+=(wave[k]*(1-f)+wave[k+1]*f)*std::polar(1.,.82+2*3.141592653589793*1.37*i/1200);}std::vector<std::uint8_t> out;FastAcquisition acq{};bool got=fastReceive(input,1200,&out,&acq);ok+=got&&out==data;bad+=got&&out!=data;}std::cout<<bits<<" bits ppm="<<ppm<<" correct="<<ok<<" wrong="<<bad<<"/10"<<std::endl;assert(!bad);}}
