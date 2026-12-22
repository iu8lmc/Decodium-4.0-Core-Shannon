#include "lib/ft2link/FT2LinkFec64.hpp"
#include <array>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace decodium { namespace ft2link { namespace {
constexpr std::array<unsigned char,80> labels {{
54,30,38,16,14,16,24,34,38,34,45,62,41,36,40,37,
22,7,34,19,47,63,2,36,11,32,6,42,46,34,58,1,
14,23,48,19,9,20,36,31,27,3,32,35,48,13,32,47,
58,5,53,27,44,51,2,30,29,2,15,27,35,51,26,10,
62,2,23,18,27,41,44,58,55,35,54,48,26,8,11,3 }};
unsigned char mul(unsigned char a, unsigned char b) {
  unsigned char result = 0;
  for (int n=0; n<6; ++n) {
    if (b & 1u) result ^= a;
    a = static_cast<unsigned char>((a << 1) ^ ((a & 32u) ? 0x43u : 0u));
    b >>= 1;
  }
  return result;
}
std::pair<int,int> checks(int col) {
  int const i=(col%20)/5, k=col%5, j=(i+col/20+2)%4;
  return {i*5+k, 20+j*5+(k+i*j)%5};
}
using Matrix=std::array<std::array<unsigned char,80>,40>;
Matrix generator() {
  Matrix h {};
  for (int c=0;c<80;++c) { auto p=checks(c); h[p.first][c]=1; h[p.second][c]=labels[c]; }
  for (int r=0;r<40;++r) {
    int pivot=r; while (pivot<40 && !h[pivot][r+40]) ++pivot;
    if (pivot==40) throw std::logic_error("singular FT2-Link FEC matrix");
    std::swap(h[r],h[pivot]);
    unsigned char inverse=1; while (inverse<64 && mul(inverse,h[r][r+40])!=1) ++inverse;
    if (inverse==64) throw std::logic_error("invalid FT2-Link FEC coefficient");
    for (auto& x:h[r]) x=mul(inverse,x);
    for (int q=0;q<40;++q) if (q!=r) {
      auto const factor=h[q][r+40];
      for (int c=0;c<80;++c) h[q][c]^=mul(factor,h[r][c]);
    }
  }
  return h;
}
}
Fec64Codeword fec64Encode(Fec64Payload const& payload) {
  static const Matrix g=generator();
  Fec64Codeword result {};
  for (int i=0;i<40;++i) for (int b=0;b<6;++b) {
    int bit=i*6+b; result[i]=static_cast<unsigned char>((result[i]<<1)|((payload[bit/8]>>(7-bit%8))&1));
  }
  for (int r=0;r<40;++r) for(int c=0;c<40;++c) result[40+r]^=mul(g[r][c],result[c]);
  return result;
}
bool fec64Valid(Fec64Codeword const& word) {
  std::array<unsigned char,40> sum {};
  for (int c=0;c<80;++c) {
    if (word[c]>=64) return false;
    auto p=checks(c); sum[p.first]^=word[c]; sum[p.second]^=mul(labels[c],word[c]);
  }
  for(auto value:sum) if(value) return false;
  return true;
}
bool fec64Decode(Fec64Scores const& scores, Fec64Payload* output, int maxIterations) {
  if (!output || maxIterations < 0) return false;
  using Prob = std::array<double, 64>;
  std::array<Prob,80> channel {};
  std::array<std::array<Prob,80>,2> incoming {}, extrinsic {};
  std::array<std::array<int,4>,40> edges {};
  std::array<int,40> counts {};
  bool informative=false;
  for(int c=0;c<80;++c) {
    auto const mm=std::minmax_element(scores[c].begin(),scores[c].end());
    if (!std::isfinite(*mm.first) || !std::isfinite(*mm.second)) return false;
    informative |= *mm.first != *mm.second;
    for(int x=0;x<64;++x) incoming[0][c][x]=incoming[1][c][x]=channel[c][x]=std::exp(std::max(-100.,scores[c][x]-*mm.second));
    auto check=checks(c); edges[check.first][counts[check.first]++]=c; edges[check.second][counts[check.second]++]=c;
  }
  if (!informative) return false;
  auto hard=[&]() {
    Fec64Codeword word {};
    for(int c=0;c<80;++c) {
      double best=-1.;
      for(int x=0;x<64;++x) {
        double value=incoming[0][c][x]*extrinsic[0][c][x];
        if(value>best) { best=value; word[c]=static_cast<unsigned char>(x); }
      }
    }
    if(!fec64Valid(word)) return false;
    output->fill(0);
    for(int bit=0;bit<240;++bit) (*output)[bit/8] |= ((word[bit/6]>>(5-bit%6))&1)<<(7-bit%8);
    return true;
  };
  for(auto& side:extrinsic) for(auto& row:side) row.fill(1.);
  if(hard()) return true;
  for(int iter=0;iter<maxIterations;++iter) {
    for(int check=0;check<40;++check) {
      int side=check/20; std::array<Prob,4> transforms {};
      for(int edge=0;edge<4;++edge) {
        int col=edges[check][edge]; auto coeff=side ? labels[col] : 1;
        for(int x=0;x<64;++x) transforms[edge][mul(coeff,x)]=incoming[side][col][x];
        for(int step=1;step<64;step*=2) for(int base=0;base<64;base+=2*step) for(int j=0;j<step;++j) {
          auto a=transforms[edge][base+j],b=transforms[edge][base+j+step];
          transforms[edge][base+j]=a+b; transforms[edge][base+j+step]=a-b;
        }
      }
      for(int edge=0;edge<4;++edge) {
        Prob v; v.fill(1.);
        for(int other=0;other<4;++other) if(other!=edge) for(int x=0;x<64;++x) v[x]*=transforms[other][x];
        for(int step=1;step<64;step*=2) for(int base=0;base<64;base+=2*step) for(int j=0;j<step;++j) {
          auto a=v[base+j],b=v[base+j+step]; v[base+j]=a+b; v[base+j+step]=a-b;
        }
        auto top=*std::max_element(v.begin(),v.end()); if (!(top>0) || !std::isfinite(top)) return false;
        int col=edges[check][edge]; auto coeff=side ? labels[col] : 1;
        for(int x=0;x<64;++x) extrinsic[side][col][x]=std::max(1e-14,v[mul(coeff,x)]/top);
      }
    }
    for(int side=0;side<2;++side) for(int c=0;c<80;++c) {
      double sum=0.; for(int x=0;x<64;++x) { incoming[side][c][x]=channel[c][x]*extrinsic[1-side][c][x]; sum+=incoming[side][c][x]; }
      if (!(sum>0) || !std::isfinite(sum)) return false;
      for(auto& value:incoming[side][c]) value/=sum;
    }
    if(hard()) return true;
  }
  return false;
}

}}
