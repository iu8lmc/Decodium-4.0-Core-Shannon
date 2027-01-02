#include "Detector/FT8DecodeWorker.hpp"
#include "Detector/Ft8PrimeRetry.hpp"
#include <QCoreApplication>
#include <QStandardPaths>
#include <QFile>
#include <QElapsedTimer>
#include <cstdio>
#include <cstring>
int main(int argc,char**argv){
 if(argc==3 && !strcmp(argv[1],"--ft8-prime-retry")) return decodium::prime8::isolatedMain(argc,argv);
 QCoreApplication app(argc,argv);
 QStandardPaths::setTestModeEnabled(true);
 app.setApplicationName("IU8LMC-WAV-AB");
 if(argc!=3)return 1;
 using namespace decodium::ft8;
 FT8DecodeWorker w;
 DecodeRequest r;
 QFile f(argv[1]); if(!f.open(QIODevice::ReadOnly))return 2;
 auto b=f.readAll(); if(b.size()!=360000)return 3;
 r.audio.resize(180000);memcpy(r.audio.data(),b.constData(),360000);
 r.nutc=atoi(argv[2]); r.availableSamples=180000;r.serial=1;
 r.nfa=50;r.nfb=3650;r.nfqso=1500;r.nftx=1500;r.ndepth=4;r.threadCount=1;
 r.mycall="IU8LMC";r.apMyCallEnabled=false;r.maxDecodeMs=7000;
 bool done=false;
 QObject::connect(&w,&FT8DecodeWorker::primeRecovery,[](QString,QString msg,int,double,int,double){printf("P\t%s\n",msg.toUtf8().constData());});
 QObject::connect(&w,&FT8DecodeWorker::decodedEntriesReady,[&](quint64,const QVector<DecodedEntry>& entries){
 for(const auto&e:entries)printf("D\t%d\t%d\t%.4f\t%.5f\t%s\n",e.snr,e.audioFrequency,e.dt,e.quality,e.message.toUtf8().constData());
 done=true;
 });
 QElapsedTimer tm;tm.start();w.markLatestDecodeSerial(1);w.decode(r);
 printf("END\t%lld\n",(long long)tm.elapsed());fflush(stdout);
 return done?0:4;
}