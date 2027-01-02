// Link this test against either revision of ft2link_core. Optional argument:
// trials per long-frame case (e.g. 100). No sound card or radio is used.
#include "lib/ft2link/FT2LinkFastAudio.hpp"
#include "lib/ft2link/FT2LinkHighStream.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <stdexcept>
#include <string>

using namespace decodium::ft2link;
namespace {
constexpr double pi=3.14159265358979323846;
using Bytes=std::vector<std::uint8_t>;

std::vector<float> capture(std::vector<std::complex<double>> wave,bool wide,
                           double offsetHz,double changeHz,double snr,std::size_t shift,
                           std::size_t tail,std::mt19937& rng) {
    for(std::size_t i=0;i<wave.size();++i) {
        double phase=2.*pi*i*(offsetHz+.5*changeHz*i/wave.size())/(wide?5400.:1200.);
        wave[i]*=std::polar(.3,phase);
    }
    auto active=complexEnvelopeToAudio(wave,wide,12000);
    double power=0.;
    for(double sample:active)power+=sample*sample;
    double sigma=std::sqrt(power/active.size()*12000./(2.*2500.)*std::pow(10.,-snr/10.));
    std::normal_distribution<double> noise(0.,sigma);
    std::vector<float> pcm(shift+active.size()+tail);
    std::copy(active.begin(),active.end(),pcm.begin()+shift);
    for(auto& x:pcm)x+=noise(rng);
    return pcm;
}

bool intermediate(int trials,bool varying,double change) {
    std::mt19937 rng(123);
    int ok=0;
    for(int i=0;i<trials;++i) {
        Bytes data(960),received;
        for(auto& x:data)x=static_cast<std::uint8_t>(rng());
        std::size_t shift=1440+rng()%960;
        double offset=varying?std::uniform_real_distribution<double>(-3.,3.)(rng):0.;
        auto pcm=capture(midModulate(data,5),false,offset,change,25.,shift,1440,rng);
        if(midAudioReceive(pcm,2500,&received,nullptr)) {
            if(received!=data)throw std::runtime_error("incorrect intermediate payload");
            ++ok;
        }
    }
    std::printf("mode=11 bytes=960 snr=25 offset=%s change=%.1f valid=%d/%d\n",
                varying?"uniform+-3":"0",change,ok,trials);
    return ok==trials;
}

bool stream(int mode) {
    bool wide=mode>=14;
    std::size_t tail=mode==16?1440:24000; // Shortest frame has only the 120 ms TX guard.
    std::mt19937 rng(123);
    Bytes data(56);
    for(auto& x:data)x=static_cast<std::uint8_t>(rng());
    auto wave=wide?fastModulate(data,mode==16?10:8):midModulate(data,5);
    HighAudioStream receiver;
    std::vector<double> latency;
    int duplicates=0;
    for(std::size_t shift:{0,1,1183,1797,1799,1800,2984,2997,3000,5423,11202,11980,11987,11995,11999,12001}) {
        receiver.clear();
        double offset=std::uniform_real_distribution<double>(-3.,3.)(rng);
        auto pcm=capture(wave,wide,offset,0.,mode==16?38.:wide?29.:16.,shift,tail,rng);
        std::vector<HighStreamPacket> packets;
        for(std::size_t start=0;start<pcm.size();start+=480) {
            auto end=std::min(start+480,pcm.size());
            auto before=packets.size();
            if(!receiver.push({pcm.begin()+start,pcm.begin()+end},wide,&packets))
                throw std::runtime_error("stream rejected finite PCM");
            if(before==0 && !packets.empty())
                latency.push_back((static_cast<double>(end)-(pcm.size()-tail))/12.);
        }
        for(auto const& p:packets)if(p.payload!=data || p.wide!=wide || p.intermediate==wide)
            throw std::runtime_error("incorrect streamed payload");
        if(packets.size()>1)duplicates+=static_cast<int>(packets.size()-1);
    }
    std::sort(latency.begin(),latency.end());
    std::printf("mode=%d bytes=56 valid=%zu/16 duplicates=%d median_ms=%.2f max_ms=%.2f\n",
                mode,latency.size(),duplicates,latency.empty()?-1.:latency[latency.size()/2],
                latency.empty()?-1.:latency.back());
    return latency.size()==16 && duplicates==0 && latency.back()<150.;
}

bool noiseOnly() {
    HighAudioStream receiver;
    std::mt19937 rng(48152);
    std::normal_distribution<float> noise(0.f,.1f);
    std::vector<float> chunk(480);
    std::vector<HighStreamPacket> packets;
    for(int i=0;i<300;++i) {
        for(auto& x:chunk)x=noise(rng);
        if(!receiver.push(chunk,true,&packets))return false;
    }
    std::printf("noise_seconds=12 false_packets=%zu\n",packets.size());
    return packets.empty();
}

bool group() {
    std::mt19937 rng(294);
    std::vector<Bytes> expected(5,Bytes(56)),received;
    std::vector<std::complex<double>> wave;
    int remaining=5;
    for(auto& bytes:expected) {
        for(auto& x:bytes)x=static_cast<std::uint8_t>(rng());
        bytes[8]=15;bytes[9]=static_cast<std::uint8_t>(remaining--);
        auto part=fastModulate(bytes,8);
        wave.insert(wave.end(),part.begin(),part.end());
    }
    auto pcm=capture(wave,true,2.1,0.,32.,1799,24000,rng);
    bool ok=fastAudioReceiveGroup(pcm,2000,true,&received,nullptr) && received==expected;
    HighAudioStream stream;
    std::vector<HighStreamPacket> packets;
    for(std::size_t pos=0;pos<pcm.size();) {
        auto end=std::min<std::size_t>(pcm.size(),pos+1u+rng()%3000u);
        if(!stream.push({pcm.begin()+pos,pcm.begin()+end},true,&packets))return false;
        pos=end;
    }
    std::printf("mode=15 group=%d streamed=%zu/5\n",ok,packets.size());
    return ok && packets.size()==expected.size() &&
        std::equal(packets.begin(),packets.end(),expected.begin(),
                   [](HighStreamPacket const& p,Bytes const& b){return p.wide && p.payload==b;});
}
}

int main(int argc,char** argv) {
    int trials=argc==2?std::stoi(argv[1]):10;
    if(trials<1 || argc>2)return 2;
    bool ok=intermediate(trials,false,0.);
    ok=intermediate(trials,true,0.) && ok;
    ok=intermediate(trials,true,.2) && ok;
    ok=intermediate(trials,true,-.4) && ok;
    ok=stream(11) && ok;
    ok=stream(15) && ok;
    if(fastFrameSampleCount(10,1))ok=stream(16) && ok;
    ok=group() && ok;
    ok=noiseOnly() && ok;
    return ok?0:1;
}
