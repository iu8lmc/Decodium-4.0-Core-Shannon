// -*- Mode: C++ -*-
#ifndef FTX_STATION_BOOK_HPP
#define FTX_STATION_BOOK_HPP

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace decodium
{
namespace ftx
{

// STATIONS HEARD IN THE PAST (FT2, FT4, FT8).
//
// A station that calls CQ, or that answers one, sends the same words for months: its callsign
// and its locator. A log of a few months holds most of the stations that will call tonight. For
// each of them nothing is left to decode: every tone of the call is known, and the question is
// only whether it is in the audio. That takes several dB less than reading a message that could
// be anything. The idea is the "deep search" of JT65 (J. Taylor, 2005).
//
// The tones are one symbol rate apart, so the amplitudes of the tones of a message add up in
// phase for as long as the path holds still, and no phase has to be known. The places to look
// at come from the symbols that are the same for all the stations: the synchronisation and the
// first word of the message, "CQ" or the station that is being called. There, every station of
// the book gets the likelihood of its own tones against noise.
//
// Two mistakes are possible, and each has its own threshold. The audio may hold no signal at
// all; or it may hold a real call from a station that is not in the book, and then some
// callsign of the book is always the closest one.

// How a mode puts a message on the air.
struct SignalShape
{
  struct Sync
  {
    int first;                              // symbol
    std::vector<int> tones;
  };
  int tones;                                // 8, 4
  int samples;                              // of one symbol, at 12000 samples/s
  std::vector<Sync> sync;
  std::vector<int> data;                    // first symbol of each run of 29 data symbols
  // Symbols added in phase: so many together, so many times. The best one tells how still the
  // path is.
  std::vector<std::pair<int, int>> spans;
  int turn;                                 // ms from one transmission of a station to its next one
};

SignalShape const& ft8_shape ();
SignalShape const& ft4_shape ();
SignalShape const& ft2_shape ();

struct BookStation
{
  std::string call;
  std::string grid;
  float odds;       // log of how likely it is to be heard, compared with an average station
};

struct Sighting
{
  std::string message, sender;
  float hz;
  float start;      // seconds from the beginning of the audio
  float snr;        // dB in 2500 Hz
  // Log likelihoods. What each turn says of the message against noise, and of the text that
  // follows the first word against any other one.
  float evidence, margin;       // of this turn, `odds` included
  float sum, sum_margin;        // of the last turns too
  int turns;
  float check;                  // the part of the margin that comes from the check bits
  float odds;                   // of the first word and of the station
  bool followed;                // the next message of a station of the last turns: FtxDialogue.hpp
};

struct BookSearch
{
  float low, high;                     // Hz
  float first_start, last_start;       // seconds from the beginning of the audio
  int places;                          // how many to look at
  int threads;
  long long now;                       // ms of the clock at the beginning of the audio
  std::string mine;                    // our own callsign, when somebody may be calling it
  std::function<bool ()> stop;         // asked by every thread between two pieces of work
  bool all {false};                    // the doubtful ones too: only for measuring
  // Signals decoded in this audio, for a caller that knows where they are better than decoded ()
  // can be told: Hz, and seconds from the beginning of the audio.
  struct Place { float hz, start; };
  std::vector<Place> taken {};
};

// A message of the last minutes: "WORD SENDER END".
struct Heard
{
  std::string sender;
  std::string word, end;               // nothing when the message has another form
  bool call;                           // the end is a locator: "WORD CALL GRID"
  float hz, start;
  long long slot;
};

// What a station may have said in a turn in which it was not decoded.
struct Thought
{
  struct Guess
  {
    std::string word, end;             // "?": something else
    float p;
  };
  struct State
  {
    long long there;                   // the last turn in which it was transmitting
    std::vector<Guess> guesses;
  };
  long long slot;
  State before, after;                 // the slot is searched more than once, always from `before`
};
using Thoughts = std::unordered_map<std::string, Thought>;     // of each station

struct BookPages;

class StationBook
{
public:
  // `encode` gives every tone of a message, or false when the message cannot be sent as it is.
  using Encode = std::function<bool (std::string const& message, std::vector<int>& tones)>;

  StationBook (SignalShape const& shape, Encode encode);
  ~StationBook ();

  // From any thread. The searches in progress go on with the stations they started with.
  void replace (std::vector<BookStation> const& stations);
  size_t size () const;

  // A message decoded in the slot that began at `now`, and the station that sent it.
  void decoded (std::string const& message, std::string const& sender, float hz, float start, long long now);

  // The last minutes do not count any more: another band.
  void forget ();

  // Look for "CQ CALL GRID", for the calls to the stations that are being called now, and for the
  // next message of the stations of the last turns.
  std::vector<Sighting> find (float const* audio, int count, BookSearch const& search);

private:
  struct Word
  {
    std::string text;
    float odds;           // log of how often it is sent, compared with "CQ"
  };
  // A station that may be calling, with what the past turns say of it. The same station in the
  // same place, turn after turn, takes less evidence each time than a station out of nowhere.
  struct Suspect
  {
    std::string word;     // "CQ"
    std::string name;     // "CALL GRID"
    float hz, start;
    float sum, sum_margin;
    int turns;
    long long last;       // turn
    long long silent {-1};   // last turn in which it was looked for and not found
  };

  // Where something was decoded.
  struct Taken { float hz, start; long long slot; };

  void forget_before (long long now);
  std::vector<Word> words (std::string const& mine, long long now) const;
  std::shared_ptr<BookPages const> learn (std::shared_ptr<BookPages const> pages, std::vector<BookStation> fresh);

  SignalShape const& m_shape;
  Encode const m_encode;
  std::mutex mutable m_mutex;
  std::shared_ptr<BookPages const> m_pages;
  std::vector<Suspect> m_suspects;
  std::vector<Heard> m_heard;
  std::vector<Taken> m_taken;
  Thoughts m_thoughts;
  unsigned m_band {0};                                        // how many times everything was forgotten
  std::vector<BookStation> m_new;                             // decoded, and not in the list of replace ()
};

// The a priori type of the rows of the book in the lists: "a9".
constexpr int kStationBookType = 9;

// One book for each mode, with the same stations.
StationBook& ft8_book ();
StationBook& ft4_book ();
StationBook& ft2_book ();
void replace_stations (std::vector<BookStation> const& stations);

}
}

#endif
