#ifdef NDEBUG
#undef NDEBUG
#endif
#include "Detector/PrimeMonitor.hpp"
#include "Detector/PrimeProfile.hpp"
#include "Detector/PrimeSic.hpp"
#include <cassert>
int main() {
 // Exercise both transitions in one process, including cached DSP options.
 for (auto profile : {prime_profile::Standard, prime_profile::Advanced, prime_profile::Standard}) {
   prime_profile::mode.store(profile);
   bool const on = profile == prime_profile::Advanced;
   for (auto key : {"DECODIUM_LENS6", "DECODIUM_COOLER2", "DECODIUM_PRIMESIC42",
                    "DECODIUM_PRIME_RANK", "DECODIUM_PRIME_TRIPLE", "PRIME_COOLING"})
     assert(prime_profile::flag(key) == on);
   auto lens = prime_profile::option("DECODIUM_PRIMELENS79", "5");
   assert(on ? lens && std::string(lens) == "5" : !lens);
   assert(!prime_profile::option("V7_FULL", nullptr));
 }
 prime_profile::mode.store(prime_profile::External);
 using namespace prime_monitor;
 Session s;
 s.observe(123000,"CQ A",0,true);
 s.displayed("12:30:00","CQ  A",-11);
 s.displayed("123000","CQ A",-10);
 s.observe(123000,"CQ B",tag(Sic),false);
 s.observe(123000,"CQ B",tag(Lens),false);
 s.observe(123000,"CQ FILTERED",tag(Sync),false);
 s.displayed("123000","CQ B",-21);
 auto row=s.snapshot();
 assert(row.visible==2 && row.base==1 && row.extra==1 && row.minimum==-21 && row.sum==-32);
 assert(row.attributed[Sic]==1 && row.attributed[Lens]==1 && row.attributed[Sync]==0);
 s.observe(123000,"CQ B",0,true);
 s.displayed("123015","CQ B",-17);
 s.observe(123015,"CQ B",tag(Sync),false);
 row=s.snapshot();
 assert(row.extra==1 && row.base==2 && row.visible==3 && row.frames==2);
 assert(row.attributed[Sic]==0 && row.attributed[Sync]==1);
}
