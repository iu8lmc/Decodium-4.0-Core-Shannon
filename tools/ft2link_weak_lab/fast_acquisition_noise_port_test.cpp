#include "lib/ft2link/FT2LinkFastModem.hpp"
#include <cassert>
#include <cmath>
#include <complex>
#include <iostream>
#include <random>
using namespace decodium::ft2link;
int main(){std::mt19937 rng(19022);std::normal_distribution<double> gauss;for(int bits:{6,8}){std::vector<std::uint8_t> data(4096);for(auto& x:data)x=rng();auto wave=fastModulate(data,bits);int ok=0,bad=0;double snr=bits==6?16:25;double power=0;for(auto x:wave)power+=std::norm(x);power/=wave.size();double sigma=std::sqrt(power*1200./(2*2500.)*std::pow(10.,-snr/10));for(int t=0;t<30;++t){std::vector<std::complex<double>> input(137+wave.size()+1200);for(auto& x:input)x={sigma*gauss(rng),sigma*gauss(rng)};for(size_t i=0;i<wave.size();++i)input[137+i]+=wave[i]*std::polar(1.,.82+2*3.141592653589793*1.37*i/1200);std::vector<std::uint8_t> out;FastAcquisition acq{};bool got=fastReceive(input,1200,&out,&acq);ok+=got&&out==data;bad+=got&&out!=data;}std::cout<<bits<<" bits correct="<<ok<<" wrong="<<bad<<"/30\n";assert(!bad);}}
