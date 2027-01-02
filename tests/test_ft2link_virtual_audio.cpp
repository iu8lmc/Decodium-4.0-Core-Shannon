#include "lib/ft2link/FT2LinkBurstOutbound.hpp"
#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QAudioSource>
#include <QBuffer>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMediaDevices>
#include <QThread>
#include <cmath>
#include <cstring>
#include <iostream>
using namespace decodium::ft2link;
static bool loopback(QAudioDevice const& input,QAudioDevice const& output,QAudioFormat const& format,
                     std::vector<float> const& wave,std::vector<float>* result,double* peak){
 QByteArray raw;raw.resize(static_cast<qsizetype>(wave.size()*2*sizeof(float)));
 for(std::size_t i=0;i<wave.size();++i){std::memcpy(raw.data()+i*8,&wave[i],4);std::memcpy(raw.data()+i*8+4,&wave[i],4);}
 QBuffer playback(&raw);if(!playback.open(QIODevice::ReadOnly))return false;
 QAudioSource source(input,format);QAudioSink sink(output,format);auto* capture=source.start();if(!capture)return false;
 QByteArray captured;QElapsedTimer timer;timer.start();bool started=false;auto durationMs=static_cast<qint64>((wave.size()*1000)/48000);
 while(timer.elapsed()<durationMs+1800){QCoreApplication::processEvents();captured+=capture->readAll();if(!started && timer.elapsed()>=300){sink.start(&playback);started=true;}QThread::msleep(10);}
 captured+=capture->readAll();auto sourceError=source.error(),sinkError=sink.error();sink.stop();source.stop();
 if(captured.size()<8 || sourceError!=QAudio::NoError || sinkError!=QAudio::NoError)return false;
 result->clear();result->reserve(captured.size()/32);*peak=0.;for(qsizetype i=0;i+8<=captured.size();i+=32){float value;std::memcpy(&value,captured.constData()+i,4);if(!std::isfinite(value))return false;*peak=std::max(*peak,std::abs(static_cast<double>(value)));result->push_back(value);}
 return true;
}
int main(int argc,char** argv){
 QCoreApplication app(argc,argv);QAudioDevice in,out;
 for(auto const& d:QMediaDevices::audioInputs())if(d.description()==QStringLiteral("BlackHole 2ch"))in=d;
 for(auto const& d:QMediaDevices::audioOutputs())if(d.description()==QStringLiteral("BlackHole 2ch"))out=d;
 if(in.isNull()||out.isNull()){std::cerr<<"SKIP: BlackHole 2ch not available\n";return 77;}
 QAudioFormat format;format.setSampleRate(48000);format.setChannelCount(2);format.setSampleFormat(QAudioFormat::Float);
 if(!in.isFormatSupported(format)||!out.isFormatSupported(format)){std::cerr<<"SKIP: 48 kHz stereo float unsupported\n";return 77;}
 BurstId from{{'T','X','1'}},to{{'R','X','1'}};std::vector<std::uint8_t> message(33);for(int i=0;i<33;++i)message[i]=i+1;
 BurstOutbound sender(123,from,to,true);BurstInbox receiver(from,to,123);if(!sender.begin(message))return 1;
 int rounds=0;while(sender.state()!=BurstOutboundState::Delivered && rounds<6){
  BurstAttempt attempt{};std::vector<float> raw;if(!sender.prepare(&attempt,&raw,48000))return 1;
  auto tx=prepareBurstAudioForTx(raw,48000);std::vector<float> captured;double peak=0.;if(!loopback(in,out,format,tx,&captured,&peak)){std::cerr<<"data loopback failed\n";return 1;}
  BurstReply reply{};std::vector<std::uint8_t> delivered;if(!receiver.receive(captured,12000,true,&reply,&delivered)){std::cerr<<"data decode failed round="<<rounds<<'\n';return 1;}
  if(!sender.playbackFinished(1000,3000))return 1;auto ack=prepareBurstAudioForTx(burstReplyAudio(reply,reply.ackLevel,48000),48000);
  if(!loopback(in,out,format,ack,&captured,&peak)){std::cerr<<"ack loopback failed\n";return 1;}
  AckDetection detection{};if(!sender.receiveAck(captured,12000,&detection)){std::cerr<<"ack decode failed round="<<rounds<<'\n';return 1;}
  ++rounds;std::cout<<"round="<<rounds<<" mode="<<attempt.mode<<" ack_snr="<<detection.snrDb<<" confirmed="<<sender.confirmedBytes()<<std::endl;
  if(!delivered.empty() && delivered!=message)return 1;
 }
 bool ok=sender.state()==BurstOutboundState::Delivered && sender.confirmedBytes()==message.size();
 std::cout<<"device=BlackHole 2ch rounds="<<rounds<<" bytes="<<sender.confirmedBytes()<<" delivered="<<ok<<'\n';return ok?0:1;
}
