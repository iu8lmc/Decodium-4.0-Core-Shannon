#include "src/bridge/DecodiumBridgeTxWave.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QtGlobal>
#include <algorithm>
#include <array>
#include <cstring>
#include <cstdio>
#include <vector>

extern "C" void jt65_decode_batch_c(
 float*,int*,int*,int*,int*,int*,int*,int*,int*,int*,int*,int*,int*,int*,int*,int*,float*,int*,char*,char*,char*,int*,int*,int*,
 int*,int*,int*,int*,int*,int*,int*,float (*)[126][64],float (*)[63][64],float*,float*,float*,int*,float*,int*,int*,int*,float*,char (*)[22],int*,int*,int*,int*,int*,char (*)[80],int*);

int main(int argc,char**argv)
{
  QCoreApplication app(argc,argv);constexpr int n=52*12000;std::vector<float> samples(n,0.0f);
  if(argc>1){QFile f(QString::fromLocal8Bit(argv[1]));if(!f.open(QIODevice::ReadOnly))return 2;QByteArray raw=f.read(n*int(sizeof(short)));if(raw.size()!=n*int(sizeof(short)))return 3;for(int i=0;i<n;++i){short v=0;std::memcpy(&v,raw.constData()+i*int(sizeof(short)),sizeof(short));samples[i]=float(v);}}
  else {QString err;auto wave=buildTxWaveformForMessage("JT65","CQ K1ABC FN42",1500,60.0,&err);if(wave.isEmpty())return 4;for(int i=0;i<wave.size()/4&&i+12000<n;++i)samples[i+12000]=float(qBound(-32767,qRound(wave.at(i*4)*22000.0f),32767));quint32 noise=1;for(auto& x:samples){noise=1664525U*noise+1013904223U;x=float(qBound(-32767,int(x)+(int(noise>>16)-32768)/12,32767));}}
  auto digest=[&](){return QCryptographicHash::hash(QByteArray(reinterpret_cast<char const*>(samples.data()),int(samples.size()*sizeof(float))),QCryptographicHash::Sha256);};auto inputBefore=digest();
  int npts=n,newdat=1,nutc=1234,nf1=200,nf2=3000,nfqso=1500,ntol=150,nsubmode=0,minsync=0,nagain=0,n2pass=1,nrobust=0,ntrials=0,naggressive=0,ndepth=3,clearave=0,nexp=0,progress=0,apon=0;
  float delay=0;std::array<char,12> mycall{},hiscall{};std::array<char,6> grid{};mycall.fill(' ');hiscall.fill(' ');grid.fill(' ');
  int lastUtc=0,lastFreq=0,ring=0,clearAvg=1;std::array<int,64> iutc,nfsave{},nflipsave{};iutc.fill(-1);std::vector<float> s1(512*126*64,0),s3(64*63*64,0);std::array<float,64> dtsave{},syncsave{};
  std::array<float,50> rsync{},rdt{},rwidth{};std::array<int,50> rsnr{},rfreq{},rshift{},rflip{},rft{},rqual{},rnsmo{},rnsum{};std::array<std::array<char,22>,50> decoded{};std::array<std::array<char,80>,64> avgLines{};int nrecords=0,navg=0;
  jt65_decode_batch_c(samples.data(),&npts,&newdat,&nutc,&nf1,&nf2,&nfqso,&ntol,&nsubmode,&minsync,&nagain,&n2pass,&nrobust,&ntrials,&naggressive,&ndepth,&delay,&clearave,mycall.data(),hiscall.data(),grid.data(),&nexp,&progress,&apon,&lastUtc,&lastFreq,&ring,&clearAvg,iutc.data(),nfsave.data(),nflipsave.data(),reinterpret_cast<float (*)[126][64]>(s1.data()),reinterpret_cast<float (*)[63][64]>(s3.data()),dtsave.data(),syncsave.data(),rsync.data(),rsnr.data(),rdt.data(),rfreq.data(),rshift.data(),rflip.data(),rwidth.data(),reinterpret_cast<char (*)[22]>(decoded.data()),rft.data(),rqual.data(),rnsmo.data(),rnsum.data(),&nrecords,reinterpret_cast<char (*)[80]>(avgLines.data()),&navg);
  QCryptographicHash stateHash(QCryptographicHash::Sha256);
  auto add=[&](void const* data,qsizetype size){stateHash.addData(QByteArrayView(static_cast<char const*>(data),size));};
  for(int const* value:{&lastUtc,&lastFreq,&ring,&clearAvg,&nrecords,&navg})add(value,sizeof(*value));
  add(iutc.data(),sizeof(iutc));add(nfsave.data(),sizeof(nfsave));add(nflipsave.data(),sizeof(nflipsave));
  add(s1.data(),qsizetype(s1.size()*sizeof(float)));add(s3.data(),qsizetype(s3.size()*sizeof(float)));
  add(dtsave.data(),sizeof(dtsave));add(syncsave.data(),sizeof(syncsave));
  add(rsync.data(),sizeof(rsync));add(rsnr.data(),sizeof(rsnr));add(rdt.data(),sizeof(rdt));add(rfreq.data(),sizeof(rfreq));
  add(rshift.data(),sizeof(rshift));add(rflip.data(),sizeof(rflip));add(rwidth.data(),sizeof(rwidth));add(decoded.data(),sizeof(decoded));
  add(rft.data(),sizeof(rft));add(rqual.data(),sizeof(rqual));add(rnsmo.data(),sizeof(rnsmo));add(rnsum.data(),sizeof(rnsum));add(avgLines.data(),sizeof(avgLines));
  bool const unchanged=inputBefore==digest();std::printf("records=%d average=%d input_unchanged=%d state=%s\n",nrecords,navg,unchanged,stateHash.result().toHex().constData());bool found=false;for(int i=0;i<nrecords;++i){QByteArray text(decoded[i].data(),22);std::printf("%d %d %.3f %s\n",rfreq[i],rsnr[i],double(rdt[i]),text.constData());if(text.contains("CQ K1ABC FN42"))found=true;}
  if(!unchanged)return 5;
  if(argc==1&&!found)return 6;
  return 0;
}
