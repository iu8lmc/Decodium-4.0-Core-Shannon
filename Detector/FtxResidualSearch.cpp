#include "Detector/FtxResidualSearch.hpp"

#include "Detector/FftCompat.hpp"
#include "Detector/FtxContestMessage.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <sstream>
#include <utility>

namespace decodium
{
namespace ftx
{
namespace
{

constexpr int kSamplesPerMs = 12;

void weigh (float* audio, int size, int width)
{
  int const blocks = size / width;
  if (blocks < 3) return;
  std::vector<float> power (static_cast<size_t> (blocks), 0.f);
  std::vector<float> sorted;
  sorted.reserve (power.size ());
  for (int k = 0; k < blocks; ++k)
    {
      float const* const block = audio + k * width;
      float sum = 0.f;
      for (int i = 0; i < width; ++i) sum += block[i] * block[i];
      power[static_cast<size_t> (k)] = sum;
      if (sum > 0.f) sorted.push_back (sum);
    }
  if (sorted.empty ()) return;
  std::nth_element (sorted.begin (), sorted.begin () + sorted.size () / 2, sorted.end ());
  float const median = sorted[sorted.size () / 2];
  // One gain per block, held at both ends and interpolated between the centres.
  std::vector<float> gain (static_cast<size_t> (blocks + 2));
  for (int k = -1; k <= blocks; ++k)
    gain[static_cast<size_t> (k + 1)] = std::min (
        2.f, median / std::max (power[static_cast<size_t> (std::min (std::max (k, 0), blocks - 1))], 1.e-6f));
  for (int i = 0; i < size; ++i)
    {
      float const at = (static_cast<float> (i) - .5f * width) / width;
      int const k = std::min (static_cast<int> (std::floor (at)), blocks - 1);
      float const from = gain[static_cast<size_t> (k + 1)];
      audio[i] *= from + std::min (at - k, 1.f) * (gain[static_cast<size_t> (k + 2)] - from);
    }
}

}

void weight_by_noise (float* audio, int size, NoiseWeight weight)
{
  if (!audio || size <= 0 || weight.ms <= 0) return;
  int const width = weight.ms * kSamplesPerMs;
  if (weight.band <= 0)
    {
      weigh (audio, size, width);
      return;
    }
  // Overlapping triangular bands: with all the gains at one they add up to the
  // original audio.
  int const bins = size / 2 + 1;
  auto* const time = static_cast<float*> (fftwf_malloc (sizeof (float) * static_cast<size_t> (size)));
  auto* const freq = static_cast<fftwf_complex*> (fftwf_malloc (sizeof (fftwf_complex) * static_cast<size_t> (bins)));
  auto const forward = fft_compat::plan_dft_r2c_1d (size, time, freq, FFTW_ESTIMATE);
  auto const inverse = fft_compat::plan_dft_c2r_1d (size, freq, time, FFTW_ESTIMATE);
  if (time && freq && forward && inverse)
    {
      std::copy_n (audio, size, time);
      fftwf_execute (forward);
      std::vector<std::complex<float>> spectrum (static_cast<size_t> (bins));
      for (int i = 0; i < bins; ++i)
        spectrum[static_cast<size_t> (i)] = {freq[i][0] / size, freq[i][1] / size};
      std::fill_n (audio, size, 0.f);
      float const hz = 1000.f * kSamplesPerMs / size;
      for (int centre = 0; centre <= 6000; centre += weight.band)
        {
          for (int i = 0; i < bins; ++i)
            {
              float const taper = std::max (0.f, 1.f - std::abs (i * hz - centre) / weight.band);
              freq[i][0] = spectrum[static_cast<size_t> (i)].real () * taper;
              freq[i][1] = spectrum[static_cast<size_t> (i)].imag () * taper;
            }
          fftwf_execute (inverse);
          weigh (time, size, width);
          for (int i = 0; i < size; ++i) audio[i] += time[i];
        }
    }
  fft_compat::destroy_plan (forward);
  fft_compat::destroy_plan (inverse);
  fftwf_free (time);
  fftwf_free (freq);
}

SlotResidual::SlotResidual (std::vector<float> audio, Subtract subtract)
  : m_audio {std::move (audio)}
  , m_subtract {subtract}
{
}

void SlotResidual::add (Signal signal)
{
  auto const place = std::find_if (m_fits.begin (), m_fits.end (), [&] (Fit const& fit) {
    return fit.signal.snr < signal.snr; });
  m_fits.insert (place, Fit {std::move (signal), {}});
}

void SlotResidual::refit_one (size_t index)
{
  Fit& fit = m_fits[index];
  for (size_t i = 0; i < fit.wave.size (); ++i) m_audio[i] += fit.wave[i];
  fit.wave = m_audio;
  m_subtract (m_audio.data (), fit.signal.tones.data (), fit.signal.hz, fit.signal.start);
  for (size_t i = 0; i < fit.wave.size (); ++i) fit.wave[i] -= m_audio[i];
}

std::vector<short> SlotResidual::weighted (NoiseWeight weight) const
{
  std::vector<float> audio = m_audio;
  weight_by_noise (audio.data (), static_cast<int> (audio.size ()), weight);
  double sum = 0;
  float peak = 0;
  for (float value : audio)
    {
      sum += static_cast<double> (value) * value;
      peak = std::max (peak, std::fabs (value));
    }
  std::vector<short> result (audio.size (), 0);
  if (!(peak > 0)) return result;
  // Loud enough for the rounding not to matter, without clipping.
  double const rms = std::sqrt (sum / static_cast<double> (audio.size ()));
  double const scale = std::min (2000. / rms, 32000. / peak);
  for (size_t i = 0; i < audio.size (); ++i)
    result[i] = static_cast<short> (std::lround (audio[i] * scale));
  return result;
}

namespace
{

bool is_grid (std::string const& word)
{
  return word.size () == 4 && word != "RR73" && word[0] >= 'A' && word[0] <= 'R' && word[1] >= 'A' && word[1] <= 'R'
      && word[2] >= '0' && word[2] <= '9' && word[3] >= '0' && word[3] <= '9';
}

// The longest part of a callsign between the slashes; empty when it is not one.
std::string base_call (std::string token)
{
  token.erase (std::remove_if (token.begin (), token.end (), [] (char c) { return c == '<' || c == '>'; }), token.end ());
  std::string base;
  std::istringstream parts (token);
  for (std::string part; std::getline (parts, part, '/');)
    if (part.size () > base.size ()) base = part;
  if (base.size () < 3 || base == "RR73") return {};
  bool letter = false, digit = false;
  for (char c : base)
    {
      bool const isLetter = c >= 'A' && c <= 'Z', isDigit = c >= '0' && c <= '9';
      if (!isLetter && !isDigit) return {};
      letter = letter || isLetter;
      digit = digit || isDigit;
    }
  return letter && digit && !is_grid (base) ? base : std::string {};
}

int three_bits (signed char const* bits77, int first)
{
  return bits77 ? 4 * (bits77[first] != 0) + 2 * (bits77[first + 1] != 0) + (bits77[first + 2] != 0) : 0;
}

// Ordinary callsigns, with the fields that go with them.
bool is_structured (signed char const* bits77)
{
  int const i3 = three_bits (bits77, 74);
  return !bits77 || (i3 >= 1 && i3 <= 3);
}

// The words of the message, without the callsigns sent as a hash.
std::vector<std::string> words (std::string const& message, signed char const* bits77)
{
  std::vector<std::string> result;
  std::istringstream in (message);
  for (std::string word; in >> word;) result.push_back (word);
  auto const bit = [&] (int i) { return bits77 && bits77[i] != 0; };
  int const i3 = three_bits (bits77, 74), n3 = three_bits (bits77, 71);
  auto const hashed = [&] (size_t i) { if (i < result.size ()) result[i] = "<...>"; };
  if (i3 == 4 && !bit (73)) hashed (bit (70) ? 1 : 0);
  if (i3 == 5) { hashed (0); hashed (1); }
  if (i3 == 0 && n3 == 1) hashed (3);
  result.erase (std::remove (result.begin (), result.end (), "TU;"), result.end ());
  return result;
}

bool is_cq (std::string const& word)
{
  return word.rfind ("CQ", 0) == 0 && (word.size () == 2 || word[2] == '_');
}

// The callsign that sent the message, without prefix or suffix; empty when the
// message does not tell.
std::string sender (std::vector<std::string> const& list)
{
  if (list.empty ()) return {};
  if (!is_cq (list[0])) return list.size () > 1 ? base_call (list[1]) : std::string {};
  for (size_t i = 1; i < list.size (); ++i)
    if (std::string const call = base_call (list[i]); !call.empty ()) return call;
  return {};
}

}

std::string sender_of (std::string const& message, signed char const* bits77)
{
  return sender (words (message, bits77));
}

std::vector<int> contradicted (std::vector<ShownRow> const& rows)
{
  std::vector<char> gone (rows.size (), 0);
  auto const together = [&] (size_t a, size_t b) {
    return a != b && !gone[b] && !rows[a].sender.empty () && rows[b].sender == rows[a].sender && std::fabs (rows[b].hz - rows[a].hz) < 12.f; };
  // First what was decoded, so that a row that goes takes nothing with it.
  for (size_t i = 0; i < rows.size (); ++i)
    for (size_t k = 0; k < rows.size () && rows[i].kind != ShownRow::decoded && !gone[i]; ++k)
      gone[i] = together (i, k) && rows[k].kind == ShownRow::decoded;
  for (size_t i = 0; i < rows.size (); ++i)
    for (size_t k = 0; k < rows.size () && rows[i].kind == ShownRow::replayed && !gone[i]; ++k)
      gone[i] = together (i, k) && rows[k].kind == ShownRow::recognised && rows[k].message != rows[i].message;
  std::vector<int> result;
  for (size_t i = rows.size (); i-- > 0;)
    if (gone[i]) result.push_back (static_cast<int> (i));
  return result;
}

HeardCalls& heard_calls ()
{
  static HeardCalls calls;
  return calls;
}

void HeardCalls::add_call (std::string const& call)
{
  std::string const base = base_call (call);
  if (base.empty ()) return;
  std::lock_guard<std::mutex> const lock {m_mutex};
  if (m_calls.size () > 100000) m_calls.clear ();
  m_calls.insert (base);
}

void HeardCalls::add_message (std::string const& message, signed char const* bits77)
{
  std::vector<std::string> const list = words (message, bits77);
  add_call (sender (list));
  if (list.size () > 1 && !is_cq (list[0])) add_call (list[0]);
}

// When the assumed sender is not there, the rest is noise: a station never heard, with /P or
// /R half of the times, and a locator anywhere in the world.
bool HeardCalls::believe_rest (std::string const& message, signed char const* bits77)
{
  int const i3 = three_bits (bits77, 74);
  if (i3 != 1 && i3 != 2) return false;   // elsewhere the bits taken for granted are not the sender
  std::vector<std::string> const list = words (message, bits77);
  if (list.size () < 2) return true;
  std::string const& first = list[0];
  std::string const call = sender (list);
  if (first == "CQ" && base_call (list[1]) == call) return true;   // noise writes CQ XYZ, not CQ
  {
    std::lock_guard<std::mutex> const lock {m_mutex};
    if (m_calls.count (base_call (first)) > 0) return true;
  }
  std::string const suffix = first.size () > 2 ? first.substr (first.size () - 2) : std::string {};
  if (suffix == "/P" || suffix == "/R") return false;
  return call.empty () || !is_grid (list.back ()) || locator_in_country (call, list.back ());
}

HeardCalls::Support HeardCalls::support (std::string const& message, signed char const* bits77, int ap)
{
  bool const firstGiven = ap >= 2 && ap <= 6, secondGiven = ap >= 3;
  std::vector<std::string> const list = words (message, bits77);
  if (list.size () < 2) return Support::none;
  std::string const from = sender (list);
  bool const placed = is_grid (list.back ());
  if (placed && (from.empty () || !locator_in_country (from, list.back ()))) return Support::none;
  // The two stations to look up: empty for a CQ, for a hash and for what was supposed.
  // "A RR73; B <DXpedition> -10" has both before the one that sends it.
  std::string const first = firstGiven || is_cq (list[0]) ? std::string {} : base_call (list[0]);
  std::string const second = secondGiven ? std::string {}
      : list.size () > 2 && list[1] == "RR73;" ? base_call (list[2]) : from;
  std::lock_guard<std::mutex> const lock {m_mutex};
  bool const firstHeard = m_calls.count (first) > 0, secondHeard = m_calls.count (second) > 0;
  if (!firstHeard && !secondHeard && !placed) return Support::none;
  // A wrong word close to the right one keeps one of the stations and makes the other up.
  bool const firstNew = !first.empty () && !firstHeard, secondNew = !second.empty () && !secondHeard;
  if (firstNew || (secondNew && !placed)) return Support::part;
  return !secondNew && (firstHeard || secondHeard) ? Support::station : Support::place;
}

bool HeardCalls::believe (std::string const& message, signed char const* bits77, int searches, int ap, double start)
{
  bool const firstGiven = ap >= 2 && ap <= 6, senderGiven = ap == 7;
  std::vector<std::string> const list = words (message, bits77);
  std::string const call = sender (list);
  std::lock_guard<std::mutex> const lock {m_mutex};
  bool good = (searches > 1 && is_structured (bits77)) || (!call.empty () && !senderGiven && m_calls.count (call) > 0);
  if (!good && !firstGiven && list.size () > 1 && !is_cq (list[0]))
    good = m_calls.count (base_call (list[0])) > 0;
  if (!good && !call.empty () && is_grid (list.back ()))
    good = locator_in_country (call, list.back ());
  if (!good && !call.empty () && !senderGiven)
    {
      if (m_doubts.size () > 5000) m_doubts.clear ();
      // The shortest frame, FT2, lasts 2.5 s.
      good = std::fabs (start - m_doubts.try_emplace (call, start).first->second) > 2.;
    }
  if (good && !call.empty ()) m_calls.insert (call);
  return good;
}

}
}
