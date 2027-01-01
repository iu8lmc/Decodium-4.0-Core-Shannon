// -*- Mode: C++ -*-
#ifndef FTX_DIALOGUE_HPP
#define FTX_DIALOGUE_HPP

#include "Detector/FtxInPhase.hpp"

#include <string>
#include <unordered_set>
#include <vector>

namespace decodium
{
namespace ftx
{

// WHAT A STATION SAYS NEXT (FT2, FT4, FT8).
//
// A station heard in the last turns is at the same place with the next message of its contact, and
// few messages may come next: the same one again, the next of the sequence, a CQ, a call to
// somebody else. Its callsign and the synchronisation are some thirty known symbols: they tell
// whether it is there, and where exactly. Then each of those messages gets the likelihood of its
// own tones.
//
// The one that is shown has won twice. Against the other messages of the list, each one with the
// odds of coming next. And against chance, because no list holds everything: another text changes
// half of the check bits, so tones at random should not agree with these ones as well as the audio
// does, neither with the station being called, nor with the sender, nor with the end.
//
// When the words are not clear, what the station may have said is kept with its odds, and the next
// turn starts from there.
class Dialogue
{
public:
  // `heard`: the messages of the last minutes, the oldest first. `stations`: other locators.
  Dialogue (SignalShape const& shape, StationBook::Encode const& encode, std::vector<Heard> const& heard, Thoughts const& thoughts,
            std::vector<BookStation> const& stations, BookSearch const& search);

  // What was understood of each station goes in `thoughts`.
  std::vector<Sighting> listen (in_phase::Spectra const& spectra, in_phase::Slot const& slot, BookSearch const& search, Thoughts& thoughts) const;

private:
  friend class Listener;
  // The first or the last part of a message, as changes to one message: the code is linear.
  struct Said
  {
    std::string text;
    int kind;                                     // of the end
    std::vector<int> flip;                        // for each data symbol
    std::vector<std::vector<std::uint16_t>> bits; // for each cut, of each part
  };
  struct Talk
  {
    std::string call;
    std::vector<Thought::Guess> before;
    std::vector<Said> grids;                      // the ends with its own locator
    std::vector<float> weight;                    // of each word, as somebody to call
    std::vector<int> data;                        // of a message of this station, for each data symbol
    std::vector<in_phase::Run> runs;              // its callsign
    std::vector<std::vector<in_phase::Run>> known;   // with the synchronisation, for each cut
    float hz, start;
    int age;                                      // turns
  };

  bool say (std::string const& message, std::vector<int>& data) const;
  Said const& end (Talk const& talk, size_t e) const { return e < m_ends.size () ? m_ends[e] : talk.grids[e - m_ends.size ()]; }
  std::vector<float> odds (Talk const& talk, float& unlisted) const;

  SignalShape const& m_shape;
  StationBook::Encode const& m_encode;
  std::vector<in_phase::Run> m_sync;
  in_phase::Fields m_fields;
  std::vector<Said> m_words, m_ends;
  std::vector<float> m_forms;                     // of each word: how many of the CQs are like this one
  std::vector<Talk> m_talks;
};

}
}

#endif
