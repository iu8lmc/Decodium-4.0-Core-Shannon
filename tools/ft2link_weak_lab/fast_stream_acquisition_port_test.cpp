#include "lib/ft2link/FT2LinkFastModem.hpp"
#include "lib/ft2link/FT2LinkMidModem.hpp"
#include <cassert>
#include <cmath>
#include <iostream>
using namespace decodium::ft2link;
int main(){
 for(int n:{56,116,236,960})for(int level=0;level<6;++level){
  std::vector<std::uint8_t> data(n);for(int i=0;i<n;++i)data[i]=i*197+11;auto wave=midModulate(data,level);assert(wave.size()==midFrameSampleCount(n,level));
  std::vector<std::complex<double>> input(137);for(std::size_t i=0;i<wave.size();++i)input.push_back(wave[i]*std::polar(.7,.82+2*3.141592653589793*1.37*i/1200));input.resize(input.size()+1200);
  std::vector<std::complex<double>> partial(input.begin(),input.begin()+137+480+60);MidAcquisition early{},baselineInfo{},refined{};std::vector<std::uint8_t> baseline,stream;
  assert(midAcquire(partial,200,&early));assert(early.start==137&&early.level==level&&early.length==static_cast<std::size_t>(n));
  assert(!midReceiveAcquired(partial,early,&stream,&refined));assert(midReceive(input,200,&baseline,&baselineInfo));assert(midReceiveAcquired(input,early,&stream,&refined));assert(stream==baseline&&stream==data);
 }
 for(int bits:{6,8})for(int n:{0,222,223,1134,1135,4096,4098}){
  std::vector<std::uint8_t> data(n);for(int i=0;i<n;++i)data[i]=i*197+11;auto wave=fastModulate(data,bits);int words=n<=222?1:n<=1134?5:18;assert(wave.size()==fastFrameSampleCount(bits,words));
  std::vector<std::complex<double>> input(137);for(std::size_t i=0;i<wave.size();++i)input.push_back(wave[i]*std::polar(.7,.82+2*3.141592653589793*1.37*i/1200));input.resize(input.size()+1200);
  std::vector<std::complex<double>> partial(input.begin(),input.begin()+137+684+60);FastAcquisition early{},baselineInfo{},refined{};std::vector<std::uint8_t> baseline,stream;
  assert(fastAcquire(partial,200,&early));assert(early.start==137&&early.bits==bits&&early.words==words);
  assert(!fastReceiveAcquired(partial,early,&stream,&refined));assert(fastReceive(input,200,&baseline,&baselineInfo));assert(fastReceiveAcquired(input,early,&stream,&refined));assert(stream==baseline&&stream==data);
 }
 std::cout<<"24 intermediate and 14 fast acquisitions match whole-buffer decoding\n";
}
