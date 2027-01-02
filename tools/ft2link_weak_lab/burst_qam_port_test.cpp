#include "lib/ft2link/FT2LinkBurstAudio.hpp"
#include "lib/ft2link/FT2LinkFastModem.hpp"
#include "lib/ft2link/FT2LinkHandshake.hpp"
#include "lib/ft2link/FT2LinkHighStream.hpp"
#include <cassert>
#include <cmath>
#include <iostream>
#include <random>

using namespace decodium::ft2link;
namespace {
using Bytes=std::vector<std::uint8_t>;
BurstId const src{{1,2,3}},dst{{4,5,6}};

void negotiation() {
    for(bool wide:{false,true})for(bool a:{false,true})for(bool b:{false,true}) {
        LinkCapabilities caller,callee;
        caller.supportsW2300=wide;
        caller.supportsQam1024=a;
        callee.supportsQam1024=b;
        Frame ack{};
        NegotiatedLink answer{},parsed{};
        LinkCapabilities remote{};
        assert(answerHelloFrame(makeHelloFrame(123,caller),callee,&ack,&answer));
        assert(parseHelloAckFrame(ack,&remote,&parsed));
        bool expected=wide && a && b;
        assert(answer.qam1024==expected && parsed.qam1024==expected);
        AdaptiveRate rate(wide,5,64000,parsed.qam1024);
        rate.confirmed(33.,5,0,true);
        assert(rate.chosen()==(wide?15:13));
        rate.confirmed(36.,5,0,true);
        assert(rate.chosen()==(expected?16:wide?15:13));
        if(expected) {
            assert(rate.retryMode(1,false)==15 && rate.retryMode(2,false)==14);
            rate.confirmed(36.,15,1,false);
            assert(rate.chosen()==15);
            rate.confirmed(5.,15,0,false);
            assert(rate.chosen()==9);
        }
    }
}

void repeatedPrefix() {
    // A weak fragment was received but its ACK was lost. A larger resend
    // starts at the same offset and completes the message for the first time.
    Bytes data(50,42),delivered;
    auto hello=burstHello(123,src,dst,data,0);
    BurstInbox inbox(src,dst,123);
    BurstReply reply{};
    assert(inbox.acceptWeakPacket(hello,0,&reply,&delivered));
    assert(inbox.acceptWeakPacket(burstData(123,hello,data,9),0,&reply,&delivered));
    assert(delivered.empty());
    auto full=burstSegments(hello,data,9,15).front();
    auto invalid=full;
    invalid[14]^=1;
    assert(!inbox.acceptHighPacket(invalid,true,&reply,&delivered));
    assert(inbox.acceptHighPacket(full,true,&reply,&delivered));
    assert(delivered==data && reply.complete && !reply.duplicate);
    assert(inbox.acceptHighPacket(full,true,&reply,&delivered));
    assert(delivered.empty() && reply.duplicate);
}

void packetSizes() {
    for(int mode=6;mode<=16;++mode)for(int n:{201,202,215,216,221,222,235,236,939,940,1113,1114,1133,1134,
                                               1600,2257,2258,4077,4078,4098,5000,13357,20449,20450,65535}) {
        Bytes data(n,57);
        bool wide=mode>=14;
        BurstSender sender(123,src,dst,data,wide,mode,0,true);
        BurstAttempt a{};
        BurstReceiver rx(src,dst,123);
        assert(sender.prepare(&a));
        auto r=a.mode>=6?rx.acceptFastGreeting(a.segments.front()):rx.accept(a.weakPacket);
        if(mode>=12 && n==939)assert(a.opening && a.mode==mode && a.bytes==data.size());
        assert(r.accepted && sender.confirm(r.token,mode==16?36.:mode>=14?30.:25.));
        while(!sender.complete()) {
            assert(sender.prepare(&a));
            assert(a.bytes && !a.segments.empty() && a.segments.size()<=(wide?5u:2u));
            if(n==1600 && !wide)assert(a.segments.size()==2);
            r=rx.acceptSegments(a.segments,wide);
            assert(r.accepted && sender.confirm(r.token,wide?36.:25.));
        }
        assert(rx.message()==data && rx.complete());
    }
}

void streamedGroup() {
    std::mt19937 rng(8237);
    Bytes data(64000),body;
    for(auto& b:data)b=rng();
    BurstSender sender(123,src,dst,data,true,5,0,true);
    BurstInbox inbox(src,dst,123);
    BurstAttempt a{};
    BurstReply reply{};
    assert(sender.prepare(&a) && a.mode==5);
    assert(inbox.acceptWeakPacket(a.weakPacket,0,&reply,&body));
    assert(sender.confirm(reply.token,36.));
    HighAudioStream stream;
    int groups=0,deliveries=0;
    while(!sender.complete()) {
        assert(sender.prepare(&a) && a.mode==16);
        auto active=burstAttemptAudio(a,48000);
        auto pcm=prepareBurstAudioForTx(active,48000);
        double energy=0.;
        for(double x:pcm)energy+=x*x;
        double sigma=std::sqrt(energy/active.size()*2.4*std::pow(10.,-3.6));
        std::normal_distribution<double> noise(0.,sigma);
        std::vector<float> capture(rng()%960,0.f);
        for(std::size_t i=0;i<pcm.size();i+=4)
            capture.push_back(static_cast<float>(std::round((pcm[i]+noise(rng))*16000.)/16000.));
        capture.resize(capture.size()+3000);
        std::vector<HighStreamPacket> packets;
        for(std::size_t i=0;i<capture.size();i+=1200) {
            auto last=std::min(i+1200,capture.size());
            assert(stream.push({capture.begin()+i,capture.begin()+last},true,&packets));
        }
        assert(packets.size()==a.segments.size());
        for(std::size_t i=0;i<packets.size();++i) {
            assert(packets[i].payload==a.segments[i] && packets[i].wide);
            bool accepted=inbox.acceptHighPacket(packets[i].payload,true,&reply,&body);
            assert(accepted==(i+1==packets.size()));
            if(!body.empty()){assert(body==data);++deliveries;}
        }
        assert(sender.confirm(reply.token,36.));
        ++groups;
    }
    assert(groups==4 && deliveries==1);
    std::cout<<"1024-QAM, "<<groups<<" groups, "<<data.size()<<" bytes delivered once\n";
}
}
int main() {
    negotiation();
    repeatedPrefix();
    packetSizes();
    streamedGroup();
}
