#include "Ft8PrimeRetry.hpp"
#include <QProcess>
#include <QSharedMemory>
#include <QUuid>
#include <QScopedValueRollback>
#include <cstring>

namespace decodium::prime8 {
struct Hit {
  std::array<char,37> message {};
  std::array<signed char,77> bits {};
  float frequency {}, dt {}, quality {};
  int snr {};
};
struct Packet {
  std::array<short,180000> audio {};
  std::array<float,1920> noise {};
  std::array<Candidate,48> attempts {};
  std::array<Hit,48> hits {};
  int count {}, recovered {};
};
extern "C" {
  void ftx_ft8_finalize_main_result_c(float,float,float,int,float,int*,float*,float*);
  void ftx_prepare_ft8_ap_c(const char*,const char*,int,int*,int*);
  void ftx_ft8_decode_candidate_stage4_c(float*,int*,int*,int*,int*,int*,int*,int*,int*,int*,int*,
      int*,int*,int*,const char*,const char*,const float*,const float*,int*,const int*,const int*,
      float*,float*,float*,float*,int*,float*,int*,int*,int*,char*,float*,int*,signed char*);
}

int isolatedMain(int argc, char** argv)
{
  QCoreApplication app(argc,argv);
  QSharedMemory memory(QString::fromLatin1(argv[2]));
  if (!memory.attach() || memory.size()<qsizetype(sizeof(Packet))) return 2;
  auto packet=std::make_unique<Packet>();
  std::memcpy(packet.get(),memory.constData(),sizeof(Packet));
  if (packet->count<1 || packet->count>48 || packet->recovered) return 3;
  std::vector<float> audio(packet->audio.begin(),packet->audio.end());
  std::array<int,58> apsym {};
  std::array<int,10> aph {};
  QByteArray blank(12,' ');
  ftx_prepare_ft8_ap_c(blank.constData(),blank.constData(),0,apsym.data(),aph.data());
  ftx_ft8_stage4_set_decode_options_c(0,0,2,2,100);
  ftx_ft8_stage4_set_ldpc_max_iter_c(50);
  ftx_ft8_stage4_set_ldpc_osd_c(3,4);
  adaptive=true;
  int fresh=1;
  for (int i=0;i<packet->count;++i) {
    auto const& c=packet->attempts[i].values;
    if (!(c[0]>=0 && c[0]<=5000 && std::abs(c[1])<10 && std::isfinite(c[2]))) return 4;
    int progress=0,rx=1500,tx=1500,depth=4,half=50,ap=0,cq=0,width=5,sub=0,again=0,contest=0,metric=1,size=1920;
    int hard=-1,bad=1,pass=0,type=0;
    float sync=0,f=0,dt=0,base=0,dmin=0,snr=0;
    std::array<int,79> tones {};
    Hit hit;
    ftx_ft8_decode_candidate_stage4_c(audio.data(),&fresh,&progress,&rx,&tx,&depth,&half,&ap,&cq,&width,
      &sub,&again,&contest,&metric,blank.constData(),blank.constData(),c.data(),packet->noise.data(),&size,
      apsym.data(),aph.data(),&sync,&f,&dt,&base,&hard,&dmin,&bad,&pass,&type,hit.message.data(),&snr,
      tones.data(),hit.bits.data());
    if (bad || type || !(std::abs(f-c[0])<=6.25f) || !std::isfinite(snr)) continue;
    hit.frequency=f;
    ftx_ft8_finalize_main_result_c(snr,dt-.5f,0,hard,dmin,&hit.snr,&hit.dt,&hit.quality);
    packet->hits[packet->recovered++]=hit;
  }
  std::memcpy(memory.data(),packet.get(),sizeof(Packet));
  return 0;
}

static void recover(Queue& queue, const short* audio, int lo, int hi, int budget,
                    int& count, int* snrs, float* dts, float* freqs, int* naps, float* quals,
                    signed char* bits, char* texts, int capacity)
{

  if (queue.misses.empty() || budget<80 || count>=capacity) return;
  QElapsedTimer timer;
  timer.start();
  auto expired=[&]{return timer.elapsed()>=budget || ftx_ft8_stage4_cancelled_c();};
  auto packet=std::make_unique<Packet>();
  std::copy_n(audio,packet->audio.size(),packet->audio.begin());
  packet->noise=queue.noise;
  std::stable_sort(queue.misses.begin(),queue.misses.end(),[](auto const& a,auto const& b){
    return a.matches!=b.matches ? a.matches>b.matches : a.values[2]>b.values[2];
  });
  for (auto const& m:queue.misses) {
    auto const& c=m.values;
    if (c[0]<lo || c[0]>hi || std::abs(c[1])>=10) continue;
    if (std::any_of(freqs,freqs+count,[&](float f){return std::abs(f-c[0])<3.f;})) continue;
    if (std::any_of(packet->attempts.begin(),packet->attempts.begin()+packet->count,[&](auto const& a){
      return std::abs(a.values[0]-c[0])<2.f && std::abs(a.values[1]-c[1])<.16f;
    })) continue;
    packet->attempts[packet->count++]=m;
    if (packet->count==48) break;
  }
  if (!packet->count || expired()) return;
  QSharedMemory memory(QUuid::createUuid().toString(QUuid::Id128));
  if (!memory.create(sizeof(Packet))) { qWarning()<<memory.errorString(); return; }
  std::memcpy(memory.data(),packet.get(),sizeof(Packet));
  QProcess child;
  child.start(QCoreApplication::applicationFilePath(),{QStringLiteral("--ft8-prime-retry"),memory.key()});
  while (child.state()!=QProcess::NotRunning && !expired()) child.waitForFinished(10);
  if (expired()) { qInfo()<<"[FT8 PrimeSync] timeout"; child.kill(); child.waitForFinished(100); return; }
  if (child.error()==QProcess::FailedToStart || child.exitStatus()!=QProcess::NormalExit || child.exitCode()) { qWarning()<<"[FT8 PrimeSync] child failure"<<child.exitCode()<<child.readAllStandardError().left(160); return; }
  std::memcpy(packet.get(),memory.constData(),sizeof(Packet));
  if (packet->recovered<0 || packet->recovered>48) return;
  int const initial=count;
  for (int i=0;i<packet->recovered && count<capacity;++i) {
    auto const& hit=packet->hits[i];
    if (!(hit.frequency>=lo && hit.frequency<=hi && std::isfinite(hit.dt) && std::isfinite(hit.quality))) continue;
    QByteArray const msg=QByteArray(hit.message.data(),37).trimmed();
    bool duplicate=msg.isEmpty();
    for (int j=0;j<count;++j)
      if (QByteArray(texts+37*j,37).trimmed()==msg) duplicate=true;
    if (duplicate) continue;
    std::copy_n(hit.message.data(),37,texts+37*count);
    std::copy_n(hit.bits.data(),77,bits+77*count);
    snrs[count]=hit.snr;
    dts[count]=hit.dt;
    freqs[count]=hit.frequency;
    naps[count]=0;
    quals[count]=hit.quality;
    ++count;
  }
  if (qEnvironmentVariableIsSet("DECODIUM_FT8_PRIME_TRACE"))
    std::fprintf(stderr,"PrimeSync attempts=%d returned=%d added=%d ms=%lld\n",packet->count,packet->recovered,count-initial,(long long)timer.elapsed());
  qInfo()<<"[FT8 PrimeSync] attempts"<<packet->count<<"added"<<count-initial<<"ms"<<timer.elapsed();
}
}
