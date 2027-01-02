#include "Detector/JT9WideDecoder.hpp"
#include "Detector/LegacyJtDecodeWorker.hpp"
#include "src/bridge/DecodiumBridgeTxWave.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QtGlobal>
#include <cstring>
#include <cstdio>

int main(int argc,char**argv)
{
  QCoreApplication app(argc,argv);QVector<short> audio(720000,0);
  if(argc>1){QFile f(QString::fromLocal8Bit(argv[1]));if(!f.open(QIODevice::ReadOnly))return 2;auto bytes=f.readAll();if(bytes.size()!=audio.size()*int(sizeof(short)))return 3;std::memcpy(audio.data(),bytes.constData(),size_t(bytes.size()));}
  else {QString error;auto wave=buildTxWaveformForMessage("JT9","CQ K1ABC FN42",1500,60.0,&error);if(wave.isEmpty())return 4;for(int i=0;i<wave.size()/4&&i+12000<audio.size();++i)audio[i+12000]=short(qBound(-32767,qRound(wave.at(i*4)*22000.0f),32767));}
  auto audioDigest=[&](){return QCryptographicHash::hash(QByteArray(reinterpret_cast<char const*>(audio.constData()),audio.size()*int(sizeof(short))),QCryptographicHash::Sha256);};auto original=audioDigest();
  for(int mode : {1,2,3,4})for(float offset : {0.1f,8.0f,13.0f}) {
    auto result=decodium::jt9wide::detail::compute_softsym(audio,offset,1500.0f,50.0f,mode);
    auto hash=QCryptographicHash::hash(QByteArray(reinterpret_cast<char const*>(result.soft.data()),int(result.soft.size())),QCryptographicHash::Sha256).toHex();
    std::printf("mode=%d offset=%.1f ok=%d dt=%.6f snr=%d bits=%s unchanged=%d\n",mode,double(offset),result.ok,double(result.xdt1),result.nsnr,hash.constData(),original==audioDigest());
    if(original!=audioDigest())return 5;
  }
  if(argc>2){QFile f(QString::fromLocal8Bit(argv[2]));if(!f.open(QIODevice::ReadOnly))return 6;auto bytes=f.readAll();if(bytes.size()!=184*6827*int(sizeof(float)))return 7;for(int mode : {1,2,3,4}){decodium::legacyjt::DecodeRequest req;req.mode="JT9";req.nsubmode=mode;req.audio=audio;req.ss.resize(184*6827);std::memcpy(req.ss.data(),bytes.constData(),size_t(bytes.size()));req.nfqso=1500;req.ntol=100;auto rows=decodium::jt9wide::decode_wide_jt9(req);std::printf("mode=%d decoded=%lld\n",mode,static_cast<long long>(rows.size()));for(auto const& row:rows)std::printf("%s\n",qPrintable(row));}}
  return 0;
}
