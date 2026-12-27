#pragma once
#include "Ft8PrimeRetry.hpp"
#include <type_traits>
#include <cstdint>

// The one-shot and streaming helpers share the same fixed-size wire layout.
// Only value types may be copied between processes through shared memory.
namespace decodium::prime8 {
struct Hit {
  std::array<char,37> message {};
  std::array<signed char,77> bits {};
  float frequency {}, dt {}, quality {};
  int snr {};
  bool combined {};
};
struct Packet {
  std::array<short,180000> audio {};
  std::array<float,1920> noise {};
  std::array<Candidate,96> attempts {};
  std::array<Hit,108> hits {};
  int count {}, recovered {};
  std::int64_t slot {-1}, dialHz {};
  std::uint64_t session {};
};
static_assert(std::is_trivially_copyable_v<Packet>);
}
