// Link src/bridge/CompactDecodeKeySet.cpp for the current implementation.
#include "src/bridge/CompactDecodeKeySet.h"
#include <QElapsedTimer>
#include <sys/resource.h>
#include <cstdio>
int main(int argc,char**argv){bool before=argc>1&&argv[1][0]=='b';CompactDecodeKeySet keys;for(int i=0;i<200000;++i)keys.insert(QStringLiteral("%1|%2|CQ W1XYZ FN31|0").arg(i/20,6,10,QChar('0')).arg(500+i%20));double total=0;for(int i=0;i<10;++i){CompactDecodeKeySet unrelatedBandJob;if(before)unrelatedBandJob=keys;QString key=QStringLiteral("new-%1").arg(i);QElapsedTimer t;t.start();keys.insert(key);total+=t.nsecsElapsed()/1e6;if(!keys.contains(key)||(!before&&!unrelatedBandJob.isEmpty())||(before&&unrelatedBandJob.contains(key)))return 2;}rusage u{};getrusage(RUSAGE_SELF,&u);std::printf("insert_mean_ms=%.4f rss=%lld count=%lld\n",total/10,(long long)u.ru_maxrss,(long long)keys.size());}
