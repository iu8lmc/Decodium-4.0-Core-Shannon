// -*- Mode: C++ -*-
#ifndef FTX_SLOT_CLOCK_HPP
#define FTX_SLOT_CLOCK_HPP

#include <algorithm>
#include <cstdlib>

namespace decodium
{
namespace ftx
{

// Milliseconds from one slot to another. The clock of the slots starts again at midnight, and a
// late pass over a slot can come after the first one over the next: then this is negative.
inline long long since (long long then, long long now)
{
  constexpr long long kDay = 24LL * 3600 * 1000;
  long long const age = (now - then) % kDay;
  return age > kDay / 2 ? age - kDay : age < -kDay / 2 ? age + kDay : age;
}

// Stations transmit in one slot and listen in the next one. `turn`: from one transmission of a
// station to its next one.
inline bool same_side (long long age, long long turn)
{
  long long const rest = (age % turn + turn) % turn;
  return std::min (rest, turn - rest) < turn / 8;
}

// Has the dial left the band of the requests before this one? What was heard there says nothing
// here. A small move is not a change of band: a radio can work split by moving the dial for as
// long as it transmits.
inline bool band_left (long long& dial, long long now)
{
  bool const left = dial > 0 && now > 0 && std::llabs (now - dial) > 100000;
  if (now > 0) dial = now;
  return left;
}

}
}

#endif
