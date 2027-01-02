#include "lib/ft2link/FT2LinkWeakModem.hpp"
#include <cassert>
#include <complex>
#include <iostream>
using namespace decodium::ft2link;
int main(){
 WeakData data{};for(int i=0;i<24;++i)data[i]=i*7;std::vector<std::uint8_t> context{'O','P','E','N'};auto packet=weakPack(123,data,context);
 for(int level=0;level<6;++level)for(int rv=0;rv<2;++rv){
  auto wave=weakModulate(packet,level,rv);assert(wave.size()==weakFrameSampleCount(level,rv));
  std::size_t offset=113;std::vector<std::complex<double>> full(offset+wave.size()+120);
  for(std::size_t i=0;i<wave.size();++i)full[offset+i]=wave[i]*std::polar(1.,.4+2*3.141592653589793*1.1*i/1200.);
  auto prefix=offset+weakPreambleSampleCount(level,rv)+120;std::vector<std::complex<double>> partial(full.begin(),full.begin()+prefix);
  WeakAcquisition early{},baselineInfo{},refined{};Fec64Payload baseline{},stream{};
  assert(weakAcquire(partial,200,&early));assert(early.level==level && early.redundancy==rv);
  assert(!weakReceiveAcquired(partial,early,context,&stream,&refined));
  assert(weakReceive(full,200,context,&baseline,&baselineInfo));
  assert(weakReceiveAcquired(full,early,context,&stream,&refined));assert(baseline==packet && stream==baseline);
  auto wrong=context;wrong[0]^=1;assert(!weakReceiveAcquired(full,early,wrong,&stream,&refined));
  std::cout<<"level="<<level<<" rv="<<rv<<" pre="<<weakPreambleSampleCount(level,rv)<<" frame="<<wave.size()<<'\n';
 }
}
