// Link this program separately with both revisions of ft2link_core.
// The final CSV column alone is elapsed wall time. Compare all others.
// Pass --phases to add all 96 starting phases, 48 kHz audio and a
// capture containing two valid controls with different signal levels.
// Pass --training to stress the detector's training-bit error tolerance.
#include "lib/ft2link/FT2LinkFastAudio.hpp"
#include "lib/ft2link/FT2LinkHandshake.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <stdexcept>

using namespace decodium::ft2link;
namespace {
constexpr std::size_t window=20*12000;

std::string wire(Frame const& frame) {
    std::string hex;
    constexpr char digits[]="0123456789abcdef";
    for(auto byte:serializeFrame(frame)) {
        hex+=digits[byte>>4];
        hex+=digits[byte&15];
    }
    return hex;
}

bool run(char const* name,Frame const* frame,int repetition,std::size_t delay,
         double offset,double sigma,bool busy=false,double sampleRate=12000.,
         Frame const* weaker=nullptr,int wrongTrainingBits=0) {
    NarrowWaveformConfig rx;
    rx.bitRepetition=repetition;
    rx.sampleRate=sampleRate;
    auto tx=rx;
    tx.centerFrequencyHz+=offset;
    std::mt19937 rng(62491+delay);
    std::vector<float> pcm;
    if(frame) {
        auto wave=generateNarrowFrameWaveform(*frame,tx);
        if(wave.empty())throw std::runtime_error("invalid control frame");
        // The preamble starts with alternating bits. Replace each selected
        // bit and all its repetitions with the adjacent opposite tone.
        auto width=static_cast<std::size_t>(tx.sampleRate/tx.symbolRate)*repetition;
        for(int i=0;i<wrongTrainingBits;++i) {
            std::size_t pos=(2+i*3)*width;
            std::copy_n(wave.begin()+pos+width,width,wave.begin()+pos);
        }
        pcm.resize(delay+wave.size()+1024);
        std::copy(wave.begin(),wave.end(),pcm.begin()+delay);
        if(weaker) {
            tx.gain*=.35;
            auto prior=generateNarrowFrameWaveform(*weaker,tx);
            if(prior.empty() || prior.size()+137>=delay)throw std::runtime_error("invalid prior frame");
            std::copy(prior.begin(),prior.end(),pcm.begin()+137);
        }
    } else {
        pcm.resize(window);
        if(busy) {
            std::vector<std::uint8_t> bytes(4096);
            for(auto& x:bytes)x=static_cast<std::uint8_t>(rng());
            auto qam=fastAudioEncode(bytes,8,true);
            for(std::size_t n=0;n<pcm.size();++n)pcm[n]=qam[n%qam.size()];
        }
    }
    std::normal_distribution<double> noise;
    for(auto& x:pcm)x+=sigma*noise(rng);
    Frame out{};
    NarrowDecodeMetrics m{};
    auto start=std::chrono::steady_clock::now();
    bool found=decodeNarrowFrameWaveformWithMetrics(pcm,&out,&m,rx);
    double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    auto expected=frame?wire(*frame):"";
    auto actual=found?wire(out):"";
    bool exact=expected==actual && found==(frame!=nullptr);
    std::printf("%s,%zu,%d,%zu,%.2f,%.4f,%s,%s,%d,%d,%zu,%zu,%zu,%zu,%d,%.17g,%.17g,%.17g,%.17g,%.17g,%.3f\n",
                name,pcm.size(),repetition,delay,offset,sigma,expected.c_str(),actual.c_str(),
                found,exact,m.sampleOffset,m.symbolOffset,m.symbolCount,m.packetBytes,m.bitRepetition,
                m.quality,m.estimatedCenterFrequencyHz,m.estimatedFrequencyOffsetHz,m.rawBitRate,
                m.payloadBitRate,ms);
    std::fflush(stdout);
    return exact;
}
}

int main(int argc,char** argv) {
    bool phases=argc==2 && std::string(argv[1])=="--phases";
    bool training=argc==2 && std::string(argv[1])=="--training";
    if(argc>1 && !phases && !training)return 2;
    LinkCapabilities caps;
    HandshakeIdentity id{"TESTA","JN70"};
    auto hello=makeHelloFrame(0x6201,caps,id);
    auto beacon=makeBeaconFrame(caps,id,true);
    auto ack=makeAckFrame(Profile::Narrow,0x6201,32,5);
    std::puts("case,samples,repetition,delay,offset_hz,noise_sigma,expected_hex,actual_hex,found,exact,"
              "sample_offset,symbol_offset,symbol_count,packet_bytes,repetition_rx,quality,"
              "center_hz,estimated_offset_hz,raw_bps,payload_bps,wall_ms");
    if(training) {
        bool ok=true;
        for(int repetition:{1,3,5,7,9,11})for(int errors:{1,4,7,8}) {
            auto name="errors_"+std::to_string(errors);
            for(double offset:{0.,68.})
                ok=run(name.c_str(),&ack,repetition,273+errors,offset,.03,false,12000.,nullptr,errors) && ok;
        }
        return ok?0:1;
    }
    bool ok=run("hello",&hello,3,37,0.,.01);
    ok=run("beacon",&beacon,3,6023,9.,.16) && ok;
    ok=run("ack",&ack,3,0,0.,0.) && ok;
    ok=run("ack_late",&ack,3,12095,-27.,.35) && ok;
    ok=run("ack_single",&ack,1,71,7.,.07) && ok;
    ok=run("ack_five",&ack,5,1201,35.,.32) && ok;
    ok=run("hello_offcenter",&hello,3,53,-900.,.006) && ok;
    ok=run("noise",nullptr,3,0,0.,.16) && ok;
    ok=run("qam_noise",nullptr,3,0,0.,.07,true) && ok;
    if(phases) {
        for(int phase=0;phase<96;++phase) {
            double offset=(phase%9-4)*9.5;
            ok=run("phase",&ack,3,480+phase,offset,.02+.07*(phase%7)) && ok;
        }
        ok=run("ack_48k",&ack,3,375,0.,.4,false,48000.) && ok;
        ok=run("two_controls",&hello,3,102713,0.,.23,false,12000.,&ack) && ok;
        ok=run("ack_recenter",&ack,3,97,68.,.1) && ok;
        ok=run("ack_recenter_negative",&ack,3,95,-72.,.1) && ok;
    }
    return ok?0:1;
}
