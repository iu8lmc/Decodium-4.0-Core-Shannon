#ifdef NDEBUG
#undef NDEBUG
#endif
#include "Detector/PrimeMonitor.hpp"
#include <cassert>
int main() {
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
