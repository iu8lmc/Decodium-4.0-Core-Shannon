// -*- Mode: C++ -*-
#ifndef FTX_RESIDUAL_SEARCH_HPP
#define FTX_RESIDUAL_SEARCH_HPP

#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace decodium
{
namespace ftx
{

// SECOND SEARCH OF A SLOT ALREADY DECODED (FT2, FT4, FT8).
//
// While a slot is decoded, each signal is estimated and removed with the ones
// not decoded yet still in the audio, and that error stays in what is left.
// Once the ordinary decode has finished, every signal can be given back and
// estimated again with all the others removed.
//
// What remains is then weighted by its own noise. The decoders trust every
// symbol of a signal alike, as if the noise were the same all along the slot.
// On the air it is not: static crashes, splatter and the leftovers of strong
// fading signals last a few milliseconds or fill part of the band. Dividing
// each stretch by the noise power measured there is what makes the sums over
// the symbols of a weak signal come out best.

// Blocks of `ms` milliseconds in bands of `band` Hz (0: the whole band at once).
// `ms` 0 leaves the audio as it is.
struct NoiseWeight
{
  int ms;
  int band;
};

// Multiply the audio (12000 samples/s) by typical over actual noise power.
void weight_by_noise (float* audio, int size, NoiseWeight weight);

// The decoded signals of one FT2 or FT4 slot, estimated together.
class SlotResidual
{
public:
  // Removes from the audio one signal of known tones, starting at `start` s.
  using Subtract = void (*) (float* audio, int const* tones, float hz, float start);

  struct Signal
  {
    std::vector<int> tones;
    float hz;
    float start;
    int snr;
  };

  SlotResidual (std::vector<float> audio, Subtract subtract);

  void add (Signal signal);
  // Estimate every signal again with all the others removed, strongest first.
  // `stop` is asked between one signal and the next.
  template <typename Stop>
  bool refit (int passes, Stop&& stop)
  {
    for (int pass = 0; pass < passes; ++pass)
      for (size_t k = 0; k < m_fits.size (); ++k)
        {
          if (stop ()) return false;
          refit_one (k);
        }
    return true;
  }
  // Take out the signals added since then, strongest first.
  template <typename Stop>
  bool fit_new (Stop&& stop)
  {
    for (size_t k = 0; k < m_fits.size (); ++k)
      if (m_fits[k].wave.empty ())
        {
          if (stop ()) return false;
          refit_one (k);
        }
    return true;
  }
  // What is left, weighted and scaled for the decoders.
  std::vector<short> weighted (NoiseWeight weight) const;
  std::vector<float> const& audio () const { return m_audio; }

private:
  struct Fit
  {
    Signal signal;
    std::vector<float> wave;   // what this signal takes out of the audio
  };

  void refit_one (size_t index);

  std::vector<float> m_audio;
  std::vector<Fit> m_fits;     // strongest first
  Subtract m_subtract;
};

// The callsign that sent a message, without prefix or suffix; empty when the message does not
// tell, or gives it only as a hash.
std::string sender_of (std::string const& message, signed char const* bits77);

// One row of a slot, as contradicted () sees it.
struct ShownRow
{
  // Read from the audio alone; as a message expected there; as the message of the slots
  // before, checked against this one; by the station book or the dialogue reader.
  enum Kind {decoded, expected, replayed, recognised};
  std::string sender;       // empty when the message does not tell
  std::string message;      // anything that tells two messages apart
  float hz;
  Kind kind;
};

// A station sends one message at a time. (Those that send more at once keep them well apart.)
// Of the rows of one sender in the same place, the ones that were not decoded give way to the
// decoded one. And the message of the slots before gives way to what was recognised there:
// that was measured against the other messages of the station, the old one was only checked
// by itself, and passes by chance when the station goes on with the next one.
// Returns the rows to take away, the last one first.
std::vector<int> contradicted (std::vector<ShownRow> const& rows);

// Several searches of the same slot are as many chances for noise to pass for a
// message. What noise makes up has no reason to name a station already heard, to
// give a sender a locator of its own country, or to come out of two searches the
// same: a message is believed when it does at least one of these.
//
// `bits77` tells the kind of message. A station sent only as a short hash proves
// nothing: noise gives one too, and some known station always matches it. Neither
// do two searches that agree on a free text or on a callsign of any letters: they
// look at the same noise, and nothing in those words can be wrong.
class HeardCalls
{
public:
  void add_call (std::string const& call);
  void add_message (std::string const& message, signed char const* bits77);  // both stations
  // `ap`: the type of a priori used by the decoder. A station that it took for
  // granted proves nothing by being there: the first one of the message in types 2
  // to 6, the sender in type 7. `start`: when the message began, in seconds from
  // any origin. A new station that fails all the tests gets in when it is heard
  // again, in another transmission.
  bool believe (std::string const& message, signed char const* bits77, int searches, int ap, double start);
  // What else speaks for a message of the ordinary searches, apart from what was supposed.
  // `station`: every station in it was already heard. `place`: the sender was not, but its
  // locator is in its country. `part`: nothing speaks for one of its two stations. A locator
  // out of place leaves nothing.
  enum class Support {none, part, place, station};
  Support support (std::string const& message, signed char const* bits77, int ap);
  // For a type 7 result of the ordinary searches: does the rest of the message agree with
  // the sender, which was taken for granted?
  bool believe_rest (std::string const& message, signed char const* bits77);

private:
  std::mutex m_mutex;
  std::unordered_set<std::string> m_calls;
  std::unordered_map<std::string, double> m_doubts;
};

// The stations of the logs and of this session, in any mode.
HeardCalls& heard_calls ();

}
}

#endif
