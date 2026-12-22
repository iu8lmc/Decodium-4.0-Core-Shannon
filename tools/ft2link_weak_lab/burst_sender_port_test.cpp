#include "lib/ft2link/FT2LinkBurstSender.hpp"
#include <cassert>
#include <limits>
using namespace decodium::ft2link;
int main(){BurstId src{{'T','X','1'}},dst{{'R','X','1'}};
 for(bool wide:{false,true})for(double snr:{-24.,-8.,0.,16.,25.,30.}){std::vector<std::uint8_t> data(20000);for(size_t i=0;i<data.size();++i)data[i]=i*197+11;BurstSender sender(65529,src,dst,data,wide);BurstReceiver receiver(src,dst);int turns=0;bool lost=false;
 while(!sender.complete()){BurstAttempt a{};assert(sender.prepare(&a));BurstReply r{};if(a.mode<6)r=receiver.accept(a.weakPacket);else if(a.opening)r=receiver.acceptFastGreeting(a.segments.front());else r=receiver.acceptSegments(a.segments,a.mode>=14);assert(r.accepted);assert(r.token==a.expectedAck);auto wrong=a.expectedAck;wrong[4]^=1;assert(!sender.confirm(wrong,snr));assert(!sender.confirm(a.expectedAck,std::numeric_limits<double>::quiet_NaN()));if(turns==1 && !lost){lost=true;sender.timeout();continue;}assert(sender.confirm(r.token,snr));assert(!sender.confirm(r.token,snr));assert(++turns<1000);}
 assert(!sender.failed() && receiver.complete() && receiver.message()==data);}
 for(int recent:{6,8,13,15})for(int count:{1,9,10,200}) {std::vector<std::uint8_t> data(count,42);BurstSender s(12,src,dst,data,true,recent);BurstReceiver r(src,dst);BurstAttempt a{};assert(s.prepare(&a));auto response=a.mode>=6?r.acceptFastGreeting(a.segments.front()):r.accept(a.weakPacket);assert(response.accepted);assert(s.confirm(response.token,30));if(count<=9 || a.mode>=6)assert(s.complete() && r.complete() && r.message()==data);}
 BurstSender fail(1,src,dst,{1,2,3},false);for(int i=0;i<4;++i){BurstAttempt a{};assert(fail.prepare(&a));fail.timeout();}assert(fail.failed());BurstAttempt last{};assert(!fail.prepare(&last));
}
