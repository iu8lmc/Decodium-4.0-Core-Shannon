// End-to-end PCM simulation. Compile against either revision of ft2link_core.
// Example: burst_goodput 2300 30 64000 5 4321 750
#include "lib/ft2link/FT2LinkBurstAudio.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <stdexcept>
using namespace decodium::ft2link;

namespace {
constexpr int rate=12000;

// Measure average signal power on the active waveform only. Guard intervals and
// a random capture offset keep the receiver blind to the actual packet boundary.
std::vector<float> channel(std::vector<float> const& signal, double snr, unsigned seed) {
    auto pcm=prepareBurstAudioForTx(signal,rate);
    double energy=0.;
    for(double x:pcm) energy+=x*x;
    double sigma=std::sqrt(energy/signal.size()*rate/(2.*2500.)*std::pow(10.,-snr/10.));
    std::mt19937 rng(seed);
    pcm.insert(pcm.begin(),rng()%960,0.f);
    std::normal_distribution<double> noise(0.,sigma);
    for(auto& x:pcm) x+=noise(rng);
    return pcm;
}
}
int main(int argc,char** argv) {
    if(argc!=7 && argc!=8) {
        std::fprintf(stderr,"usage: burst_goodput bandwidth_Hz snr_dB bytes recent_mode seed turnaround_ms [ack_snr_dB]\n");
        return 2;
    }
    int const bandwidth=std::stoi(argv[1]);
    bool const wide=bandwidth==2300;
    double const snr=std::stod(argv[2]),turn=std::stod(argv[6])/1000.;
    double const ackSnr=argc==8?std::stod(argv[7]):snr;
    int const size=std::stoi(argv[3]),recent=std::stoi(argv[4]);
    unsigned const seed=std::stoul(argv[5]);
    if((!wide && bandwidth!=500) || !std::isfinite(snr) || !std::isfinite(ackSnr) || size<=0 || size>65535 ||
       recent<0 || recent>(wide?16:13) || !std::isfinite(turn) || turn<0) return 2;
    std::mt19937 rng(seed);
    std::vector<std::uint8_t> data(size);
    for(auto& x:data) x=static_cast<std::uint8_t>(rng());
    BurstId const from{{1,2,3}},to{{4,5,6}};
#ifdef FT2LINK_TEST_BASELINE
    BurstSender sender(127,from,to,data,wide,recent,0);
#else
    BurstSender sender(127,from,to,data,wide,recent,0,true);
#endif
    BurstInbox inbox(from,to,127);
    int attempts=0,misses=0,deliveries=0;
    double seconds=0.;
    auto const start=std::chrono::steady_clock::now();
    while(!sender.complete() && !sender.failed()) {
        BurstAttempt a{};
        if(!sender.prepare(&a))return 3;
        ++attempts;
        auto tx=burstAttemptAudio(a,rate);
        auto rx=channel(tx,snr,seed+2*attempts);
        seconds+=tx.size()/double(rate)+.240;
        BurstReply reply{};
        std::vector<std::uint8_t> body;
        bool received=inbox.receive(rx,2500,wide,&reply,&body);
        if(!body.empty() && (++deliveries>1 || body!=data))return 4;
        AckDetection d{};
        bool confirmed=false;
        if(received) {
            auto ack=burstReplyAudio(reply,reply.ackLevel,rate);
            confirmed=burstConfirmAudio(&sender,a,channel(ack,ackSnr,seed+2*attempts+1),2500,&d);
            if(confirmed)seconds+=ack.size()/double(rate)+.240+2*turn;
        }
        if(!confirmed) {
            ++misses;
            seconds+=3.+acknowledgementWave(a.expectedAck,std::max(0,5-a.mode)).size()/1200.;
            sender.timeout();
        }
        std::fprintf(stderr,"round=%d mode=%d bytes=%zu frames=%zu rx=%d ack=%d estimate=%.2f total=%.3f\n",
                     attempts,a.mode,a.bytes,a.segments.size(),received,confirmed,d.snrDb,seconds);
    }
    bool ok=sender.complete() && deliveries==1 && sender.confirmedBytes()==data.size();
    double cost=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
    std::printf("bw=%d snr=%.1f size=%d recent=%d seed=%u turn=%.3f rounds=%d misses=%d delivered=%d ok=%d seconds=%.3f bps=%.2f compute=%.3f ack_snr=%.1f\n",
                bandwidth,snr,size,recent,seed,turn,attempts,misses,deliveries,ok,seconds,ok?size*8./seconds:0.,cost,ackSnr);
    return ok?0:1;
}
