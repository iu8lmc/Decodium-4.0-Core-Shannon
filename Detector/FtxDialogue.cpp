// -*- Mode: C++ -*-
#include "Detector/FtxDialogue.hpp"

#include "Detector/FtxSlotClock.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <unordered_map>

namespace decodium
{
namespace ftx
{

using namespace in_phase;

namespace
{

// What it takes to show a message. Log odds: against the other messages of the list; and against
// chance, with the odds of the message, for the station being called and for the sender and the end.
constexpr float kInside = 4.f, kWordChance = 6.f, kOtherChance = 4.f;

constexpr int kTurns = 10;                    // how long a station is waited for
constexpr size_t kMostWords = 250;
constexpr int kReportLow = -26, kReportHigh = 20;

enum Kind { kGrid, kRogerGrid, kReport, kRogerReport, kRR73, kRRR, kBye, kNothing, kKinds };
constexpr int kAfterCq = kKinds, kAfterUnknown = kKinds + 1;

// What followed a message of each kind, in 1.2 million messages of the logs and in one hour of a
// contest: to the same station, with each end; a CQ; to another station, and then which row of
// kToOthers it follows.
struct Next { float same[kKinds], cq, other; int row; };
constexpr Next kNext[] = {
  {{.680f, .015f, .008f, .120f, .070f, .004f, .010f, .003f}, .030f, .060f, 1},    // locator
  {{.010f, .500f, .005f, .010f, .030f, .004f, .300f, .001f}, .060f, .080f, 0},    // R locator
  {{.003f, .003f, .500f, .008f, .330f, .016f, .012f, .001f}, .065f, .062f, 0},    // report
  {{.002f, .002f, .005f, .400f, .016f, .003f, .500f, .001f}, .022f, .049f, 1},    // R report
  {{.002f, .002f, .002f, .002f, .155f, .004f, .022f, .001f}, .430f, .380f, 0},    // RR73
  {{.002f, .001f, .002f, .002f, .010f, .450f, .130f, .001f}, .240f, .160f, 0},    // RRR
  {{.002f, .001f, .002f, .002f, .008f, .001f, .040f, .001f}, .240f, .700f, 1},    // 73
  {{.010f, .001f, .005f, .060f, .010f, .002f, .010f, .800f}, .020f, .080f, 1},    // nothing
  {{0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f}, .800f, .190f, 0},                    // CQ
  {{0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f}, .150f, .250f, 0}};                   // not understood
// With each end. Who was being called goes on with a report, who was calling with the locator.
constexpr float kToOthers[2][kKinds] = {
  {.11f, .25f, .55f, .04f, .02f, .003f, .010f, .007f},     // of a station that was being called
  {.80f, .03f, .07f, .05f, .03f, .002f, .015f, .003f}};    // of a station that was calling
constexpr float kUnlisted = .33f;                          // of the calls to others: to stations never heard
// A station that transmits now, 1, 2, ... turns after the last time; somebody else in its place.
constexpr float kHere[kTurns] = {.35f, .25f, .20f, .15f, .12f, .10f, .08f, .07f, .06f, .05f};
constexpr float kStranger = .15f;

// From `at` to the end of the text: "JN61", "-07".
bool is_grid (std::string const& text, size_t at = 0)
{
  return text.size () == at + 4 && text.compare (at, 4, "RR73") != 0 && text[at] >= 'A' && text[at] <= 'R' && text[at + 1] >= 'A' && text[at + 1] <= 'R'
         && text[at + 2] >= '0' && text[at + 2] <= '9' && text[at + 3] >= '0' && text[at + 3] <= '9';
}

bool is_report (std::string const& text, size_t at = 0)
{
  return text.size () == at + 3 && (text[at] == '-' || text[at] == '+') && text[at + 1] >= '0' && text[at + 1] <= '9' && text[at + 2] >= '0'
         && text[at + 2] <= '9';
}

// A contest exchange or a free text ("R 1D EMA", "R 5") only begins like one of these ends: an end
// is a locator or a report when all of it has the form.
Kind kind_of (std::string const& end)
{
  if (end == "RR73") return kRR73;
  if (end == "RRR") return kRRR;
  if (end == "73") return kBye;
  if (is_report (end)) return kReport;
  if (is_grid (end)) return kGrid;
  if (end.size () > 1 && end[0] == 'R')
    {
      if (is_report (end, 1)) return kRogerReport;
      if (end[1] == ' ' && is_grid (end, 2)) return kRogerGrid;
    }
  return kNothing;
}

bool is_cq (std::string const& word) { return !word.compare (0, 2, "CQ") && (word.size () == 2 || word[2] == ' '); }

bool is_call (std::string const& word)
{
  return word.size () >= 3 && word.find_first_of (" <") == std::string::npos && word.find_first_of ("0123456789") != std::string::npos
         && word.find_first_of ("ABCDEFGHIJKLMNOPQRSTUVWXYZ") != std::string::npos;
}

// The place of a station is known, so more ways of adding its symbols can be tried than for the
// book: a path with a fast flutter keeps no phase from one symbol to the next.
Spans const& spans_of (SignalShape const& shape)
{
  static Spans const eight {{1, 1}, {2, 1}, {3, 1}, {4, 1}}, four {{1, 1}, {2, 1}, {3, 1}, {5, 1}, {4, 2}};
  return shape.tones == 8 ? eight : four;
}

void flip (std::vector<int>& data, std::vector<int> const& other)
{
  for (size_t k = 0; k < data.size (); ++k) data[k] ^= other[k];
}

}

bool Dialogue::say (std::string const& message, std::vector<int>& data) const
{
  std::vector<int> tones;
  if (!m_encode (message, tones)) return false;
  data = data_of (m_shape, tones);
  return true;
}

Dialogue::Dialogue (SignalShape const& shape, StationBook::Encode const& encode, std::vector<Heard> const& heard, Thoughts const& thoughts,
                    std::vector<BookStation> const& stations, BookSearch const& search)
  : m_shape {shape}
  , m_encode {encode}
{
  int const turn = shape.turn;
  std::unordered_set<std::string> done {search.mine};
  std::unordered_map<std::string, float> weight, forms {{"CQ", 5.f}};
  std::unordered_map<std::string, std::string> grids;                      // the last one of each station

  for (auto h = heard.rbegin (); h != heard.rend (); ++h)
    {
      if (h->word.empty ()) continue;
      long long const age = since (h->slot, search.now);
      bool const listening = !same_side (age, turn), cq = is_cq (h->word);
      int const kind = kind_of (h->end);
      if (kind == kGrid || kind == kRogerGrid) grids.emplace (h->sender, h->end.substr (kind == kGrid ? 0 : 2));
      // Who may be called: first of all the stations that listen now.
      float& own = weight[h->sender];
      own = std::max (own, listening ? 1.f : .1f);
      if (cq) forms[h->word] += 1.f;
      else if (is_call (h->word))
        {
          float& other = weight[h->word];
          other = std::max (other, .5f);
        }

      if (listening) continue;
      if (age < turn / 8) done.insert (h->sender);
      if (done.count (h->sender)) continue;
      // Where it was the last time, and the time before if it has moved.
      Talk const* last = nullptr;
      int places = 0;
      for (Talk const& talk : m_talks)
        if (talk.call == h->sender)
          {
            if (!last) last = &talk;
            places += std::fabs (talk.hz - h->hz) < 6.f ? 2 : 1;
          }
      if (places > 1) continue;
      // A thought is made of what the station said in the slots of the search that left it: in the
      // other slots it is not what was thought of this message.
      auto const thought = thoughts.find (h->sender);
      bool const later = thought != thoughts.end () && same_side (since (thought->second.slot, search.now), turn) && since (h->slot, thought->second.slot) > 0;
      Thought::State const* const state = !later ? nullptr : thought->second.slot == search.now ? &thought->second.before : &thought->second.after;
      long long const quiet = state && since (h->slot, state->there) > 0 ? since (state->there, search.now) : age;
      if (quiet > kTurns * turn + turn / 8) continue;
      Talk talk;
      talk.call = h->sender;
      if (last) talk.before = last->before;
      else if (state) talk.before = state->guesses;
      else talk.before.push_back ({h->word == "<...>" ? "?" : h->word, h->end, 1.f});
      talk.hz = h->hz;
      talk.start = h->start;
      talk.age = std::max (1, static_cast<int> ((quiet + turn / 2) / turn));
      m_talks.push_back (std::move (talk));
    }
  if (m_talks.empty ()) return;

  std::vector<int> reference;
  if (!say ("K1ABC W9XYZ EN37", reference))
    {
      m_talks.clear ();
      return;
    }
  m_fields = Fields {shape, spans_of (shape)};
  std::vector<Run> const sync = sync_of (shape);
  for (Run const& run : sync) cut (shape, run, m_sync);

  auto const add = [&] (std::string const& text, std::string const& message, std::vector<Said>& list) {
    Said said {text, kind_of (text), {}, {}};
    if (!say (message, said.flip)) return;
    flip (said.flip, reference);
    for (Cuts const& cuts : m_fields.open)
      {
        said.bits.emplace_back ();
        pack (shape, cuts, said.flip, said.bits.back ());
      }
    list.push_back (std::move (said)); };
  auto const add_end = [&] (std::string const& text, std::vector<Said>& list) { add (text, "K1ABC W9XYZ" + (text.empty () ? text : ' ' + text), list); };
  for (char const* text : {"RR73", "RRR", "73", ""}) add_end (text, m_ends);
  for (int report = kReportLow; report <= kReportHigh; ++report)
    {
      char text[16];
      std::snprintf (text, sizeof text, "%+03d", report);
      add_end (text, m_ends);
      add_end (std::string {"R"} + text, m_ends);
    }

  // The words: the likeliest stations, every form of CQ, and what the stations were saying.
  std::vector<std::pair<std::string, float>> list (weight.begin (), weight.end ());
  std::sort (list.begin (), list.end (), [] (auto const& a, auto const& b) { return a.second != b.second ? a.second > b.second : a.first < b.first; });
  if (list.size () > kMostWords) list.resize (kMostWords);
  float all = 0.f;
  for (auto const& form : forms)
    {
      all += form.second;
      list.emplace_back (form.first, 0.f);
    }
  std::unordered_set<std::string> listed;
  for (auto const& one : list) listed.insert (one.first);
  for (Talk const& talk : m_talks)
    for (Thought::Guess const& guess : talk.before)
      if (guess.word != "?" && listed.insert (guess.word).second) list.emplace_back (guess.word, 0.f);
  std::vector<float> weights;
  for (auto const& one : list)
    {
      size_t const before = m_words.size ();
      add (one.first, one.first + " W9XYZ EN37", m_words);
      if (m_words.size () == before) continue;
      weights.push_back (one.second);
      auto const form = forms.find (one.first);
      m_forms.push_back (form != forms.end () ? form->second / all : is_cq (one.first) ? .001f : 0.f);
    }

  std::unordered_set<std::string> wanted;
  for (Talk const& talk : m_talks) wanted.insert (talk.call);
  for (BookStation const& station : stations) if (wanted.count (station.call)) grids.emplace (station.call, station.grid);
  for (Talk& talk : m_talks)
    {
      if (!say ("K1ABC " + talk.call + " EN37", talk.data)) continue;     // not in this form
      auto const grid = grids.find (talk.call);
      if (grid != grids.end ())
        for (std::string const& text : {grid->second, "R " + grid->second}) add_end (text, talk.grids);
      for (size_t w = 0; w < m_words.size (); ++w) talk.weight.push_back (m_words[w].text == talk.call ? 0.f : weights[w]);
      Run own;
      for (int k = m_fields.sender; k < m_fields.end; ++k) own.emplace_back (symbol_of (shape, k), gray (talk.data[static_cast<size_t> (k)], shape.tones));
      cut (shape, own, talk.runs);
      for (auto const& span : spans_of (shape))
        {
          size_t const longest = static_cast<size_t> (span.first * span.second);
          talk.known.emplace_back ();
          auto const slice = [&] (Run const& run) {
            for (size_t k = 0; k < run.size (); k += longest)
              talk.known.back ().emplace_back (run.begin () + static_cast<std::ptrdiff_t> (k), run.begin () + static_cast<std::ptrdiff_t> (std::min (run.size (), k + longest))); };
          for (Run const& run : sync) slice (run);
          slice (own);
        }
    }
  m_talks.erase (std::remove_if (m_talks.begin (), m_talks.end (), [] (Talk const& talk) { return talk.known.empty (); }), m_talks.end ());
}

// The odds of every message, word by word with all its ends; `unlisted`: of any other text.
std::vector<float> Dialogue::odds (Talk const& talk, float& unlisted) const
{
  size_t const ends = m_ends.size () + talk.grids.size ();
  std::array<int, kKinds> alike {};               // the reports, the locators
  for (size_t e = 0; e < ends; ++e) ++alike[static_cast<size_t> (end (talk, e).kind)];
  std::vector<float> result (m_words.size () * ends, 0.f);
  unlisted = .01f;
  for (Thought::Guess const& before : talk.before)
    {
      bool const understood = before.word != "?", called = understood && is_cq (before.word);
      int const last = !understood ? kAfterUnknown : called ? kAfterCq : kind_of (before.end);
      Next const& next = kNext[last];
      unlisted += before.p * (understood ? next.other * kUnlisted : .5f);
      float others = 0.f;
      for (size_t w = 0; w < m_words.size (); ++w)
        if (m_words[w].text != before.word) others += talk.weight[w];
      for (size_t w = 0; w < m_words.size (); ++w)
        {
          bool const same = m_words[w].text == before.word;
          for (size_t e = 0; e < ends; ++e)
            {
              Said const& said = end (talk, e);
              float const share = 1.f / static_cast<float> (alike[static_cast<size_t> (said.kind)]);
              float p = 0.f;
              if (m_forms[w] > 0.f)
                {
                  if (said.kind != kGrid && said.kind != kNothing) continue;
                  float const located = talk.grids.empty () ? 0.f : .93f;
                  p = next.cq * (said.kind == kGrid ? located * share : 1.f - located) * (same ? .97f : called ? .03f : m_forms[w]);
                }
              else if (same)
                {
                  bool const report = said.kind == kReport || said.kind == kRogerReport;
                  p = next.same[said.kind] * (said.text == before.end ? report ? .9f : 1.f : report && said.kind == last ? .1f * share : share);
                }
              else if (talk.weight[w] > 0.f)
                p = next.other * (1.f - kUnlisted) * talk.weight[w] / others * kToOthers[next.row][said.kind] * share;
              result[w * ends + e] += p * before.p;
            }
        }
    }
  return result;
}

// One station after the other. One for each thread.
class Listener : PlaceReader
{
public:
  struct Answer
  {
    bool listened {false};
    bool sure {false};
    std::string word, end;
    std::vector<int> data;                     // of the message
    float evidence {0.f}, inside {0.f}, check {0.f}, power {0.f}, hz {0.f}, start {0.f};
    float there {0.f};                         // how likely it is that the station transmits
    std::vector<Thought::Guess> guesses;       // what it may be saying, or what it may have said before
  };

  Listener (Dialogue const& dialogue, Slot const& slot)
    : PlaceReader {dialogue.m_shape, slot}
    , m_dialogue {dialogue}
  {
  }

  Answer listen (Spectra const& spectra, Dialogue::Talk const& talk)
  {
    Answer answer;
    Place const place = place_near (spectra, m_dialogue.m_sync, talk.runs, talk.hz, talk.start);
    if (place.score <= kNone) return answer;     // not in the audio
    std::vector<Offset> const offsets = settle (spectra, place, talk.known);

    std::vector<Dialogue::Said> const& words = m_dialogue.m_words;
    size_t const ends = m_dialogue.m_ends.size () + talk.grids.size (), count = words.size () * ends;
    float unlisted = 0.f;
    std::vector<float> const odds = m_dialogue.odds (talk, unlisted);
    std::vector<float> prior (count, kNone), score (count, kNone);
    std::vector<size_t> listed, from (count, 0);
    for (size_t w = 0; w < words.size (); ++w)
      {
        // Where there is hardly anything, only what is likely anyway.
        if (offsets.front ().evidence < 1.f && m_dialogue.m_forms[w] <= 0.f
            && std::none_of (talk.before.begin (), talk.before.end (), [&] (Thought::Guess const& g) { return g.word == words[w].text; })) continue;
        for (size_t k = w * ends; k < (w + 1) * ends; ++k)
          {
            if (odds[k] <= 1e-12f) continue;
            prior[k] = std::log (odds[k]);
            listed.push_back (k);
          }
      }
    if (listed.empty ()) return answer;

    // Every message at the best place and added in the best way, then the best ones at three places
    // and in every way.
    constexpr size_t kPlaces = 3, kRefined = 200;
    std::vector<size_t> tried = listed;
    size_t const ways = m_dialogue.m_fields.open.size ();
    size_t const best_way = static_cast<size_t> (std::max_element (offsets[0].each.begin (), offsets[0].each.end ()) - offsets[0].each.begin ());
    float other = kNone, stranger = kNone;       // another text; another station
    for (size_t look = 0; look < kPlaces * ways; ++look)
      {
        size_t const o = look / ways, way = (look + best_way) % ways;
        Offset const& now = offsets[o];
        if (look && tried.size () > kRefined)
          {
            std::nth_element (tried.begin (), tried.begin () + kRefined, tried.end (), [&] (size_t a, size_t b) { return score[a] + prior[a] > score[b] + prior[b]; });
            tried.resize (kRefined);
          }
        if (!good (now, way)) continue;
        go (now);
        Cuts const& cuts = m_dialogue.m_fields.open[way];
        float const called = cuts.times == 1 ? tabulate (m_dialogue.m_fields.call[way], talk.data, now.strength) : kNone, any = tabulate (cuts, talk.data, now.strength);
        if (cuts.times == 1)
          {
            other = std::max (other, now.each[way] + any);
            stranger = std::max (stranger, m_tones.evidence (m_dialogue.m_sync, now.strength) + called + any);
          }
        for (size_t const k : tried)
          {
            float const sum = now.each[way] + compare (cuts, words[k / ends].bits[way], m_dialogue.end (talk, k % ends).bits[way], now.strength);
            if (sum <= score[k]) continue;
            score[k] = sum;
            from[k] = look;
          }
      }

    size_t best = listed.front ();
    for (size_t const k : listed) if (score[k] + prior[k] > score[best] + prior[best]) best = k;
    Offset const& at = offsets[from[best] / ways];
    Dialogue::Said const& word = words[best / ends];
    Dialogue::Said const& end = m_dialogue.end (talk, best % ends);
    answer.listened = true;
    answer.word = word.text;
    answer.end = end.text;
    answer.evidence = score[best];
    answer.hz = hz (at);
    answer.start = seconds (at);

    // The odds of everything else, compared with the best one.
    double const most = score[best] + prior[best], here = kHere[std::min (talk.age, kTurns) - 1];
    double others = 0.;
    for (size_t const k : listed) if (k != best) others += std::exp (score[k] + prior[k] - most);
    double const unknown = unlisted * std::exp (other - most);
    double const absent = ((1. - here) * std::exp (-most) + kStranger * std::exp (stranger - most)) / here;
    double const total = 1. + others + unknown + absent;
    answer.there = static_cast<float> (1. - absent / total);
    answer.inside = static_cast<float> (-std::log (others + std::exp (-most) / here + 1e-30));     // nothing at all is one of the others
    // A text that is not in the list, or a signal spoiled by others: half of the time nothing was learnt.
    double const lost = .5 * unknown / total, before = absent / total + lost;
    auto const guess = [&answer] (std::string const& text, std::string const& tail, double p) {
      if (p < .002) return;
      auto const same = std::find_if (answer.guesses.begin (), answer.guesses.end (), [&] (Thought::Guess const& g) { return g.word == text && g.end == tail; });
      if (same != answer.guesses.end ()) same->p += static_cast<float> (p);
      else answer.guesses.push_back ({text, tail, static_cast<float> (p)}); };
    for (size_t const k : listed) guess (words[k / ends].text, m_dialogue.end (talk, k % ends).text, std::exp (score[k] + prior[k] - most) / total);
    guess ("?", {}, lost);
    for (Thought::Guess const& g : talk.before) guess (g.word, g.end, g.p * before);
    std::sort (answer.guesses.begin (), answer.guesses.end (), [] (Thought::Guess const& a, Thought::Guess const& b) { return a.p > b.p; });
    if (answer.guesses.size () > kMostGuesses) answer.guesses.resize (kMostGuesses);
    float sum = 0.f;
    for (Thought::Guess const& g : answer.guesses) sum += g.p;
    for (Thought::Guess& g : answer.guesses) g.p /= sum;

    if (answer.inside < kInside) return answer;
    answer.data = talk.data;
    flip (answer.data, word.flip);
    flip (answer.data, end.flip);
    go (at);
    std::vector<char> fit;
    for (size_t way = 0; way < ways; ++way) fit.push_back (good (at, way));
    std::array<float, 3> const chance = against_chance (m_dialogue.m_fields, answer.data, at.strength, fit);
    answer.sure = chance[0] + prior[best] >= kWordChance && std::min (chance[1], chance[2]) + prior[best] >= kOtherChance;
    measure (answer, at, m_dialogue.m_fields.open[(from[best] + best_way) % ways]);
    return answer;
  }

private:
  static constexpr size_t kMostGuesses = 12;

  // This way of adding the symbols fits the path about as well as the best one.
  static bool good (Offset const& at, size_t way) { return at.each[way] >= at.evidence - 6.f; }

  // The likelihood of a message, from the last tabulate ().
  float compare (Cuts const& cuts, std::vector<std::uint16_t> const& word, std::vector<std::uint16_t> const& end, int strength) const
  {
    float sum = 0.f;
    if (cuts.times == 1)
      {
        for (size_t j = 0; j < cuts.parts.size (); ++j) sum += m_table[j * m_size + static_cast<size_t> (word[j] ^ end[j])];
        return sum;
      }
    for (size_t b = 0; b + 1 < cuts.blocks.size (); ++b)
      {
        Complex z {};
        int n = 0;
        float weight = 0.f;
        for (size_t j = static_cast<size_t> (cuts.blocks[b]); j < static_cast<size_t> (cuts.blocks[b + 1]); ++j)
          {
            z += m_partial[j * m_size + static_cast<size_t> (word[j] ^ end[j])];
            n += cuts.parts[j].count;
            weight += m_weight[j];
          }
        sum += likelihood () (strength, n, std::norm (z) * weight / static_cast<float> (n * n));
      }
    return sum;
  }

  // What the check bits say, and the power of the signal in one symbol over the noise.
  void measure (Answer& answer, Offset const& at, Cuts const& cuts) const
  {
    auto const add = [&] (int first, int count, int strength, float& weight) {
      Complex sum {};
      weight = 0.f;
      for (int k = first; k < first + count; ++k)
        {
          sum += m_tones (symbol_of (m_shape, k), gray (answer.data[static_cast<size_t> (k)], m_shape.tones));
          weight += m_tones.trust (strength, symbol_of (m_shape, k));
        }
      return std::norm (sum); };
    int const check = (kMessageBits + bits_of (m_shape) - 1) / bits_of (m_shape), symbols = symbols_of (m_shape);
    float weight = 0.f;
    for (Block const& block : blocks_of (check, symbols, cuts.together * cuts.times))
      {
        float const power = add (block.first, block.count, at.strength, weight);
        answer.check += likelihood () (at.strength, block.count, power * weight / static_cast<float> (block.count * block.count));
      }
    std::vector<Block> const pieces = blocks_of (0, symbols, m_shape.spans.front ().first);
    for (Block const& piece : pieces)
      {
        float const n = static_cast<float> (piece.count);
        answer.power += (add (piece.first, piece.count, at.strength, weight) / n - 1.f) / n / static_cast<float> (pieces.size ());
      }
  }

  Dialogue const& m_dialogue;
};

std::vector<Sighting> Dialogue::listen (Spectra const& spectra, Slot const& slot, BookSearch const& search, Thoughts& thoughts) const
{
  std::vector<Listener::Answer> answers (m_talks.size ());
#pragma omp parallel num_threads (std::max (1, search.threads))
  {
    Listener listener {*this, slot};
#pragma omp for schedule (dynamic)
    for (int k = 0; k < static_cast<int> (m_talks.size ()); ++k)
      if (!search.stop || !search.stop ()) answers[static_cast<size_t> (k)] = listener.listen (spectra, m_talks[static_cast<size_t> (k)]);
  }

  std::vector<Sighting> result;
  for (size_t k = 0; k < m_talks.size (); ++k)
    {
      Talk const& talk = m_talks[k];
      Listener::Answer& answer = answers[k];
      if (!answer.listened) continue;
      long long const there = search.now - talk.age * static_cast<long long> (m_shape.turn);
      auto const known = thoughts.emplace (talk.call, Thought {});
      Thought& thought = known.first->second;
      bool const first = known.second || thought.slot != search.now;
      if (first)
        {
          thought.slot = search.now;
          thought.before = {there, talk.before};
        }
      if (first || answer.there > .5f) thought.after = {answer.there > .8f ? search.now : there, std::move (answer.guesses)};
      if (!answer.sure) continue;
      // What was heard must also be what the message sounds like, and a message that can be sent.
      std::string const message = answer.word + ' ' + talk.call + (answer.end.empty () ? answer.end : ' ' + answer.end);
      std::vector<int> data;
      if (!say (message, data) || data != answer.data) continue;
      result.push_back ({message, talk.call, answer.hz, answer.start, snr_of (m_shape, answer.power), answer.evidence, answer.inside,
                         answer.evidence, answer.inside, 1, answer.check, 0.f, true});
    }
  return result;
}

}
}
