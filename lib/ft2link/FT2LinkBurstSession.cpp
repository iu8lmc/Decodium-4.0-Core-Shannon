#include "lib/ft2link/FT2LinkBurstSession.hpp"
#include "lib/ft2link/FT2LinkFastModem.hpp"
#include <algorithm>
#include <stdexcept>
namespace decodium { namespace ft2link { namespace {
std::uint32_t crc(std::uint8_t const* data,std::size_t length) {
 std::uint32_t c=0xffffffffu;for(std::size_t i=0;i<length;++i){c^=data[i];for(int j=0;j<8;++j)c=(c>>1)^((c&1u)?0xedb88320u:0u);}return c^0xffffffffu;
}
std::uint16_t u16(std::uint8_t const* p){return (static_cast<std::uint16_t>(p[0])<<8)|p[1];}
std::uint32_t u32(std::uint8_t const* p){return (static_cast<std::uint32_t>(p[0])<<24)|(static_cast<std::uint32_t>(p[1])<<16)|(static_cast<std::uint32_t>(p[2])<<8)|p[3];}
void put16(std::uint8_t* p,std::size_t n){p[0]=(n>>8)&255;p[1]=n&255;}
void put32(std::uint8_t* p,std::uint32_t n){for(int i=0;i<4;++i)p[i]=(n>>(24-8*i))&255;}
std::vector<std::uint8_t> dataContext(Fec64Payload const& header){std::vector<std::uint8_t> result{'D','A','T','A'};result.insert(result.end(),header.begin(),header.begin()+26);return result;}
Fec64Payload token(Fec64Payload const& header,std::vector<std::uint8_t> const& bytes,std::size_t length){
 Fec64Payload result{};result[0]='F';result[1]='3';result[2]='A';result[3]='C';result[4]='K';std::copy_n(header.begin(),17,result.begin()+5);put16(result.data()+22,length);put32(result.data()+24,crc(bytes.data(),length));return result;
}
}

bool burstStationPair(std::string const& localCall,std::string const& remoteCall,BurstId* local,BurstId* remote){
 if(!local || !remote)return false;
 auto encode=[](std::string const& text,BurstId* out){
  std::size_t first=0,last=text.size();while(first<last && text[first]==' ')++first;while(last>first && text[last-1]==' ')--last;
  if(last-first==0 || last-first>12)return false;
  std::uint32_t hash=2166136261u;
  for(std::size_t i=first;i<last;++i){unsigned char c=static_cast<unsigned char>(text[i]);if(c>='a'&&c<='z')c=static_cast<unsigned char>(c-'a'+'A');if(!((c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='/'||c=='-'))return false;hash=(hash^c)*16777619u;}
  *out={{static_cast<std::uint8_t>(hash>>16),static_cast<std::uint8_t>(hash>>8),static_cast<std::uint8_t>(hash)}};return true;
 };
 BurstId a{},b{};if(!encode(localCall,&a)||!encode(remoteCall,&b)||a==b)return false;
 *local=a;*remote=b;return true;
}
std::vector<std::vector<std::uint8_t>> burstSegments(Fec64Payload const& hello,std::vector<std::uint8_t> const& message,std::size_t offset,int mode){
 if(mode<6 || mode>16 || offset<9 || offset>=message.size() || message.size()>65535 || !weakCheck(hello,{'O','P','E','N'}) || message.size()!=u16(hello.data()+9) || crc(message.data(),message.size())!=u32(hello.data()+13))throw std::invalid_argument("invalid FT2-Link segment context");
 std::size_t capacity=mode<12 ? (mode>=8?960:236)-10 : 4098-10;
 std::size_t maxCount=mode>=14?5:mode==13?2:1;
 auto const remaining=message.size()-offset;
 std::size_t count=std::min(maxCount,(remaining+capacity-1)/capacity);
 std::array<std::size_t,5> sizes{};
 sizes.fill(capacity);
 // Minimise the final group's airtime without introducing another ACK.
 // Enumerate the three existing FEC lengths, largest first. Full groups
 // retain their original sizes and retransmissions still use byte offsets.
 if(maxCount>1 && remaining<capacity*maxCount) {
   int const bits=mode==16?10:mode%2?8:6;
   auto const large=fastFrameSampleCount(bits,18);
   auto const medium=fastFrameSampleCount(bits,5);
   auto const small=fastFrameSampleCount(bits,1);
   auto best=large*maxCount;
   for(std::size_t a=0;a<=maxCount;++a)for(std::size_t b=0;b<=maxCount-a;++b) {
     auto bytes=a*capacity+b*1124;
     if(bytes>=remaining && bytes-remaining>=(b?1124:capacity))continue;
     auto c=bytes>=remaining?0:(remaining-bytes+211)/212;
     if(a+b+c>maxCount)continue;
     auto cost=a*large+b*medium+c*small;
     if(cost>best || (cost==best && a+b+c>=count))continue;
     best=cost;
     count=a+b+c;
     for(std::size_t j=0;j<count;++j)sizes[j]=j<a?capacity:j<a+b?1124:212;
   }
 }
 std::vector<std::vector<std::uint8_t>> packets;packets.reserve(count);
 auto signature=crc(hello.data(),26);
 for(std::size_t i=0;i<count;++i){auto n=std::min(sizes[i],message.size()-offset);std::vector<std::uint8_t> part(10+n);put32(part.data(),signature);put16(part.data()+4,offset);put16(part.data()+6,n);part[8]=mode;part[9]=count-i;std::copy_n(message.begin()+offset,n,part.begin()+10);packets.push_back(std::move(part));offset+=n;}
 return packets;
}
Fec64Payload burstAckToken(Fec64Payload const& hello,std::vector<std::uint8_t> const& message,std::size_t confirmedBytes){
 if(!weakCheck(hello,{'O','P','E','N'}) || confirmedBytes>message.size() || message.size()!=u16(hello.data()+9) || crc(message.data(),message.size())!=u32(hello.data()+13)) throw std::invalid_argument("invalid FT2-Link confirmation context");
 return token(hello,message,confirmedBytes);
}
Fec64Payload burstHello(std::uint16_t session,BurstId source,BurstId destination,std::vector<std::uint8_t> const& message,int transferId){
 if(message.empty()||message.size()>65535 || transferId < -1 || transferId > 65535)throw std::invalid_argument("invalid FT2-Link message size or transfer id");
 WeakData data{};data[0]=transferId<0?0xa0:0xa1;std::copy(source.begin(),source.end(),data.begin()+1);std::copy(destination.begin(),destination.end(),data.begin()+4);put16(data.data()+7,message.size());put16(data.data()+9,transferId<0?message.size():static_cast<std::size_t>(transferId));put32(data.data()+11,crc(message.data(),message.size()));std::copy_n(message.begin(),std::min<std::size_t>(9,message.size()),data.begin()+15);return weakPack(session,data,{'O','P','E','N'});
}
Fec64Payload burstData(std::uint16_t session,Fec64Payload const& hello,std::vector<std::uint8_t> const& message,std::size_t offset){
 if(offset<9 || offset>=message.size() || message.size()>65535 || !weakCheck(hello,{'O','P','E','N'}) || u16(hello.data())!=session)throw std::invalid_argument("invalid FT2-Link data offset or session");
 WeakData data{};std::copy_n(message.begin()+offset,std::min<std::size_t>(24,message.size()-offset),data.begin());return weakPack(static_cast<std::uint16_t>(session+offset+1),data,dataContext(hello));
}
BurstReceiver::BurstReceiver(BurstId source,BurstId destination):source_(source),destination_(destination){}
BurstReceiver::BurstReceiver(BurstId source,BurstId destination,std::uint16_t expectedSession):source_(source),destination_(destination),hasExpectedSession_(true),expectedSession_(expectedSession){}
std::vector<std::uint8_t> BurstReceiver::weakContext() const {return open_?dataContext(header_):std::vector<std::uint8_t>{'O','P','E','N'};}
BurstReply BurstReceiver::append(std::size_t offset,std::uint8_t const* data,std::size_t length){
 if(!length || offset>received_.size() || offset+length>size_)return {};
 auto overlap=std::min(length,received_.size()-offset);
 if(!std::equal(data,data+overlap,received_.begin()+offset))return {};
 auto candidate=received_;candidate.insert(candidate.end(),data+overlap,data+length);
 if(candidate.size()==size_ && crc(candidate.data(),candidate.size())!=expectedCrc_)return {};
 received_=std::move(candidate);complete_=received_.size()==size_;
 return {true,overlap==length,complete_,token(header_,received_,offset+length)};
}
BurstReply BurstReceiver::accept(Fec64Payload const& packet){
 if(!open_ || packet==header_){
  if(!weakCheck(packet,{'O','P','E','N'}) || (hasExpectedSession_ && u16(packet.data())!=expectedSession_) || (packet[2]!=0xa0 && packet[2]!=0xa1) || !std::equal(source_.begin(),source_.end(),packet.begin()+3) || !std::equal(destination_.begin(),destination_.end(),packet.begin()+6))return {};
  auto n=u16(packet.data()+9);if(!n || (packet[2]==0xa0 && n!=u16(packet.data()+11)))return {};
  if(!open_){header_=packet;session_=u16(packet.data());size_=n;expectedCrc_=u32(packet.data()+13);open_=true;}
  auto reply=append(0,packet.data()+17,std::min<std::size_t>(9,n));if(!reply.accepted && received_.empty())open_=false;return reply;
 }
 if(!weakCheck(packet,dataContext(header_)))return {};
 auto offset=static_cast<std::uint16_t>(u16(packet.data())-session_-1);if(offset>=size_)return {};
 return append(offset,packet.data()+2,std::min<std::size_t>(24,size_-offset));
}
BurstReply BurstReceiver::acceptFastGreeting(std::vector<std::uint8_t> const& packet){
 if(packet.size()<30)return {};
 Fec64Payload header{};std::copy_n(packet.begin(),30,header.begin());
 if(!weakCheck(header,{'O','P','E','N'}) || (hasExpectedSession_ && u16(header.data())!=expectedSession_) || (header[2]!=0xa0 && header[2]!=0xa1) || !std::equal(source_.begin(),source_.end(),header.begin()+3) || !std::equal(destination_.begin(),destination_.end(),header.begin()+6))return {};
 auto n=u16(header.data()+9);if(!n || (header[2]==0xa0 && n!=u16(header.data()+11)) || packet.size()<30+n-std::min<std::size_t>(9,n))return {};
 if(open_ && header!=header_)return {};
 bool const wasOpen=open_;
 if(!wasOpen){header_=header;session_=u16(header.data());size_=n;expectedCrc_=u32(header.data()+13);open_=true;}
 std::vector<std::uint8_t> data(header.begin()+17,header.begin()+17+std::min<std::size_t>(9,n));data.insert(data.end(),packet.begin()+30,packet.begin()+30+(n-data.size()));
 auto reply=append(0,data.data(),data.size());if(!reply.accepted && !wasOpen){open_=false;header_={};}return reply;
}
BurstReply BurstReceiver::acceptSegments(std::vector<std::vector<std::uint8_t>> const& segments,bool wide){
 if(!open_ || segments.empty() || segments.size()>5 || segments.front().size()<10)return {};
 auto const& first=segments.front();auto offset=u16(first.data()+4);auto mode=first[8];
 if(mode<6 || mode>16 || wide!=(mode>=14))return {};
 std::vector<std::uint8_t> data;
 for(std::size_t i=0;i<segments.size();++i){auto const& p=segments[i];if(p.size()<10)return {};auto n=u16(p.data()+6);if(u32(p.data())!=crc(header_.data(),26) || u16(p.data()+4)!=offset+data.size() || p[8]!=mode || p[9]!=segments.size()-i || !n || n>p.size()-10)return {};data.insert(data.end(),p.begin()+10,p.begin()+10+n);}
 return append(offset,data.data(),data.size());
}

}}
