#include "lib/ft2link/FT2LinkMidModem.hpp"
#include <cassert>
#include <cmath>
#include <complex>
#include <iostream>
#include <random>
using namespace decodium::ft2link;
int main(){std::mt19937 rng(19022);std::normal_distribution<double> gauss;double target[]{-10,-7,-4,0,5,10};for(int level=0;level<6;++level){std::vector<std::uint8_t> data(236);for(auto& x:data)x=rng();auto wave=midModulate(data,level);double power=0;for(auto x:wave)power+=std::norm(x);power/=wave.size();double sigma=std::sqrt(power*1200./(2*2500.)*std::pow(10.,-target[level]/10));int ok=0,bad=0;for(int t=0;t<20;++t){std::vector<std::complex<double>> input(137+wave.size()+1200);for(auto& x:input)x={sigma*gauss(rng),sigma*gauss(rng)};for(size_t i=0;i<wave.size();++i)input[137+i]+=wave[i]*std::polar(1.,.82+2*3.141592653589793*1.37*i/1200);std::vector<std::uint8_t> out;MidAcquisition a{};bool got=midReceive(input,1200,&out,&a);ok+=got&&out==data;bad+=got&&out!=data;}std::cout<<level<<" correct="<<ok<<" wrong="<<bad<<"/20"<<std::endl;assert(!bad);}}
