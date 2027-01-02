// Feed identical, seeded 12 kHz captures into two builds of the stream decoder.
// Run with --report-only for the previous implementation (no latency bound).
#include "lib/ft2link/FT2LinkWeakStream.hpp"
#include "lib/ft2link/FT2LinkFastAudio.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <ctime>
#include <random>
#include <string>
#include <vector>

using namespace decodium::ft2link;
namespace {
constexpr int rate = 12000;
constexpr double pi = 3.14159265358979323846;
std::vector<std::uint8_t> const context {'O','P','E','N'};
struct Summary {
  int trials = 0, correct = 0, wrong = 0, duplicates = 0, late = 0;
  double cpu = 0, seconds = 0, delay = 0, maximum = 0;
};
void trial(Summary& stats, int id, int level, int rv, int lead, int count,
           double hfOffset, double snr, bool noiseOnly = false) {
  WeakData bytes {};
  std::mt19937 gen(848546u + id);
  for (auto& b : bytes) b = static_cast<std::uint8_t>(gen());
  auto packet = weakPack(39 + id, bytes, context);
  // Apply offset at the modem's 1,200 Hz complex baseband sample rate.
  auto envelope = weakModulate(packet, level, rv);
  std::vector<std::complex<double>> shifted;
  for (std::size_t i = 0; i < envelope.size(); ++i)
    shifted.push_back(envelope[i] * std::polar(1.,.77+2*pi*hfOffset*i/1200.));
  auto wave = complexEnvelopeToAudio(shifted,false,rate);
  double energy = 0;
  for (float sample : wave) energy += sample*sample;
  std::normal_distribution<double> noise;
  auto sigma = std::sqrt(energy / wave.size() * rate / 5000. * std::pow(10., -snr/10.));
  std::vector<float> audio(lead + wave.size() + 3*rate);
  for (auto& sample : audio) sample = static_cast<float>(sigma * noise(gen));
  if (!noiseOnly) for (std::size_t i=0; i<wave.size(); ++i) audio[lead+i] += wave[i];
  double peak = 1.;
  for (auto s: audio) peak = std::max(peak, std::abs(static_cast<double>(s)));
  for (auto& s: audio) s = static_cast<float>(std::round(30000.*s/peak)/32768.);
  WeakAudioStream stream;
  std::vector<WeakStreamPacket> packets;
  std::size_t first = 0;
  const auto begin = std::clock();
  for (std::size_t i = 0; i < audio.size(); i += count) {
    auto end = std::min(i + count, audio.size());
    auto ok = stream.push({audio.begin()+i,audio.begin()+end}, context, &packets);
    if (!ok) std::abort();
    if (!first && !packets.empty()) first = end;
  }
  stats.cpu += static_cast<double>(std::clock()-begin)/CLOCKS_PER_SEC;
  stats.seconds += audio.size() / double(rate);
  ++stats.trials;
  if (packets.size() > 1) stats.duplicates += int(packets.size()-1);
  int correct = 0;
  for (auto const& p: packets) {
    if (!noiseOnly && p.payload == packet && p.acquisition.level == level && p.acquisition.redundancy == rv)
      ++correct;
    else ++stats.wrong;
  }
  if (correct) {
    ++stats.correct;
    auto delay = std::max(0.,double(first) - lead - wave.size());
    stats.delay += delay;
    stats.maximum = std::max(stats.maximum,delay);
    if (delay > count + 25.) ++stats.late;
  }
  std::printf("id=%d level=%d rv=%d lead=%d chunk=%d df=%.2f snr=%.1f ok=%d received=%zu end=%zu\n",
              id, level, rv, lead, count, hfOffset, snr,correct,packets.size(),first);
  std::fflush(stdout);
}
void report(char const* name,Summary const& s) {
  std::printf("%s correct=%d/%d wrong=%d duplicates=%d late=%d avg_ms=%.2f max_ms=%.2f audio_s=%.2f cpu_s=%.3f ms_per_s=%.2f\n",
              name, s.correct,s.trials,s.wrong,s.duplicates,s.late,s.delay / rate * 1000 / std::max(s.correct,1),
              s.maximum / rate * 1000,s.seconds,s.cpu,s.cpu*1000./s.seconds);
}
}
int main(int argc, char** argv) {
  bool const reportOnly = argc > 1 && std::string(argv[1]) == "--report-only";
  Summary brief, slower, challenge, noise;
  int i = 0;
  for (int lead: {0, 7, 1473, 6214, 11789, 11997, 12000, 18521})
    for (int rv=0;rv<2;++rv)
      for (int chunk: {480, 6000}) {
        int id = i++;
        trial(brief,id,0,rv,lead,chunk,id%3 ? 1.37 : -2.76,-6.);
      }
  report("short",brief);
  for (int l=1;l<6;++l) for(int rv=0;rv<2;++rv)
    trial(slower,i++,l,rv,3041,937,rv ? -1.23 : 2.46, -7.-l*2.5);
  report("long",slower);
  for (int k=0;k<32;++k)
    trial(challenge,i++,0,k%2,k*793,1440,k%3 ? -1.29 : 2.78, -10. - (k%4));
  trial(challenge,i++,5,0,3774,6000,1.37,-24.);
  trial(challenge,i++,5,1,8370,1200,-1.62,-24.);
  report("challenge",challenge);
  for (int k=0;k<24;++k)
    trial(noise,i++,0,k%2,k*780,2880,0.,0.,true);
  report("noise",noise);
  for (auto const& s : {brief,slower,challenge,noise})
    if (s.wrong || s.duplicates || (!reportOnly && s.late)) return 1;
  return reportOnly || (brief.correct==brief.trials && slower.correct==slower.trials) ? 0 : 1;
}
