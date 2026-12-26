#include "Detector/JT9NarrowDecoder.hpp"
#include "Detector/LegacyJtAudioWindow.hpp"
#include "Detector/LegacyJtDecodeWorker.hpp"
#include "src/bridge/DecodiumBridgeTxWave.h"
#include <QCoreApplication>
#include <QFile>
#include <QCryptographicHash>
#include <cstring>
#include <QtGlobal>
#include <algorithm>
#include <cstdio>

int main(int argc,char**argv)
{
  QCoreApplication app(argc,argv);
  QString error;
  auto wave=buildTxWaveformForMessage(QStringLiteral("JT9"),QStringLiteral("CQ K1ABC FN42"),1500,60.0,&error);
  if(wave.isEmpty()){std::fprintf(stderr,"waveform error: %s\n",qPrintable(error));return 1;}
  for(int npts8 : {90000,2700000}) {
    decodium::legacyjt::DecodeRequest req;
    req.mode="JT9";req.audio=QVector<short>(720000,0);req.npts8=npts8;req.nzhsym=184;
    req.nfqso=1500;req.ntol=20;req.nfa=200;req.nfb=3000;req.ndepth=3;req.newdat=1;
    for(int i=0;i<wave.size()/4 && i+12000<req.audio.size();++i)
      req.audio[i+12000]=qBound(-32767,qRound(wave.at(i*4)*22000.0f),32767);
    // The narrowed internal buffer must ignore everything past the FFT input.
    for(int i=decodium::jt9narrow::Downsam9State::kNfft1;i<req.audio.size();++i)
      req.audio[i]=short((i%2001)-1000);
    decodium::jt9narrow::CorrState state;
    QStringList rows=decodium::jt9narrow::decode_async_jt9_narrow(req,&state);
    auto limited=req;limited.audio.resize(decodium::legacyjt::snapshotSamplesForMode(req.mode,req.audio.size(),0));
    decodium::jt9narrow::CorrState limitedState;
    QStringList limitedRows=decodium::jt9narrow::decode_async_jt9_narrow(limited,&limitedState);
    if(rows!=limitedRows){std::fprintf(stderr,"JT9 snapshot mismatch\n");return 4;}
    bool found=std::any_of(rows.cbegin(),rows.cend(),[](QString const& s){return s.contains(QStringLiteral("CQ K1ABC FN42"));});
    std::printf("npts8=%d rows=%lld expected=%d\n",npts8,static_cast<long long>(rows.size()),found);
    for(auto const& row:rows)std::printf("%s\n",qPrintable(row));
    if(!found)return 1;
  }
  // A repeated request can be the first call on a newly constructed state.
  // Force one candidate to exercise the cached-data path without PCM.
  {
    decodium::legacyjt::DecodeRequest req;req.mode="JT9";req.newdat=0;req.npts8=90000;
    req.nfqso=1500;req.ntol=20;req.nfa=200;req.nfb=3000;req.ndepth=3;
    decodium::jt9narrow::CorrState state;
    state.ccfred.assign(decodium::jt9narrow::CorrState::kNsmax,0.0f);
    state.red2.assign(decodium::jt9narrow::CorrState::kNsmax,0.0f);
    state.ccfred[2047]=10.0f;state.red2[2047]=10.0f;
    QStringList rows=decodium::jt9narrow::decode_async_jt9_narrow(req,&state);
    std::printf("repeat fresh candidate initialized=%d rows=%lld\n",state.downsam9.initialized,static_cast<long long>(rows.size()));
    for(auto const& row:rows)std::printf("%s\n",qPrintable(row));
    if(!state.downsam9.initialized)return 10;
  }
  constexpr int spectrumSize=184*6827;
  for(int nss : {1,spectrumSize-7,spectrumSize,spectrumSize+17}) {
    decodium::legacyjt::DecodeRequest req;
    req.mode="JT9";req.audio=QVector<short>(720000,0);req.ss=QVector<float>(nss,0.0f);
    for(int i=0;i<nss;i+=8191)req.ss[i]=0.001f*float((i%17)+1);
    req.npts8=90000;req.nzhsym=184;req.nfqso=1500;req.ntol=20;req.nfa=200;req.nfb=3000;req.ndepth=3;req.newdat=1;
    auto checksum=[&](){return QCryptographicHash::hash(QByteArray(reinterpret_cast<char const*>(req.ss.constData()),req.ss.size()*int(sizeof(float))),QCryptographicHash::Sha256);};
    auto before=checksum();decodium::jt9narrow::CorrState state;
    QStringList rows=decodium::jt9narrow::decode_async_jt9_narrow(req,&state);
    bool unchanged=before==checksum();std::printf("spectrum=%d rows=%lld unchanged=%d\n",nss,static_cast<long long>(rows.size()),unchanged);
    for(auto const& row:rows)std::printf("%s\n",qPrintable(row));
    if(!unchanged)return 6;
  }
  if(argc>1) {
    QFile f(QString::fromLocal8Bit(argv[1]));
    if(!f.open(QIODevice::ReadOnly)) return 2;
    QByteArray bytes=f.readAll();
    if(bytes.size()!=720000*int(sizeof(short))) return 3;
    decodium::legacyjt::DecodeRequest req;
    req.mode="JT9";req.audio.resize(720000);std::memcpy(req.audio.data(),bytes.constData(),size_t(bytes.size()));
    req.npts8=90000;req.nzhsym=184;req.nfqso=1500;req.ntol=20;req.nfa=200;req.nfb=3000;req.ndepth=3;req.newdat=1;
    decodium::jt9narrow::CorrState state;
    QStringList rows=decodium::jt9narrow::decode_async_jt9_narrow(req,&state);
    auto limited=req;limited.audio.resize(decodium::legacyjt::snapshotSamplesForMode(req.mode,req.audio.size(),0));
    decodium::jt9narrow::CorrState limitedState;
    QStringList limitedRows=decodium::jt9narrow::decode_async_jt9_narrow(limited,&limitedState);
    if(rows!=limitedRows){std::fprintf(stderr,"JT9 real snapshot mismatch\n");return 5;}
    std::printf("real rows=%lld\n",static_cast<long long>(rows.size()));
    for(auto const& row:rows)std::printf("%s\n",qPrintable(row));
    if(argc>2) {
      QFile spectrumFile(QString::fromLocal8Bit(argv[2]));if(!spectrumFile.open(QIODevice::ReadOnly))return 7;
      QByteArray spectrumBytes=spectrumFile.readAll();if(spectrumBytes.size()!=spectrumSize*int(sizeof(float)))return 8;
      for(int extra : {0,17}) {
        auto withSpectrum=req;withSpectrum.ss=QVector<float>(spectrumSize+extra,0.0f);
        std::memcpy(withSpectrum.ss.data(),spectrumBytes.constData(),size_t(spectrumBytes.size()));
        for(int i=spectrumSize;i<withSpectrum.ss.size();++i)withSpectrum.ss[i]=float(i);
        auto digest=[&](){return QCryptographicHash::hash(QByteArray(reinterpret_cast<char const*>(withSpectrum.ss.constData()),withSpectrum.ss.size()*int(sizeof(float))),QCryptographicHash::Sha256);};
        auto before=digest();decodium::jt9narrow::CorrState spectrumState;
        QStringList spectrumRows=decodium::jt9narrow::decode_async_jt9_narrow(withSpectrum,&spectrumState);
        bool unchanged=before==digest();bool equal=spectrumRows==rows;
        std::printf("real spectrum extra=%d rows=%lld match=%d unchanged=%d\n",extra,static_cast<long long>(spectrumRows.size()),equal,unchanged);
        if(!equal||!unchanged)return 9;
        withSpectrum.newdat=0;
        QStringList repeated=decodium::jt9narrow::decode_async_jt9_narrow(withSpectrum,&spectrumState);
        std::printf("repeat spectrum extra=%d rows=%lld\n",extra,static_cast<long long>(repeated.size()));
        for(auto const& row:repeated)std::printf("%s\n",qPrintable(row));
        withSpectrum.ss.clear();
        QStringList repeatedWithoutSpectrum=decodium::jt9narrow::decode_async_jt9_narrow(withSpectrum,&spectrumState);
        std::printf("repeat empty spectrum rows=%lld\n",static_cast<long long>(repeatedWithoutSpectrum.size()));
        for(auto const& row:repeatedWithoutSpectrum)std::printf("%s\n",qPrintable(row));
      }
      for(int count : {0,1,653183,653184,653185,720000}) {
        auto clipped=req;clipped.audio.resize(count);clipped.ss.resize(spectrumSize);
        std::memcpy(clipped.ss.data(),spectrumBytes.constData(),size_t(spectrumBytes.size()));
        auto digest=[&](){return QCryptographicHash::hash(QByteArray(reinterpret_cast<char const*>(clipped.audio.constData()),clipped.audio.size()*int(sizeof(short))),QCryptographicHash::Sha256);};
        auto before=digest();decodium::jt9narrow::CorrState clippedState;
        QStringList clippedRows=decodium::jt9narrow::decode_async_jt9_narrow(clipped,&clippedState);
        bool unchanged=before==digest();
        std::printf("real audio samples=%d rows=%lld unchanged=%d\n",count,static_cast<long long>(clippedRows.size()),unchanged);
        for(auto const& row:clippedRows)std::printf("%s\n",qPrintable(row));
        if(!unchanged)return 11;
      }
    }
  }
  return 0;
}
