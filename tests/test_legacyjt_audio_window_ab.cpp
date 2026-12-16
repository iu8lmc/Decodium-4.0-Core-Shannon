#include "Detector/LegacyJtAudioWindow.hpp"
#include "Detector/LegacyJtDecodeWorker.hpp"
#include "Modulator/FtxMessageEncoder.hpp"
#include "Modulator/FtxWaveformGenerator.hpp"
#include "src/bridge/DecodiumBridgeTxWave.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QCryptographicHash>
#include <cstring>
#include <QtGlobal>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
constexpr int kRate = 12000;
constexpr int kFullSamples = 30 * 60 * kRate;

QStringList decode(decodium::legacyjt::DecodeRequest const& req)
{
  decodium::legacyjt::LegacyJtDecodeWorker worker;
  QStringList result;
  bool emitted = false;
  QObject::connect(&worker, &decodium::legacyjt::LegacyJtDecodeWorker::decodeReady,
                   &worker, [&](quint64, QStringList rows) { result = std::move(rows); emitted = true; });
  worker.decode(req);
  if (!emitted) qFatal("legacy JT worker did not emit a result");
  return result;
}

bool checkJt65Sequence(decodium::legacyjt::DecodeRequest full, decodium::legacyjt::DecodeRequest limited)
{
  full.tempDir.clear();limited.tempDir.clear();
  decodium::jt65::AverageState fullState,limitedState;
  auto stateDigest=[](decodium::jt65::AverageState const& state) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    auto add=[&](void const* data,qsizetype size){hash.addData(QByteArrayView(static_cast<char const*>(data),size));};
    for(int const* v:{&state.avg_last_utc,&state.avg_last_freq,&state.avg_ring_index,&state.clear_avg65})add(v,sizeof(*v));
    add(state.avg_iutc.data(),qsizetype(state.avg_iutc.size()*sizeof(int)));
    add(state.avg_nfsave.data(),qsizetype(state.avg_nfsave.size()*sizeof(int)));
    add(state.avg_nflipsave.data(),qsizetype(state.avg_nflipsave.size()*sizeof(int)));
    add(state.avg_s1save.data(),qsizetype(state.avg_s1save.size()*sizeof(float)));
    add(state.avg_s3save.data(),qsizetype(state.avg_s3save.size()*sizeof(float)));
    add(state.avg_dtsave.data(),qsizetype(state.avg_dtsave.size()*sizeof(float)));
    add(state.avg_syncsave.data(),qsizetype(state.avg_syncsave.size()*sizeof(float)));
    return hash.result();
  };
  for (int step=0;step<3;++step) {
    full.newdat=limited.newdat=step==1?0:1;
    full.nutc=limited.nutc=1234+step;
    QStringList a=decodium::jt65::decode_async_jt65(full,&fullState);
    QStringList b=decodium::jt65::decode_async_jt65(limited,&limitedState);
    auto ah=stateDigest(fullState),bh=stateDigest(limitedState);
    bool const equal=a==b && ah==bh;
    std::printf("JT65 sequence step=%d newdat=%d rows=%lld/%lld match=%d state=%s\n",step,full.newdat,static_cast<long long>(a.size()),static_cast<long long>(b.size()),equal,ah.toHex().constData());
    for(auto const& row:a)std::printf("%s\n",qPrintable(row));
    if(!equal)return false;
  }
  return true;
}

bool runCase(QString const& mode, int offsetSeconds, int submode = 0)
{
  QVector<short> audio(kFullSamples, 0);
  // Deliberately nonzero after the maximum retained window: a decoder that
  // actually reads the discarded region must not accidentally pass this test.
  for (int i = 60 * kRate; i < audio.size(); ++i) audio[i] = short((i % 2001) - 1000);
  if (mode == QStringLiteral("JT4")) {
    auto encoded = decodium::txmsg::encodeJt4(QStringLiteral("CQ TESTA JN70"));
    if (!encoded.ok || encoded.tones.size() != 206) return false;
    auto wave = decodium::txwave::generateJt4Wave(encoded.tones.constData(), encoded.tones.size(),
                                                   float(kRate), 1500.0f, submode);
    for (int i = 0; i < wave.size() && i + offsetSeconds * kRate < audio.size(); ++i)
      audio[i + offsetSeconds * kRate] = short(std::lround(24000.0f * wave.at(i)));
  } else {
    QString error;
    auto wave = buildTxWaveformForMessage(QStringLiteral("JT65"), QStringLiteral("CQ K1ABC FN42"), 1500, 60.0, &error);
    if (wave.isEmpty()) return false;
    for (int i = 0; i < wave.size() / 4 && i + kRate < audio.size(); ++i)
      audio[i + kRate] = qBound(-32767, qRound(wave.at(i * 4) * 22000.0f), 32767);
    quint32 noise = 1;
    for (int i = 0; i < 60 * kRate; ++i) {
      noise = 1664525U * noise + 1013904223U;
      audio[i] = qBound(-32767, int(audio[i]) + (int(noise >> 16) - 32768) / 12, 32767);
    }
  }
  decodium::legacyjt::DecodeRequest full;
  full.serial=1; full.mode=mode; full.audio=audio; full.nutc=1234; full.nfqso=1500;
  full.nfa=200; full.nfb=3000; full.ntol=50; full.ndepth=3; full.newdat=1; full.nsubmode=submode;
  full.mycall="TESTB"; full.hiscall="TESTA"; full.hisgrid="JN70";
  full.tempDir=QDir::tempPath().toLocal8Bit(); full.dataDir=QDir::currentPath().toLocal8Bit();
  auto limited=full;
  limited.audio.resize(decodium::legacyjt::snapshotSamplesForMode(mode, audio.size()));
  QStringList const a=decode(full), b=decode(limited);
  QString const expected = mode == QStringLiteral("JT4") ? QStringLiteral("CQ TESTA JN70") : QStringLiteral("CQ K1ABC FN42");
  bool const found=std::any_of(a.cbegin(),a.cend(),[&](QString const& s){return s.contains(expected);});
  std::printf("%s submode=%d offset=%d full=%d limited=%lld rows=%lld/%lld match=%d expected=%d\n",
              qPrintable(mode),submode,offsetSeconds,kFullSamples,static_cast<long long>(limited.audio.size()),
              static_cast<long long>(a.size()),static_cast<long long>(b.size()),a==b,found);
  return a==b && found && (mode != QStringLiteral("JT65") || checkJt65Sequence(full,limited));
}
}
int main(int argc,char**argv)
{
  QCoreApplication app(argc,argv);
  using decodium::legacyjt::snapshotSamplesForMode;
  if (snapshotSamplesForMode("JT9", kFullSamples, 1)!=kFullSamples ||
      snapshotSamplesForMode("JT9", kFullSamples, 0)!=decodium::jt9narrow::Downsam9State::kNfft1 ||
      snapshotSamplesForMode("JT9", 100, 0)!=100 ||
      snapshotSamplesForMode("JT4", 100)!=100 || snapshotSamplesForMode("JT65",100)!=100)
    return 2;
  for (auto const& test : {std::pair<QString,int>{QStringLiteral("JT4"), 60*kRate},
                           std::pair<QString,int>{QStringLiteral("JT65"), 52*kRate},
                           std::pair<QString,int>{QStringLiteral("JT9"), decodium::jt9narrow::Downsam9State::kNfft1}}) {
    for (int count : {0, 1, test.second-1, test.second, test.second+1, kFullSamples}) {
      if (snapshotSamplesForMode(test.first, count, 0) != qMin(count, test.second)) return 7;
      if (test.first == QStringLiteral("JT9") && snapshotSamplesForMode(test.first, count, 1) != count) return 8;
    }
  }
  if (!(runCase("JT65",1) && runCase("JT4",1) && runCase("JT4",2) && runCase("JT4",4) && runCase("JT4",6) && runCase("JT4",7) && runCase("JT4",8) && runCase("JT4",9) && runCase("JT4",1,5) && runCase("JT4",8,5))) return 1;
  if (argc > 3) {
    QString mode=QString::fromLocal8Bit(argv[1]);QFile file(QString::fromLocal8Bit(argv[2]));
    if(!file.open(QIODevice::ReadOnly)) return 3;
    QByteArray bytes=file.readAll();if(bytes.size()%int(sizeof(short)) || bytes.size()/int(sizeof(short))>kFullSamples) return 4;
    decodium::legacyjt::DecodeRequest full;full.mode=mode;full.audio=QVector<short>(kFullSamples,0);
    std::memcpy(full.audio.data(),bytes.constData(),size_t(bytes.size()));
    full.nutc=1234;full.nfqso=1500;full.nfa=200;full.nfb=3000;full.ntol=150;full.ndepth=3;full.nsubmode=QString::fromLocal8Bit(argv[3]).toInt();full.newdat=1;
    full.tempDir=QDir::tempPath().toLocal8Bit();full.dataDir=QDir::currentPath().toLocal8Bit();
    auto limited=full;limited.audio.resize(snapshotSamplesForMode(mode,full.audio.size()));
    QStringList a=decode(full),b=decode(limited);
    std::printf("real %s submode=%d rows=%lld/%lld match=%d\n",qPrintable(mode),full.nsubmode,static_cast<long long>(a.size()),static_cast<long long>(b.size()),a==b);
    for(auto const& row:a)std::printf("%s\n",qPrintable(row));
    if(a!=b)return 5;
    if(mode==QStringLiteral("JT65") && !checkJt65Sequence(full,limited))return 6;
  }
  return 0;
}
