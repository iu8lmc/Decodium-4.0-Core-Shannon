#include "lib/ft2link/FT2LinkHighStream.hpp"
#include "lib/ft2link/FT2LinkFastAudio.hpp"
#include <cassert>
#include <chrono>
#include <iostream>
using namespace decodium::ft2link;
int main(){for(int mode=6;mode<=15;++mode){
 std::vector<std::uint8_t> data(mode<12?56:100);for(std::size_t i=0;i<data.size();++i)data[i]=i*197+11;
 bool wide=mode>=14;std::vector<float> wave=mode<12?midAudioEncode(data,mode-6,12000):fastAudioEncode(data,mode%2?8:6,wide,12000);
 std::vector<float> audio(18000,0);audio.insert(audio.end(),wave.begin(),wave.end());audio.resize(audio.size()+36000,0);
 HighAudioStream stream;std::vector<HighStreamPacket> packets;auto start=std::chrono::steady_clock::now();
 for(std::size_t i=0;i<audio.size();i+=6000){auto last=std::min(i+6000,audio.size());assert(stream.push(std::vector<float>(audio.begin()+i,audio.begin()+last),wide,&packets));}
 assert(packets.size()==1 && packets[0].payload==data && packets[0].wide==wide && packets[0].intermediate==(mode<12));
 std::cout<<"mode="<<mode<<" seconds="<<wave.size()/12000.0<<" ms="<<std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count()<<std::endl;
}}
