#pragma once

#include "Ft8PrimePacket.hpp"
#include "Ft8PrimeBatch.hpp"
#include <cstdint>
#include <complex>
#include <vector>

namespace decodium::prime8 {

// Only the first blind measurement of an undecoded signal is eligible.
// No saved message, AP hypothesis, decoder feedback or previous sum.
struct Observation {
  float hz {}, dt {};
  int sync {};
  std::array<std::complex<float>,79*8> spectra;
};

bool combineTriple(const Observation&,const Observation&,const Observation&,Hit&);
bool combine(const Observation& previous, const Observation& current, Hit& result);

struct Window {
  std::int64_t slot {-1};
  std::int64_t dialHz {};
  std::uint64_t session {};
  std::array<short,64> samples {};
  std::vector<Observation> misses;

  bool follows(const Window& previous) const {
    return slot >= 2 && slot - 2 == previous.slot && dialHz > 0 &&
           dialHz == previous.dialHz && session == previous.session &&
           samples != previous.samples;
  }
};

void retryCandidates(Packet& packet, float* audio, Window* capture, Batch batch);

inline bool nearby(const Observation& a, const Observation& b) {
  return a.sync >= 7 && b.sync >= 7 && std::abs(a.hz-b.hz) <= 2.5f &&
         std::abs(a.dt-b.dt) <= .12f;
}

} // namespace decodium::prime8
