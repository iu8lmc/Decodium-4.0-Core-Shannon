#include "Detector/FtxKnownMessages.hpp"

#include "Detector/FtxResidualSearch.hpp"
#include "Detector/FtxSlotClock.hpp"

#include <cstdlib>
#include <unordered_set>
#include <utility>

namespace decodium
{
namespace ftx
{
namespace
{

// The passes of one slot, or a clock that is not the one of the slots, may be a little apart.
constexpr long long kSlack = 2000;

}

void KnownMessages::add (KnownMessage message)
{
  std::lock_guard<std::mutex> const lock {m_mutex};
  forget_before (message.ms);
  m_messages.push_back (std::move (message));
}

void KnownMessages::forget_before (long long now)
{
  m_messages.erase (std::remove_if (m_messages.begin (), m_messages.end (), [&] (KnownMessage const& m) {
    return std::llabs (since (m.ms, now)) > m_memory + kSlack; }), m_messages.end ());
}

std::vector<KnownMessage> KnownMessages::expected (long long now)
{
  std::lock_guard<std::mutex> const lock {m_mutex};
  forget_before (now);
  std::unordered_set<std::string> given;
  for (KnownMessage const& m : m_messages)
    if (since (m.ms, now) <= kSlack) given.insert (sender_of (m.text, m.bits.data ()));
  std::vector<KnownMessage> result;
  for (auto m = m_messages.rbegin (); m != m_messages.rend (); ++m)
    {
      long long const age = since (m->ms, now);
      if (age <= kSlack || std::llabs ((age + m_turn / 2) % m_turn - m_turn / 2) > kSlack
          || given.count (sender_of (m->text, m->bits.data ()))) continue;
      if (std::none_of (result.begin (), result.end (), [&] (KnownMessage const& known) {
            return known.bits == m->bits && std::fabs (known.hz - m->hz) < 10.f; }))
        result.push_back (*m);
    }
  return result;
}

std::vector<KnownMessage> KnownMessages::recent (long long now)
{
  std::lock_guard<std::mutex> const lock {m_mutex};
  forget_before (now);
  return {m_messages.rbegin (), m_messages.rend ()};
}

void KnownMessages::clear ()
{
  std::lock_guard<std::mutex> const lock {m_mutex};
  m_messages.clear ();
}

}
}
