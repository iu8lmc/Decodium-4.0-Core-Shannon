#include "lib/ft2link/FT2LinkFec64.hpp"
#include <cassert>
using namespace decodium::ft2link;
int main() {
  Fec64Payload p {}; for (int i=0;i<30;++i) p[i]=i;
  Fec64Codeword const expected {{0,0,4,2,0,48,16,5,1,32,28,8,2,16,40,11,3,0,52,14,3,49,0,17,4,33,12,20,5,17,24,23,6,1,36,26,6,49,48,29,33,41,7,19,49,36,29,19,3,43,48,58,23,18,25,0,41,20,43,49,34,24,3,0,53,53,1,2,7,26,52,37,19,3,21,17,44,37,47,34}};
  auto w=fec64Encode(p); assert(w==expected); assert(fec64Valid(w));
  Fec64Scores scores {}; for(auto& row:scores) row.fill(-12.);
  for(int i=0;i<80;++i) scores[i][w[i]]=0.;
  Fec64Payload decoded {}; assert(fec64Decode(scores, &decoded)); assert(decoded==p);
  for(int i=0;i<8;++i) { scores[i][w[i]]=-1.; scores[i][w[i]^1]=0.; }
  assert(fec64Decode(scores, &decoded)); assert(decoded==p);
  for (int i=0;i<80;++i) { auto damaged=w; damaged[i]^=1; assert(!fec64Valid(damaged)); }
}
