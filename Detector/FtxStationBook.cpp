// -*- Mode: C++ -*-
#include "Detector/FtxStationBook.hpp"

#include "Detector/FtxDialogue.hpp"
#include "Detector/FtxInPhase.hpp"
#include "Detector/FtxSlotClock.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <unordered_map>
#include <unordered_set>

extern "C"
{
  int ftx_encode_ft8_candidate_c (char const* message37, char* msgsent_out, int* itone_out, signed char* codeword_out);
  int ftx_ft8_message77_to_itone_c (signed char const* message77, int* itone_out);
  int ftx_ft2_message77_to_itone_c (signed char const* message77, int* itone_out);
}

namespace decodium
{
namespace ftx
{

using namespace in_phase;

namespace
{

// What it takes to show a station: in one turn, with the odds of the first word and of the
// station; or in more turns at the same place, and then something in this one too.
constexpr float kEvidence = 16.f, kMargin = 18.f;
constexpr float kSumEvidence = 8.f, kSumMargin = 20.f, kNowEvidence = 3.f, kNowMargin = 4.f;
// And from the check bits alone: everything that a station sends has its call in it, so a report
// or a 73 looks much like the CQ of the turn before.
constexpr float kCheckEvidence = 4.f;
// The first word, the station and the locator must each agree with the audio better than tones at
// random: two of them may agree so well that they make up for the third. A station that is there
// and says something else is the usual case: its call fits and the first word does not, so the word
// must be worth its share of what the call is worth.
constexpr float kChance = 5.f, kWordShare = .5f;
// What it takes to go on listening for it.
constexpr float kDoubtEvidence = 5.f, kDoubtMargin = 3.f;
constexpr float kDecoded = 20.f;          // what a decoded message is worth, for the next turns
constexpr long long kMemory = 600000;     // ms
constexpr float kRare = -7.f;             // odds of a first word that is not expected
constexpr size_t kMostWords = 40;
constexpr size_t kMostStations = 60000;

// What one turn adds to the sum. A station does not call in every turn: its absence proves little.
float turn_of (float evidence)
{
  constexpr float kCalls = .6f;
  return evidence > 30.f ? evidence + std::log (kCalls) : std::log (kCalls * std::exp (evidence) + 1.f - kCalls);
}
constexpr float kSilent = -99.f;

bool near (float hz, float start, float other_hz, float other_start)
{
  return std::fabs (hz - other_hz) < 4.f && std::fabs (start - other_start) < .08f;
}

}

SignalShape const& ft8_shape ()
{
  static SignalShape const shape {8, 1920, {{0, {3, 1, 4, 0, 6, 5, 2}}, {36, {3, 1, 4, 0, 6, 5, 2}}, {72, {3, 1, 4, 0, 6, 5, 2}}},
                                  {7, 43}, {{2, 1}, {3, 1}, {4, 1}}, 30000};
  return shape;
}

SignalShape const& ft4_shape ()
{
  static SignalShape const shape {4, 576, {{0, {0, 1, 3, 2}}, {33, {1, 0, 2, 3}}, {66, {2, 3, 1, 0}}, {99, {3, 2, 0, 1}}},
                                  {4, 37, 70}, {{3, 1}, {5, 1}, {4, 2}}, 15000};
  return shape;
}

SignalShape const& ft2_shape ()
{
  static SignalShape const shape {4, 288, ft4_shape ().sync, ft4_shape ().data, {{3, 1}, {5, 1}, {4, 2}}, 7500};
  return shape;
}

// The stations, each with the bits of its own call from the end of the first word on.
struct BookPages
{
  struct Span : Cuts
  {
    std::vector<std::uint16_t> values;    // for each station, the bits of each part
  };

  std::vector<BookStation> stations;
  std::unordered_map<std::string, size_t> index;   // of "CALL GRID"
  std::vector<int> reference;                      // bits of each data symbol of "CQ" and the first station
  std::vector<Span> spans;

  explicit BookPages (SignalShape const& shape)
  {
    for (Cuts& cuts : cuts_of (shape.spans, {{kWordBits / bits_of (shape), symbols_of (shape)}})) spans.push_back ({std::move (cuts), {}});
  }

  // `before`: other pages, where most of the stations may be already.
  void add (SignalShape const& shape, StationBook::Encode const& encode, std::vector<BookStation> const& list, BookPages const* before = nullptr)
  {
    std::vector<int> tones;
    for (BookStation const& station : list)
      {
        std::string const name = station.call + ' ' + station.grid;
        if (stations.size () >= kMostStations) return;
        if (index.count (name)) continue;
        if (before && !stations.empty ())
          {
            auto const known = before->index.find (name);
            if (known != before->index.end ())
              {
                index.emplace (name, stations.size ());
                stations.push_back (station);
                for (size_t k = 0; k < spans.size (); ++k)
                  {
                    auto const parts = static_cast<std::ptrdiff_t> (spans[k].parts.size ());
                    auto const values = before->spans[k].values.begin () + static_cast<std::ptrdiff_t> (known->second) * parts;
                    spans[k].values.insert (spans[k].values.end (), values, values + parts);
                  }
                continue;
              }
          }
        if (!encode ("CQ " + name, tones)) continue;
        std::vector<int> const data = data_of (shape, tones);
        if (stations.empty ()) reference = data;
        index.emplace (name, stations.size ());
        stations.push_back (station);
        for (Span& span : spans) pack (shape, span, data, span.values);
      }
  }
};

StationBook::StationBook (SignalShape const& shape, Encode encode)
  : m_shape (shape)
  , m_encode {std::move (encode)}
  , m_pages {std::make_shared<BookPages const> (shape)}
{
}

StationBook::~StationBook () = default;

size_t StationBook::size () const
{
  std::lock_guard<std::mutex> const lock {m_mutex};
  return m_pages->stations.size ();
}

void StationBook::replace (std::vector<BookStation> const& stations)
{
  std::shared_ptr<BookPages const> before;
  {
    std::lock_guard<std::mutex> const lock {m_mutex};
    before = m_pages;
  }
  auto pages = std::make_shared<BookPages> (m_shape);
  pages->add (m_shape, m_encode, stations, before.get ());
  std::lock_guard<std::mutex> const lock {m_mutex};
  m_new.erase (std::remove_if (m_new.begin (), m_new.end (), [&] (BookStation const& s) { return pages->index.count (s.call + ' ' + s.grid) > 0; }), m_new.end ());
  m_pages = std::move (pages);
}

void StationBook::forget ()
{
  std::lock_guard<std::mutex> const lock {m_mutex};
  m_suspects.clear ();
  m_heard.clear ();
  m_taken.clear ();
  m_thoughts.clear ();
  ++m_band;
}

void StationBook::forget_before (long long now)
{
  auto const old = [&] (long long then) { return std::llabs (since (then, now)) > kMemory + m_shape.turn / 8; };
  m_suspects.erase (std::remove_if (m_suspects.begin (), m_suspects.end (), [&] (Suspect const& s) { return old (s.last); }), m_suspects.end ());
  m_heard.erase (std::remove_if (m_heard.begin (), m_heard.end (), [&] (Heard const& h) { return old (h.slot); }), m_heard.end ());
  for (auto t = m_thoughts.begin (); t != m_thoughts.end ();) t = old (t->second.after.there) ? m_thoughts.erase (t) : std::next (t);
}

void StationBook::decoded (std::string const& message, std::string const& sender, float hz, float start, long long now)
{
  {
    std::lock_guard<std::mutex> const lock {m_mutex};
    m_taken.erase (std::remove_if (m_taken.begin (), m_taken.end (), [&] (Taken const& t) { return std::llabs (since (t.slot, now)) > 2 * m_shape.turn; }), m_taken.end ());
    m_taken.push_back ({hz, start, now});
  }
  if (sender.empty ()) return;
  // "CQ CALL GRID", "CQ DX CALL GRID", "OTHER CALL GRID" or another end.
  size_t at = message.find (' ' + sender);
  while (at != std::string::npos && at + 1 + sender.size () < message.size () && message[at + 1 + sender.size ()] != ' ') at = message.find (' ' + sender, at + 1);
  Heard heard {sender, {}, {}, false, hz, start, now};
  if (at != std::string::npos && at > 0)
    {
      heard.word = message.substr (0, at);
      heard.end = message.substr (std::min (message.size (), at + 2 + sender.size ()));
      std::string const& end = heard.end;
      heard.call = heard.word != "<...>" && end.size () == 4 && end != "RR73" && end[0] >= 'A' && end[0] <= 'R' && end[1] >= 'A' && end[1] <= 'R'
                       && end[2] >= '0' && end[2] <= '9' && end[3] >= '0' && end[3] <= '9';
    }

  std::lock_guard<std::mutex> const lock {m_mutex};
  forget_before (now);
  // The passes over the same slot find the same messages again.
  for (auto past = m_heard.rbegin (); past != m_heard.rend () && past->slot == now; ++past)
    if (past->sender == sender && past->word == heard.word && past->end == heard.end) return;
  m_heard.push_back (heard);
  if (!heard.call) return;
  Suspect const known {heard.word, sender + ' ' + heard.end, hz, start, kDecoded, kDecoded, 1, now};
  BookStation const station {sender, heard.end, 0.f};
  if (!m_pages->index.count (known.name)
      && std::none_of (m_new.begin (), m_new.end (), [&] (BookStation const& s) { return s.call == station.call && s.grid == station.grid; }))
    m_new.push_back (station);
  for (Suspect& suspect : m_suspects)
    if (suspect.word == known.word && suspect.name == known.name && std::fabs (suspect.hz - hz) < 6.f)
      {
        suspect = known;
        return;
      }
  m_suspects.push_back (known);
}

// The first words to look for: the usual ones, those heard in the last minutes, and the
// stations that call CQ in the other slots, because somebody may be answering them.
std::vector<StationBook::Word> StationBook::words (std::string const& mine, long long now) const
{
  constexpr float kCalls = 5.f, kAnswers = .16f, kFade = 300000.f;   // messages per turn; ms
  static std::pair<char const*, float> const usual[] = {{"CQ", 1.f}, {"CQ DX", .017f}, {"CQ NA", .0063f}, {"CQ POTA", .0031f}, {"CQ USA", .0024f}};
  std::unordered_map<std::string, float> rate;
  std::unordered_set<std::string> callers;
  if (!mine.empty ()) callers.insert (mine);
  long long oldest = 0;
  for (auto const& word : usual) rate[word.first] = kCalls * word.second;
  for (Heard const& heard : m_heard)
    {
      long long const age = since (heard.slot, now);
      if (same_side (age, m_shape.turn))
        {
          oldest = std::max (oldest, age);
          if (heard.call) rate[heard.word] += std::exp (-static_cast<float> (age) / kFade);
        }
      else if (age < 3 * m_shape.turn && heard.call && !heard.word.compare (0, 2, "CQ"))
        callers.insert (heard.sender);
    }
  float turns = 1.f;
  for (long long age = 0; age <= oldest; age += m_shape.turn) turns += std::exp (-static_cast<float> (age) / kFade);
  for (std::string const& caller : callers) rate[caller] += kAnswers * turns;

  std::vector<Word> result;
  float const calls = rate["CQ"];
  for (auto const& word : rate)
    {
      float const odds = std::log (word.second / calls);
      if (odds > kRare) result.push_back ({word.first, odds});
    }
  std::sort (result.begin (), result.end (), [] (Word const& a, Word const& b) { return a.odds != b.odds ? a.odds > b.odds : a.text < b.text; });
  if (result.size () > kMostWords) result.resize (kMostWords);
  return result;
}

// The stations that were decoded, and that nobody has put in the book, go there too.
std::shared_ptr<BookPages const> StationBook::learn (std::shared_ptr<BookPages const> pages, std::vector<BookStation> fresh)
{
  fresh.erase (std::remove_if (fresh.begin (), fresh.end (), [&] (BookStation const& s) { return pages->index.count (s.call + ' ' + s.grid) > 0; }), fresh.end ());
  if (fresh.empty ()) return pages;
  auto more = std::make_shared<BookPages> (*pages);
  more->add (m_shape, m_encode, fresh);
  std::lock_guard<std::mutex> const lock {m_mutex};
  if (m_pages == pages) m_pages = more;   // or else it has just been replaced
  return more;
}

namespace
{

// A first word. The code is linear: another first word flips the same bits in the call of every
// station.
struct First
{
  std::string text;
  float odds;
  std::vector<int> flip;       // for each data symbol
  std::vector<Run> runs;       // of the word
  std::vector<Run> given;      // of the word and of the synchronisation
};

// A station that was already suspected of calling at this place.
struct Expected
{
  size_t first, station;
  float hz, start;
};

// What a place says of a station.
struct Claim
{
  size_t first, station;
  float evidence, margin, hz, start, check, power;
  std::array<float, 3> chance;       // against tones at random: the first word, the station, its locator
};

// Where a message with one of the first words may be. The places where a station is expected come
// before the likeliest ones: there may be no time for all of them.
std::vector<Place> places_of (Spectra const& spectra, std::vector<Run> const& sync, std::vector<First> const& firsts, size_t everywhere,
                              std::vector<Expected> const& expected, BookSearch const& search)
{
  int const carriers = spectra.carriers (), from = spectra.first (), to = spectra.last (), threads = std::max (1, search.threads);
  auto const stop = [&] { return search.stop && search.stop (); };
  std::vector<float> heard (static_cast<size_t> (carriers) * static_cast<size_t> (to), 0.f);
  auto const row = [to] (std::vector<float>& map, int carrier) { return map.data () + static_cast<size_t> (carrier) * static_cast<size_t> (to); };
#pragma omp parallel for schedule (static) num_threads (threads)
  for (int carrier = 0; carrier < carriers; ++carrier) spectra.add (sync, carrier, from, to, row (heard, carrier) + from);

  std::vector<Place> places;
  std::vector<float> map (heard.size ());
#pragma omp parallel num_threads (threads)
  {
    std::vector<Place> mine;
    for (size_t w = 0; w < everywhere; ++w)
      {
#pragma omp for schedule (static)
        for (int carrier = 0; carrier < carriers; ++carrier)
          {
            if (stop ()) continue;
            std::copy_n (row (heard, carrier), to, row (map, carrier));
            spectra.add (firsts[w].runs, carrier, from, to, row (map, carrier) + from);
          }
#pragma omp for schedule (static)
        for (int carrier = 0; carrier < carriers; ++carrier)
          {
            if (stop ()) continue;
            for (int start = from; start < to; ++start)
              {
                float const score = row (map, carrier)[start];
                if (score <= 0.f) continue;
                bool best = true;
                for (int c = std::max (0, carrier - 3); best && c <= std::min (carriers - 1, carrier + 3); ++c)
                  {
                    float const* const other = row (map, c);
                    for (int s = std::max (from, start - 4); best && s <= std::min (to - 1, start + 4); ++s)
                      best = other[s] < score || (other[s] == score && (c > carrier || (c == carrier && s >= start)));
                  }
                if (best) mine.push_back ({score + firsts[w].odds, carrier, start, w});
              }
          }
      }
#pragma omp critical (station_book_places)
    places.insert (places.end (), mine.begin (), mine.end ());
  }
  size_t const wanted = std::min (places.size (), static_cast<size_t> (std::max (0, search.places)));
  std::partial_sort (places.begin (), places.begin () + static_cast<std::ptrdiff_t> (wanted), places.end (), [] (Place const& a, Place const& b) {
    return a.score != b.score ? a.score > b.score : a.carrier != b.carrier ? a.carrier < b.carrier : a.start != b.start ? a.start < b.start : a.first < b.first; });
  places.resize (wanted);

  std::vector<Place> result;
  auto const add = [&result] (Place const& place) {
    if (std::none_of (result.begin (), result.end (), [&] (Place const& p) { return p.carrier == place.carrier && p.start == place.start && p.first == place.first; }))
      result.push_back (place); };
  for (Expected const& station : expected)
    {
      Place best = place_near (spectra, sync, firsts[station.first].runs, station.hz, station.start);
      best.first = station.first;
      if (best.score > kNone) add (best);
    }
  for (Place const& place : places) add (place);
  return result;
}

// Compares the stations of the book with one place after the other. One for each thread.
class Reader : PlaceReader
{
public:
  Reader (SignalShape const& shape, BookPages const& pages, std::vector<float> const& chance, std::vector<char> const& done, Slot const& slot)
    : PlaceReader {shape, slot}
    , m_pages {pages}
    , m_chance {chance}
    , m_done {done}
    , m_fields {shape, single_spans (shape)}
    , m_score (pages.stations.size ())
  {
  }

  std::vector<Claim> read (Spectra const& spectra, Place const& place, First const& first, std::vector<Expected> const& expected)
  {
    std::vector<Claim> claims;
    std::vector<Offset> const offsets = settle (spectra, place, {first.given});

    std::vector<Found> awaited;
    for (Expected const& one : expected)
      if (one.first == place.first && near (one.hz, one.start, spectra.hz (place.carrier), spectra.seconds (place.start))
          && std::none_of (awaited.begin (), awaited.end (), [&] (Found const& f) { return f.station == one.station; }))
        awaited.push_back ({one.station, kNone, 0.f, 0.f, 0, 0});
    constexpr float kLeast = 4.f;   // of the synchronisation and of the first word
    if (offsets.front ().evidence < kLeast && awaited.empty ()) return claims;

    Top winners {};
    float best = kNone;
    size_t where = 0, with = 0;
    // A signal that is there, with a text that the book does not have: the mean over every text.
    std::array<float, 2> other {};
    for (size_t o = 0; o < other.size (); ++o)
      {
        Offset const& now = offsets[o];
        go (now);
        for (size_t which = 0; which < m_pages.spans.size (); ++which)
          {
            other[o] = std::max (other[o], compare (m_pages.spans[which], first, now.strength));
            Top top;
            top.fill ({0, kNone});
            for (size_t s = 0; s < m_score.size (); ++s)
              {
                float const total = m_score[s] + m_chance[s];
                if (total <= top.back ().score) continue;
                size_t k = top.size () - 1;
                for (; k > 0 && top[k - 1].score < total; --k) top[k] = top[k - 1];
                top[k] = {s, total};
              }
            for (Found& f : awaited)
              if (now.evidence + m_score[f.station] > f.evidence)
                f = {f.station, now.evidence + m_score[f.station], m_score[f.station], top[top[0].station == f.station ? 1 : 0].score, o, which};
            if (now.evidence + top[0].score <= best) continue;
            best = now.evidence + top[0].score;
            winners = top;
            where = o;
            with = which;
          }
      }

    auto const claim = [&] (Found const& found) {
      Offset const& at = offsets[found.offset];
      Claim now {place.first, found.station, found.evidence, found.own - std::max ({0.f, found.rival, other[found.offset]}), hz (at), seconds (at), 0.f, 0.f, {}};
      if (now.evidence >= 0.f && now.margin > 0.f)
        {
          go (at);
          measure (m_pages.spans[found.span], first, at.strength, now);
          if (now.evidence >= kNowEvidence && now.margin >= kNowMargin && now.check >= kCheckEvidence)
            now.chance = against_chance (m_fields, data_of_station (first, found.station), at.strength, std::vector<char> (m_fields.open.size (), 1));
        }
      claims.push_back (now); };
    for (Found const& f : awaited) claim (f);
    for (size_t k = 0; k < winners.size (); ++k)
      {
        size_t const station = winners[k].station;
        if (m_done[station] || std::any_of (awaited.begin (), awaited.end (), [&] (Found const& f) { return f.station == station; })) continue;
        float const own = winners[k].score - m_chance[station];
        claim ({station, offsets[where].evidence + own, own, winners[k ? 0 : 1].score, where, with});
      }
    return claims;
  }

private:
  struct Found { size_t station; float evidence, own, rival; size_t offset, span; };
  struct Best { size_t station; float score; };
  using Top = std::array<Best, 3>;

  // The likelihood of every station, in m_score. Returns the one of "some other text".
  float compare (BookPages::Span const& span, First const& first, int strength)
  {
    size_t const parts = span.parts.size (), stations = m_score.size ();
    float const any = tabulate (span, first.flip, strength);
    if (span.times == 1)
      {
        for (size_t s = 0; s < stations; ++s)
          {
            std::uint16_t const* const values = &span.values[s * parts];
            float sum = 0.f;
            for (size_t j = 0; j < parts; ++j) sum += m_table[j * m_size + values[j]];
            m_score[s] = sum;
          }
        return any;
      }
    std::fill (m_score.begin (), m_score.end (), 0.f);
    for (size_t b = 0; b + 1 < span.blocks.size (); ++b)
      {
        size_t const begin = static_cast<size_t> (span.blocks[b]), end = static_cast<size_t> (span.blocks[b + 1]);
        int n = 0;
        float weight = 0.f;
        for (size_t j = begin; j < end; ++j)
          {
            n += span.parts[j].count;
            weight += m_weight[j];
          }
        float const gain = weight / static_cast<float> (n * n);
        for (size_t s = 0; s < stations; ++s)
          {
            Complex sum {};
            for (size_t j = begin; j < end; ++j) sum += m_partial[j * m_size + span.values[s * parts + j]];
            m_score[s] += likelihood () (strength, n, std::norm (sum) * gain);
          }
      }
    return 0.f;
  }

  static Spans single_spans (SignalShape const& shape)
  {
    return shape.tones == 8 ? Spans {{1, 1}, {2, 1}, {3, 1}, {4, 1}} : Spans {{1, 1}, {2, 1}, {3, 1}, {5, 1}};
  }

  // The bits of every data symbol of a message.
  std::vector<int> data_of_station (First const& first, size_t station) const
  {
    std::vector<int> data = m_pages.reference;
    BookPages::Span const& span = m_pages.spans.front ();
    for (size_t j = 0; j < span.parts.size (); ++j)
      for (int k = 0; k < span.parts[j].count; ++k)
        data[static_cast<size_t> (span.parts[j].first + k)] = span.values[station * span.parts.size () + j] >> bits_of (m_shape) * (span.parts[j].count - 1 - k) & (m_shape.tones - 1);
    for (size_t k = 0; k < data.size (); ++k) data[k] ^= first.flip[k];
    return data;
  }

  Complex amplitude (BookPages::Span const& span, size_t part, First const& first, size_t station) const
  {
    int const bits = bits_of (m_shape), count = span.parts[part].count, value = span.values[station * span.parts.size () + part];
    Complex sum {};
    for (int k = 0; k < count; ++k)
      {
        int const data = span.parts[part].first + k, one = value >> bits * (count - 1 - k) & (m_shape.tones - 1);
        sum += m_tones (symbol_of (m_shape, data), gray (one ^ first.flip[static_cast<size_t> (data)], m_shape.tones));
      }
    return sum;
  }

  // What the check bits say, and the power of the signal.
  void measure (BookPages::Span const& span, First const& first, int strength, Claim& claim) const
  {
    int const checks = (kMessageBits + bits_of (m_shape) - 1) / bits_of (m_shape);
    for (size_t b = 0; b + 1 < span.blocks.size (); ++b)
      {
        size_t const begin = static_cast<size_t> (span.blocks[b]), end = static_cast<size_t> (span.blocks[b + 1]);
        if (span.parts[begin].first < checks) continue;
        Complex sum {};
        float weight = 0.f;
        int n = 0;
        for (size_t j = begin; j < end; ++j)
          {
            sum += amplitude (span, j, first, claim.station);
            n += span.parts[j].count;
            for (int k = 0; k < span.parts[j].count; ++k) weight += m_tones.trust (strength, symbol_of (m_shape, span.parts[j].first + k));
          }
        claim.check += likelihood () (strength, n, std::norm (sum) * weight / static_cast<float> (n * n));
      }
    // Of one symbol over the noise, from the sums of a few.
    BookPages::Span const& shortest = m_pages.spans.front ();
    for (size_t j = 0; j < shortest.parts.size (); ++j)
      {
        float const n = static_cast<float> (shortest.parts[j].count);
        claim.power += (std::norm (amplitude (shortest, j, first, claim.station)) / n - 1.f) / n / static_cast<float> (shortest.parts.size ());
      }
  }

  BookPages const& m_pages;
  std::vector<float> const& m_chance;
  std::vector<char> const& m_done;
  Fields const m_fields;
  std::vector<float> m_score;
};

}

std::vector<Sighting> StationBook::find (float const* audio, int count, BookSearch const& search)
{
  std::vector<Sighting> result;
  int const turn = m_shape.turn;
  std::shared_ptr<BookPages const> pages;
  std::vector<BookStation> fresh;
  std::vector<Suspect> suspects;   // of this turn
  std::vector<Heard> heard;
  std::vector<Taken> taken;
  Thoughts thoughts;
  std::vector<Word> asked;
  unsigned band;
  {
    std::lock_guard<std::mutex> const lock {m_mutex};
    forget_before (search.now);
    for (auto s = m_suspects.begin (); s != m_suspects.end ();)
      {
        long long const age = since (s->last, search.now);
        if (age < turn / 8 || !same_side (age, turn))
          {
            ++s;
            continue;
          }
        suspects.push_back (*s);
        s = m_suspects.erase (s);
      }
    heard = m_heard;
    std::copy_if (m_taken.begin (), m_taken.end (), std::back_inserter (taken), [&] (Taken const& t) { return std::llabs (since (t.slot, search.now)) < turn / 8; });
    thoughts = m_thoughts;
    band = m_band;
    asked = words (search.mine, search.now);
    pages = m_pages;
    fresh = m_new;
  }
  pages = learn (pages, std::move (fresh));
  size_t const stations = pages->stations.size ();

  // How likely each station is to call now: the ones that called in the last turns are the
  // first, the ones that were transmitting in the slot before are listening.
  std::vector<float> chance (stations);
  std::vector<char> done (stations, 0);
  {
    std::unordered_map<std::string, long long> last;
    std::unordered_set<std::string> now;
    for (Heard const& h : heard)
      {
        long long const age = since (h.slot, search.now);
        if (age < turn / 8) now.insert (h.sender);
        else
          {
            auto const known = last.emplace (h.sender, age);
            if (!known.second && age < known.first->second) known.first->second = age;
          }
      }
    for (size_t s = 0; s < stations; ++s)
      {
        BookStation const& station = pages->stations[s];
        chance[s] = station.odds;
        done[s] = now.count (station.call) > 0 || station.call == search.mine;
        auto const known = last.find (station.call);
        if (known == last.end ()) continue;
        long long const age = known->second;
        if (same_side (age, turn)) chance[s] = std::max (chance[s], age < 3 * turn ? 4.5f : age < 5 * turn ? 4.f : 3.f);
        else if (age < turn) chance[s] = -4.f;
        else chance[s] = std::max (chance[s], 2.5f);
      }
  }

  std::vector<Run> sync;
  for (Run const& run : sync_of (m_shape)) cut (m_shape, run, sync);
  std::vector<First> firsts;
  auto const prepare = [&] (std::string const& text, float odds) {
    First first {text, odds, {}, {}, sync};
    std::vector<int> sent;
    BookStation const& reference = pages->stations.front ();
    if (!m_encode (text + ' ' + reference.call + ' ' + reference.grid, sent)) return false;
    first.flip = data_of (m_shape, sent);
    for (size_t k = 0; k < first.flip.size (); ++k) first.flip[k] ^= pages->reference[k];
    Run run;
    for (int k = 0; k < kWordBits / bits_of (m_shape); ++k)
      run.emplace_back (symbol_of (m_shape, k), sent[static_cast<size_t> (symbol_of (m_shape, k))]);
    cut (m_shape, run, first.runs);
    first.given.insert (first.given.end (), first.runs.begin (), first.runs.end ());
    firsts.push_back (std::move (first));
    return true; };
  if (stations)
    for (Word const& word : asked) prepare (word.text, word.odds);
  size_t const everywhere = firsts.size ();   // the words of the suspects only where the suspects are

  std::vector<Expected> expected;
  std::vector<size_t> suspectOf;
  for (size_t k = 0; k < suspects.size (); ++k)
    {
      auto const station = pages->index.find (suspects[k].name);
      if (station == pages->index.end () || done[station->second]) continue;
      auto word = std::find_if (firsts.begin (), firsts.end (), [&] (First const& f) { return f.text == suspects[k].word; });
      if (word == firsts.end ())
        {
          if (!prepare (suspects[k].word, kRare)) continue;
          word = firsts.end () - 1;
        }
      expected.push_back ({static_cast<size_t> (word - firsts.begin ()), station->second, suspects[k].hz, suspects[k].start});
      suspectOf.push_back (k);
    }

  std::unordered_map<size_t, Claim> best;     // by station: it sends one message, from one place
  std::atomic<bool> hurried {false};
  std::vector<Sighting> next;
  Spectra const spectra {m_shape, audio, count, search};
  if (!spectra.empty ())
    {
      likelihood ();
      Slot const slot {m_shape, audio, count};
      static bool const follow = [] {
        char const* const set = std::getenv ("DECODIUM_FTX_DIALOGUE");
        return !set || *set != '0'; } ();
      if (follow) next = Dialogue {m_shape, m_encode, heard, thoughts, pages->stations, search}.listen (spectra, slot, search, thoughts);
      std::vector<Place> const places = places_of (spectra, sync, firsts, everywhere, expected, search);
      std::vector<std::vector<Claim>> claims (places.size ());
#pragma omp parallel num_threads (std::max (1, search.threads))
      {
        Reader reader {m_shape, *pages, chance, done, slot};
#pragma omp for schedule (dynamic)
        for (int p = 0; p < static_cast<int> (places.size ()); ++p)
          {
            Place const& place = places[static_cast<size_t> (p)];
            if (search.stop && search.stop ()) hurried = true;
            else claims[static_cast<size_t> (p)] = reader.read (spectra, place, firsts[place.first], expected);
          }
      }
      for (auto const& list : claims)
        for (Claim const& now : list)
          {
            auto const known = best.emplace (now.station, now);
            if (!known.second && now.evidence + firsts[now.first].odds > known.first->second.evidence + firsts[known.first->second.first].odds) known.first->second = now;
          }
    }

  // What is left of a signal that was decoded and removed looks like a station to whom does not
  // know it. Two stations are hardly ever so close, in frequency and in time.
  float const tone = 12000.f / static_cast<float> (m_shape.samples), symbol = 1.f / tone;
  for (BookSearch::Place const& place : search.taken) taken.push_back ({place.hz, place.start, search.now});
  auto const left_over = [&] (float hz, float start) {
    return std::any_of (taken.begin (), taken.end (), [&] (Taken const& t) { return std::fabs (hz - t.hz) < tone / 4 && std::fabs (start - t.start) < symbol / 4; }); };

  std::vector<char> met (suspects.size (), 0);
  std::vector<Suspect> kept;
  for (auto const& entry : best)
    {
      Claim const& now = entry.second;
      if (!search.all && left_over (now.hz, now.start)) continue;
      BookStation const& station = pages->stations[now.station];
      std::string const& word = firsts[now.first].text;
      std::string const name = station.call + ' ' + station.grid;
      float const odds = chance[now.station] + firsts[now.first].odds;
      Sighting s {word + ' ' + name, station.call, now.hz, now.start, snr_of (m_shape, now.power),
                  now.evidence + odds, now.margin + odds, now.evidence + odds, now.margin + odds, 1, now.check, odds, false};
      for (size_t e = 0; e < expected.size (); ++e)
        {
          Suspect const& past = suspects[suspectOf[e]];
          if (met[suspectOf[e]] || expected[e].station != now.station || expected[e].first != now.first || !near (past.hz, past.start, now.hz, now.start)) continue;
          met[suspectOf[e]] = 1;
          s.sum = past.sum + turn_of (now.evidence);
          s.sum_margin = past.sum_margin + turn_of (now.margin);
          s.turns = past.turns + 1;
          break;
        }
      if (s.sum >= kDoubtEvidence && s.sum_margin >= kDoubtMargin)
        kept.push_back ({word, name, s.hz, s.start, std::min (s.sum, 60.f), std::min (s.sum_margin, 60.f), s.turns, search.now});
      bool const once = s.evidence >= kEvidence && s.margin >= kMargin;
      bool const more = s.turns > 1 && now.evidence >= kNowEvidence && now.margin >= kNowMargin && s.sum >= kSumEvidence && s.sum_margin >= kSumMargin;
      bool const each = *std::min_element (now.chance.begin (), now.chance.end ()) >= kChance && now.chance[0] >= kWordShare * now.chance[1];
      if (((once || more) && each && now.check >= kCheckEvidence) || (search.all && s.sum >= 8.f && s.sum_margin >= 4.f)) result.push_back (s);
    }
  // The ones that did not call now may call again. Silent is who was looked for, once for each turn.
  for (size_t k = 0; k < suspects.size (); ++k)
    {
      if (met[k]) continue;
      bool const searched = suspects[k].hz >= search.low && suspects[k].hz <= search.high
                            && suspects[k].start >= search.first_start && suspects[k].start <= search.last_start;
      if (!hurried && searched && suspects[k].silent != search.now)
        {
          suspects[k].silent = search.now;
          suspects[k].sum += turn_of (kSilent);
          suspects[k].sum_margin += turn_of (kSilent);
        }
      if (suspects[k].sum >= kDoubtEvidence && suspects[k].sum_margin >= kDoubtMargin) kept.push_back (suspects[k]);
    }
  {
    std::lock_guard<std::mutex> const lock {m_mutex};
    if (band == m_band)
      {
        m_suspects.insert (m_suspects.end (), kept.begin (), kept.end ());
        m_thoughts = std::move (thoughts);
      }
  }

  // A station sends one message.
  std::sort (next.begin (), next.end (), [] (Sighting const& a, Sighting const& b) { return a.margin > b.margin; });
  for (Sighting const& now : next)
    if (search.all || (!left_over (now.hz, now.start) && std::none_of (result.begin (), result.end (), [&] (Sighting const& s) { return s.sender == now.sender; }))) result.push_back (now);
  // One place holds one signal, unless each one of two stations was expected there.
  std::sort (result.begin (), result.end (), [] (Sighting const& a, Sighting const& b) { return a.sum != b.sum ? a.sum > b.sum : a.message < b.message; });
  if (search.all) return result;
  std::vector<Sighting> chosen;
  for (Sighting const& now : result)
    if (std::none_of (chosen.begin (), chosen.end (), [&] (Sighting const& other) { return !(now.followed && other.followed) && std::fabs (now.hz - other.hz) < tone && std::fabs (now.start - other.start) < symbol; }))
      chosen.push_back (now);
  return chosen;
}

namespace
{

// The encoder gives what it cannot pack to an older one, and that one begins by forgetting the
// callsigns that this thread knows by their hash: from then on the decoders print "<...>" for
// them. The first word of a message comes from what was decoded and may be anything ("TU; K1ABC"),
// so a text goes to the encoder only when it is sure to be packed: as a free text if as nothing
// else, and with a report that can be read back; or a hashed callsign that calls an ordinary one.
bool packs (std::string const& message)
{
  auto const letter = [] (char c) { return c >= 'A' && c <= 'Z'; };
  auto const digit = [] (char c) { return c >= '0' && c <= '9'; };
  auto const either = [&] (char c) { return letter (c) || digit (c); };
  std::vector<std::string> words;
  for (size_t at = 0; at < message.size ();)
    {
      size_t const end = std::min (message.find (' ', at), message.size ());
      if (end > at) words.push_back (message.substr (at, end - at));
      at = end + 1;
    }
  if (words.empty ()) return false;

  // What the encoder reads as a report, "R+7"; it can read back the ones of two digits up to "+49",
  // at the end of the message.
  auto const number = [&] (std::string const& word) {
    size_t const sign = word[0] == 'R' ? 1 : 0;
    return word.size () > sign + 1 && (word[sign] == '+' || word[sign] == '-')
           && std::all_of (word.begin () + static_cast<std::ptrdiff_t> (sign) + 1, word.end (), digit); };
  auto const report = [&] (std::string const& word) {
    return number (word) && word.size () == (word[0] == 'R' ? 4u : 3u) && (word[word.size () - 3] == '-' || word[word.size () - 2] < '5'); };
  if (message.find_first_of ("<>") == std::string::npos)
    return std::all_of (message.begin (), message.end (), [&] (char c) { return either (c) || c == ' ' || c == '+' || c == '-' || c == '.' || c == '/' || c == '?'; })
           && std::none_of (words.begin (), words.end () - 1, number) && (!number (words.back ()) || report (words.back ()));

  // "<PJ4/K1ABC> W9XYZ -11". An ordinary callsign: a letter in its first two characters, a digit
  // second or third, then one to three letters.
  std::string const& hashed = words[0];
  if (words.size () < 2 || words.size () > 4 || hashed.size () < 5 || hashed.size () > 13 || hashed.front () != '<' || hashed.back () != '>'
      || !std::all_of (hashed.begin () + 1, hashed.end () - 1, [&] (char c) { return either (c) || c == '/'; })) return false;
  std::string const& call = words[1];
  size_t const size = call.size (), area = size > 2 && digit (call[2]) ? 2 : 1;
  if (size < area + 2 || size > area + 4 || (call[0] == 'Q' && call != "QU1RK") || !(letter (call[0]) || letter (call[1])) || !either (call[0])
      || !either (call[1]) || !digit (call[area]) || !std::all_of (call.begin () + static_cast<std::ptrdiff_t> (area) + 1, call.end (), letter)) return false;
  if (words.size () == 2) return true;
  std::string const& end = words.back ();
  bool const grid = end.size () == 4 && end[0] >= 'A' && end[0] <= 'R' && end[1] >= 'A' && end[1] <= 'R' && digit (end[2]) && digit (end[3]);
  return words.size () == 4 ? grid && words[2] == "R" : grid || end == "RRR" || end == "73" || report (end);
}

// The message goes in the same 77 bits in every mode.
bool tones_of (std::string const& message, int count, int (*to_tones) (signed char const*, int*), std::vector<int>& tones)
{
  std::array<char, 37> text, sent;
  if (message.size () > text.size () || !packs (message)) return false;
  text.fill (' ');
  std::copy (message.begin (), message.end (), text.begin ());
  std::array<int, 79> ft8;
  std::array<signed char, 174> code;
  // What cannot be sent as it is comes back changed.
  if (!ftx_encode_ft8_candidate_c (text.data (), sent.data (), ft8.data (), code.data ()) || sent != text) return false;
  tones.assign (static_cast<size_t> (count), 0);
  return to_tones (code.data (), tones.data ()) != 0;
}

}

StationBook& ft8_book ()
{
  static StationBook book {ft8_shape (), [] (std::string const& message, std::vector<int>& tones) {
    return tones_of (message, 79, ftx_ft8_message77_to_itone_c, tones); }};
  return book;
}

StationBook& ft4_book ()
{
  static StationBook book {ft4_shape (), [] (std::string const& message, std::vector<int>& tones) {
    return tones_of (message, 103, ftx_ft2_message77_to_itone_c, tones); }};
  return book;
}

StationBook& ft2_book ()
{
  static StationBook book {ft2_shape (), [] (std::string const& message, std::vector<int>& tones) {
    return tones_of (message, 103, ftx_ft2_message77_to_itone_c, tones); }};
  return book;
}

void replace_stations (std::vector<BookStation> const& stations)
{
  ft8_book ().replace (stations);
  ft4_book ().replace (stations);
  ft2_book ().replace (stations);
}

}
}
