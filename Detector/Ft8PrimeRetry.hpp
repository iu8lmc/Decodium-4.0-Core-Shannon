#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <vector>

namespace decodium::ft8 { struct DecodeRequest; }

namespace decodium::prime8 {
struct RetryPlan {
  bool collect;
  int reserveMs;
};
RetryPlan plan(const ft8::DecodeRequest& request, bool enabled);

struct Candidate {
  std::array<float,4> values;
  int matches;
  float pilotScore{};
};
struct Queue {
  std::mutex mutex;
  std::vector<float> residual, removedHz;
  std::vector<Candidate> misses;
  std::array<float,1920> noise {};
  void add (const float* c, int matches, const float* floor, float score=0) {
    // Priorita', non esclusione: 6-21 (prima 6-14). La prova A/B del
    // 22/12/2026 ha misurato il candidato vero scartato per CRC a -21 dB
    // con matches=17: il tetto a 14 escludeva proprio i quasi veri e
    // lasciava entrare quasi solo rumore. recover() ordina per matches
    // decrescenti, quindi i quasi veri entrano per primi nei primi tentativi.
    if (matches < 6 || matches > 21 || !std::isfinite(c[0]) ||
        !std::isfinite(c[1]) || !std::isfinite(c[2])) return;
    std::lock_guard<std::mutex> lock(mutex);
    if (misses.empty()) std::copy_n(floor,noise.size(),noise.begin());
    if (misses.size()<8192) misses.push_back({{c[0],c[1],c[2],0.f},matches,score});
  }
};
// The dispatch thread snapshots this pointer into the request before OpenMP.
inline thread_local Queue* collecting = nullptr;
inline thread_local bool adaptive = false;
int isolatedMain(int argc, char** argv);
}
