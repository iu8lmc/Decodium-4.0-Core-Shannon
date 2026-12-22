#include "lib/ft2link/FT2LinkWeakModem.hpp"
#include <iostream>
#include <random>
using namespace decodium::ft2link;
int main(){std::mt19937 g(48253);std::normal_distribution<double> n(0.,1.);int detections=0,accepted=0;for(int trial=0;trial<100;++trial){std::vector<std::complex<double>> x(55000);for(auto& y:x)y={n(g),n(g)};WeakAcquisition a{};Fec64Payload p{};detections+=weakAcquire(x,1200,&a);accepted+=weakReceive(x,1200,{},&p,&a);}std::cout<<"noise 100 acquisition "<<detections<<" accepted "<<accepted<<"\n";}
