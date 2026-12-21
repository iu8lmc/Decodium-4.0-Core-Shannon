#include "lib/ft2link/FT2LinkFastFec.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
namespace decodium { namespace ft2link { namespace {
#include "lib/ft2link/FT2LinkFastTables.inc"
constexpr int lift=456, info=1824, coded=2280, bytes=228;
constexpr int shifts[4][3]={{0,7,120},{0,44,172},{0,62,187},{0,91,222}};
unsigned short const* permutation(int words){if(words==1)return fastPermutation1;if(words==5)return fastPermutation5;if(words==18)return fastPermutation18;throw std::invalid_argument("invalid FEC size");}
std::uint32_t crc(std::uint8_t const* data,std::size_t n){std::uint32_t c=0xffffffffu;for(std::size_t i=0;i<n;++i){c^=data[i];for(int j=0;j<8;++j)c=(c>>1)^((c&1u)?0xedb88320u:0u);}return c^0xffffffffu;}
std::array<int,14> edges(int row){std::array<int,14> e{};int n=0;for(int group=0;group<4;++group)for(int j=0;j<3;++j)e[n++]=group*lift+(row+shifts[group][j])%lift;e[12]=info+row;e[13]=row?info+row-1:coded;return e;}
bool unpack(std::vector<unsigned char> const& hard,int words,std::vector<std::uint8_t>* out){
 std::vector<std::uint8_t> raw(words*bytes,0);for(int b=0;b<words*info;++b)raw[b/8]|=hard[b]<<(7-b%8);for(std::size_t i=0;i<raw.size();++i)raw[i]^=fastMask[i];
 auto n=(static_cast<std::size_t>(raw[0])<<8)|raw[1];if(n>raw.size()-6)return false;auto c=crc(raw.data(),raw.size()-4);for(int i=0;i<4;++i)if(raw[raw.size()-4+i]!=((c>>(24-i*8))&255))return false;
 out->assign(raw.begin()+2,raw.begin()+2+n);return true;
}
}
int fastFecWords(std::size_t n){if(n>4098)throw std::invalid_argument("FEC payload exceeds 4098 bytes");return n+6<=228?1:n+6<=1140?5:18;}
std::vector<std::uint8_t> fastFecEncode(std::vector<std::uint8_t> const& payload){
 auto words=fastFecWords(payload.size());std::vector<std::uint8_t> raw(words*bytes,0);raw[0]=payload.size()>>8;raw[1]=payload.size()&255;std::copy(payload.begin(),payload.end(),raw.begin()+2);auto c=crc(raw.data(),raw.size()-4);for(int i=0;i<4;++i)raw[raw.size()-4+i]=(c>>(24-i*8))&255;
 for(std::size_t i=0;i<raw.size();++i)raw[i]^=fastMask[i];
 std::vector<std::uint8_t> unpermuted(words*coded,0);
 for(int w=0;w<words;++w){auto* dest=unpermuted.data()+w*coded;for(int b=0;b<info;++b)dest[b]=(raw[w*bytes+b/8]>>(7-b%8))&1;unsigned parity=0;for(int r=0;r<lift;++r){auto e=edges(r);for(int i=0;i<12;++i)parity^=dest[e[i]];dest[info+r]=parity;}}
 auto perm=permutation(words);std::vector<std::uint8_t> out(unpermuted.size());for(std::size_t i=0;i<out.size();++i)out[i]=unpermuted[perm[i]];return out;
}
bool fastFecDecode(std::vector<float> const& llr,std::vector<std::uint8_t>* payload,int maxIterations){
 if(!payload || maxIterations<0 || (llr.size()!=coded && llr.size()!=5*coded && llr.size()!=18*coded))return false;
 int words=static_cast<int>(llr.size()/coded);auto perm=permutation(words);std::vector<float> channel(words*(coded+1),0);for(std::size_t i=0;i<llr.size();++i){if(!std::isfinite(llr[i]))return false;auto k=perm[i];channel[(k/coded)*(coded+1)+(k%coded)]=llr[i];}
 std::vector<unsigned char> hard(words*info);for(int w=0;w<words;++w)for(int b=0;b<info;++b)hard[w*info+b]=channel[w*(coded+1)+b]<0;
 std::vector<std::uint8_t> candidate;if(unpack(hard,words,&candidate)){*payload=std::move(candidate);return true;}
 for(int w=0;w<words;++w){float* ch=channel.data()+w*(coded+1);ch[coded]=1.e5f;std::array<std::array<float,14>,lift> incoming{},outgoing{};for(int r=0;r<lift;++r){auto e=edges(r);for(int j=0;j<14;++j)incoming[r][j]=ch[e[j]];}
  for(int iteration=0;iteration<maxIterations;++iteration){
   // The extrinsic minimum excludes the current edge. Computing both
   // minima in one pass also preserves ties and zero-valued messages.
   for(int r=0;r<lift;++r) {
     float first=1.e30f,second=1.e30f;
     int minimum=-1;
     bool parity=false;
     for(int j=0;j<14;++j) {
       float v=incoming[r][j];
       parity^=v<0;
       float a=std::abs(v);
       if(a<first){second=first;first=a;minimum=j;}
       else if(a<second)second=a;
     }
     for(int j=0;j<14;++j) {
       bool sign=parity!=(incoming[r][j]<0);
       outgoing[r][j]=(sign?-.8f:.8f)*(j==minimum?second:first);
     }
   }
   std::array<float,coded+1> belief{};std::copy(ch,ch+coded+1,belief.begin());for(int r=0;r<lift;++r){auto e=edges(r);for(int j=0;j<14;++j)if(e[j]!=coded)belief[e[j]]+=outgoing[r][j];}
   bool valid=true;for(int r=0;r<lift;++r){auto e=edges(r);bool parity=false;for(int j=0;j<14;++j)parity^=belief[e[j]]<0;if(parity)valid=false;for(int j=0;j<14;++j)incoming[r][j]=belief[e[j]]-outgoing[r][j];}
   for(int b=0;b<info;++b)hard[w*info+b]=belief[b]<0;
   if(valid)break;
  }
 }
 if(!unpack(hard,words,&candidate))return false;
 *payload=std::move(candidate);
 return true;
}
}}
