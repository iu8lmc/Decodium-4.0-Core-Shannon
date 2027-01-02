// -*- Mode: C++ -*-
#include "Detector/FtxStationLog.hpp"

#include "Detector/HashSeedOwnDirs.hpp"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThread>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <numeric>
#include <string_view>
#include <utility>

namespace decodium
{
namespace ftx
{
namespace
{

constexpr int kPiece = 1 << 20;                  // bytes read together
constexpr int kTail = 64;                        // bytes that tell a log from another one
constexpr int kDays = 400;                       // who calls in one season only is there every year
constexpr int kDaysToEpoch = 2440588;            // from the Julian day of 1970-01-01
constexpr std::int64_t kDay = 86400;             // seconds
constexpr qint64 kWorthSaving = 64LL << 20;      // bytes read, in the middle of a long reading
constexpr qint64 kWorthSavingAtEnd = 4LL << 20;
constexpr auto kSaveEvery = std::chrono::hours {1};
constexpr float kOddsChanged = .3f;

QByteArray const& heading ()
{
  static QByteArray const text {"Decodium stations 2\n"};   // another number for another format
  return text;
}

QByteArray checksum (QByteArray const& content)
{
  return QCryptographicHash::hash (content, QCryptographicHash::Sha1);
}

int day_of (std::int64_t time) { return static_cast<int> (time / kDay); }

// How likely a station is to be calling, from the days it was heard on and from the time since
// the last one. One pair of weights has to do for the stations of the last hours and for all the
// others. Chosen on the logs of one receiver from May to October, it told who was heard in the
// hours from then to December much better than with the date of the last day in place of the time.
// The thresholds of StationBook were measured with these weights.
float likelihood (std::size_t days, std::int64_t age)
{
  float const since = static_cast<float> (std::max<std::int64_t> (age, 0)) / kDay;
  return .64f * std::log (static_cast<float> (days)) - .47f * std::log (since + .05f);
}

bool is_digit (char c) { return c >= '0' && c <= '9'; }
bool is_letter (char c) { return c >= 'A' && c <= 'Z'; }

// What fits in 28 bits as it is: one or two characters, a digit, up to three letters.
bool is_standard_call (std::string_view call)
{
  if (call.size () < 3 || call[0] == 'Q') return false;
  if (!is_letter (call[0]) && !(is_digit (call[0]) && is_letter (call[1]))) return false;
  if (!is_letter (call[1]) && !is_digit (call[1])) return false;
  std::size_t const area = is_digit (call[2]) ? 2 : 1;
  if (!is_digit (call[area]) || call.size () < area + 2 || call.size () > area + 4) return false;
  return std::all_of (call.begin () + area + 1, call.end (), is_letter);
}

bool is_locator (std::string_view text)
{
  return text.size () == 4 && text[0] >= 'A' && text[0] <= 'R' && text[1] >= 'A' && text[1] <= 'R'
         && is_digit (text[2]) && is_digit (text[3]) && text != "RR73";
}

// The station that is being called: "K1ABC", "K1ABC/P", "<PJ4/K1ABC>".
bool is_called (std::string_view word)
{
  if (word.size () > 2 && word.front () == '<' && word.back () == '>') return true;
  if (word.size () > 2 && (word.substr (word.size () - 2) == "/P" || word.substr (word.size () - 2) == "/R")) word.remove_suffix (2);
  return is_standard_call (word);
}

// "CQ DX", "CQ POTA", "CQ 145".
bool goes_with_cq (std::string_view word)
{
  return (word.size () <= 4 && std::all_of (word.begin (), word.end (), is_letter))
         || (word.size () == 3 && std::all_of (word.begin (), word.end (), is_digit));
}

// Which word is the station that sends "CQ CALL", "CQ DX CALL" or "OTHER CALL", if the message
// has its whole callsign: together with a long callsign only a short code of the other one fits.
// 0 if none is.
std::size_t sender_at (std::string_view const* words, std::size_t count)
{
  if (count < 2) return 0;
  bool const cq = words[0] == "CQ";
  if (!cq && !is_called (words[0])) return 0;
  std::size_t const at = cq && !is_standard_call (words[1]) && goes_with_cq (words[1]) ? 2 : 1;
  return at < count && is_standard_call (words[at]) ? at : 0;
}

// What the logs write after a message that was read from its signal: a doubtful one, one with
// some bits taken for granted, one found later than the others. Any other mark says that the
// message was expected, or something that is not known here.
bool was_read (std::string_view mark)
{
  return mark == "?" || mark == "*" || mark == "|"
         || (mark.size () == 2 && mark[0] == 'a' && mark[1] >= '0' && mark[1] <= '6');
}

template <typename Number>
Number pack (std::string_view text)
{
  Number value = 0;
  for (char const c : text) value = static_cast<Number> (value << 8 | static_cast<unsigned char> (c));
  return value;
}

template <typename Number>
std::string unpack (Number value)
{
  std::string text;
  for (; value; value = static_cast<Number> (value >> 8)) text += static_cast<char> (value & 0xff);
  std::reverse (text.begin (), text.end ());
  return text;
}

bool read_number (std::string_view digits, int& value)
{
  value = 0;
  for (char const c : digits)
    {
      if (!is_digit (c)) return false;
      value = 10 * value + (c - '0');
    }
  return !digits.empty ();
}

struct Call
{
  int day;
  std::int64_t time;
  std::uint64_t call;
  std::uint32_t grid;
};

// A row is "YYMMDD_HHMMSS 14.074 Rx FT8 -4 0.2 1234 MESSAGE" for WSJT-X and Decodium, and
// "YYYYMMDD_HHMMSS -4 0.2 1234 ~ MESSAGE" for JTDX, with any number of spaces.
bool read_call (char const* at, char const* end, Call& result)
{
  std::array<std::string_view, 16> words;
  std::size_t count = 0;
  while (true)
    {
      while (at < end && (*at == ' ' || *at == '\r' || *at == '\t')) ++at;
      char const* const from = at;
      while (at < end && *at != ' ' && *at != '\r' && *at != '\t') ++at;
      if (at == from) break;
      if (count == words.size ()) return false;
      words[count++] = {from, static_cast<std::size_t> (at - from)};
    }

  std::size_t first;
  std::string_view const stamp = words[0];
  if (count > 7 && stamp.size () == 13 && words[2] == "Rx"
      && (words[3].substr (0, 3) == "FT8" || words[3] == "FT4" || words[3] == "FT2")) first = 7;
  else if (count > 5 && stamp.size () == 15 && (words[4] == "~" || words[4] == ":" || words[4] == ";")) first = 5;
  else return false;

  std::size_t const sender = sender_at (words.data () + first, count - first);
  std::size_t const call = first + sender;
  if (!sender || call + 1 >= count || !is_locator (words[call + 1])) return false;
  if (!std::all_of (words.begin () + call + 2, words.begin () + count, was_read)) return false;

  std::size_t const date = stamp.size () - 7;    // digits
  int year, month, day, hour, minute, second;
  if (stamp[date] != '_' || !read_number (stamp.substr (0, date - 4), year)
      || !read_number (stamp.substr (date - 4, 2), month) || !read_number (stamp.substr (date - 2, 2), day)
      || !read_number (stamp.substr (date + 1, 2), hour) || !read_number (stamp.substr (date + 3, 2), minute)
      || !read_number (stamp.substr (date + 5, 2), second)) return false;
  QDate const when {date == 6 ? 2000 + year : year, month, day};
  if (!when.isValid ()) return false;
  result.day = static_cast<int> (when.toJulianDay () - kDaysToEpoch);
  result.time = kDay * result.day + 3600 * hour + 60 * minute + second;
  result.call = pack<std::uint64_t> (words[call]);
  result.grid = pack<std::uint32_t> (words[call + 1]);
  return true;
}

// The logs of decodes this program already knows of: see local_hash_seed_paths () in
// FT8DecodeWorker.cpp and hashResolveLogCandidatePaths () in LegacyHashResolve.cpp.
QStringList known_logs ()
{
  QStringList places;
  for (QString const& own : decodium::hash_seed::own_data_dirs ())
    places << own << own + QStringLiteral ("/embedded-ft2");
  QString const data = QStandardPaths::writableLocation (QStandardPaths::GenericDataLocation);
  if (!data.isEmpty ())
    for (char const* folder : {"Decodium", "IU8LMC/Decodium", "IU8LMC/Decodium/embedded-ft2", "IU8LMC/ft2", "ft2", "WSJT-X", "JTDX"})
      places << data + QLatin1Char ('/') + QLatin1String (folder);
  for (char const* name : {"DECODIUM_HASH_SEED_PATHS", "DECODIUM_EXTERNAL_LOG_DIRS"})
    for (QString const& entry : qEnvironmentVariable (name).split (QDir::listSeparator (), Qt::SkipEmptyParts))
      {
        QString const place = entry.trimmed ();
        places << place << place + QStringLiteral ("/WSJT-X") << place + QStringLiteral ("/JTDX");
      }

  // Whole, or one for each month or year.
  QStringList const names {QStringLiteral ("ALL.TXT"), QStringLiteral ("*_ALL.TXT"), QStringLiteral ("*-ALL.TXT")};
  QStringList logs;
  for (QString const& place : places)
    {
      QFileInfo const info {place};
      QFileInfoList const files = info.isDir () ? QDir {place}.entryInfoList (names, QDir::Files) : QFileInfoList {info};
      for (QFileInfo const& file : files)
        {
          QString const path = file.canonicalFilePath ();   // empty if there is no such file
          if (!path.isEmpty () && !logs.contains (path)) logs << path;
        }
    }
  return logs;
}

// Worth telling: somebody new or gone, another locator, or a chance that is clearly not the same.
bool differ (std::vector<BookStation> const& before, std::vector<BookStation> const& after)
{
  if (before.size () != after.size ()) return true;
  std::unordered_map<std::string_view, BookStation const*> known;
  known.reserve (before.size ());
  for (BookStation const& station : before) known.emplace (station.call, &station);
  return std::any_of (after.begin (), after.end (), [&known] (BookStation const& station) {
    auto const same = known.find (station.call);
    return same == known.end () || same->second->grid != station.grid
           || std::fabs (same->second->odds - station.odds) > kOddsChanged;
  });
}

}

StationTally::StationTally (std::size_t most)
  : m_most {most}
{
}

bool StationTally::read (QStringList const& logs, std::int64_t now, Rest const& rest)
{
  // If it is earlier than the last time, or if rows that were in the future no longer are, the
  // clock was wrong, and what did not count has to be read again. What did count, counts once.
  if (day_of (now) < day_of (m_read_at) - 1 || (m_ahead && m_ahead <= day_of (now) + 1))
    {
      m_logs.clear ();
      m_ahead = 0;
    }
  m_read_at = now;
  QByteArray piece (kPiece, Qt::Uninitialized);
  for (QString const& path : logs)
    if (!read_log (path, day_of (now), rest, piece)) return false;
  tidy (now);
  m_complete = true;
  return true;
}

bool StationTally::read_log (QString const& path, int today, Rest const& rest, QByteArray& piece)
{
  // Years of old months may be lying there.
  if (day_of (QFileInfo {path}.lastModified ().toSecsSinceEpoch ()) < today - kDays) return true;
  for (bool first = true;; first = false)
    {
      // Closed again before every rest: while a log is open here, on Windows the program that
      // writes it can neither rename it nor delete it.
      QFile file {path};
      if (!file.open (QIODevice::ReadOnly | QIODevice::Unbuffered)) return true;
      Log& log = m_logs[path];
      bool const same = file.size () >= log.read && file.seek (log.read - log.tail.size ())
          && file.read (log.tail.size ()) == log.tail;
      if (!same)
        {
          // Rotated, cut short, replaced. The days already counted stay, and count once.
          log = {};
          if (!first || !file.seek (0)) return true;
        }
      auto const got = static_cast<qsizetype> (file.read (piece.data (), kPiece));
      if (got <= 0) return true;
      qsizetype used = QByteArrayView {piece.constData (), got}.lastIndexOf ('\n') + 1;
      if (!used)
        {
          if (got < kPiece) return true;     // half a row: the rest of it is still to come
          used = got;                        // not a log at all
        }
      add_rows (piece.constData (), used, today);
      log.read += used;
      qsizetype const tail = std::min<qsizetype> (used, kTail);
      log.tail = (log.tail + QByteArray {piece.constData () + used - tail, tail}).right (kTail);
      m_bytes_read += used;
      if (got < kPiece) return true;
      file.close ();
      if (!rest ()) return false;
    }
}

void StationTally::add_rows (char const* text, qint64 size, int today)
{
  char const* const end = text + size;
  while (text < end)
    {
      void const* const newline = std::memchr (text, '\n', static_cast<std::size_t> (end - text));
      char const* const row_end = newline ? static_cast<char const*> (newline) : end;
      Call call;
      bool const heard = read_call (text, row_end, call) && call.day >= today - kDays;
      // The clock of the program that wrote the row may be a little ahead of this one, or years.
      if (heard && call.day > today + 1) m_ahead = m_ahead ? std::min (m_ahead, call.day) : call.day;
      else if (heard)
        {
          Station& station = m_stations[call.call];
          if (call.time >= station.last)
            {
              station.last = call.time;
              station.grid = call.grid;
            }
          auto const day = static_cast<std::uint16_t> (call.day);
          auto const place = std::lower_bound (station.days.begin (), station.days.end (), day);
          if (place == station.days.end () || *place != day) station.days.insert (place, day);
        }
      text = row_end + 1;
    }
}

// Forgets the days of too long ago, and the least likely stations when they are too many.
void StationTally::tidy (std::int64_t now)
{
  int const today = day_of (now);
  std::vector<std::pair<float, std::uint64_t>> likely;
  for (auto entry = m_stations.begin (); entry != m_stations.end ();)
    {
      auto& days = entry->second.days;
      days.erase (days.begin (), std::find_if (days.begin (), days.end (), [today] (int day) { return day >= today - kDays; }));
      if (days.empty ())
        {
          entry = m_stations.erase (entry);
          continue;
        }
      likely.emplace_back (likelihood (days.size (), now - entry->second.last), entry->first);
      ++entry;
    }
  if (likely.size () <= m_most) return;
  auto const least = likely.begin () + static_cast<std::ptrdiff_t> (m_most);
  std::nth_element (likely.begin (), least, likely.end (), std::greater<> {});
  std::for_each (least, likely.end (), [this] (auto const& station) { m_stations.erase (station.second); });
}

std::vector<BookStation> StationTally::stations (std::int64_t now) const
{
  std::vector<BookStation> result;
  result.reserve (m_stations.size ());
  double sum = 0.;
  for (auto const& entry : m_stations)
    {
      float const odds = likelihood (entry.second.days.size (), now - entry.second.last);
      sum += std::exp (static_cast<double> (odds));
      result.push_back ({unpack (entry.first), unpack (entry.second.grid), odds});
    }
  // Compared with an average station: the mean of the likelihoods, and not of their logs, is 1.
  auto const average = static_cast<float> (std::log (sum / static_cast<double> (std::max<std::size_t> (result.size (), 1))));
  for (BookStation& station : result) station.odds -= average;
  std::sort (result.begin (), result.end (), [] (BookStation const& a, BookStation const& b) {
    return a.odds != b.odds ? a.odds > b.odds : a.call < b.call;
  });
  return result;
}

bool StationTally::save (QString const& path) const
{
  if (path.isEmpty ()) return false;
  QByteArray content;
  QDataStream out {&content, QIODevice::WriteOnly};
  out.setVersion (QDataStream::Qt_6_0);
  out << m_complete << static_cast<qint64> (m_read_at) << static_cast<qint32> (m_ahead) << static_cast<quint32> (m_logs.size ());
  for (auto log = m_logs.cbegin (); log != m_logs.cend (); ++log) out << log.key () << log->read << log->tail;
  out << static_cast<quint32> (m_stations.size ());
  for (auto const& entry : m_stations)
    {
      Station const& station = entry.second;
      out << static_cast<quint64> (entry.first) << static_cast<quint32> (station.grid)
          << static_cast<qint64> (station.last) << static_cast<quint32> (station.days.size ());
      for (std::uint16_t const day : station.days) out << static_cast<quint16> (day);
    }
  content.prepend (heading () + checksum (content));

  QDir {}.mkpath (QFileInfo {path}.absolutePath ());
  QSaveFile file {path};
  return file.open (QIODevice::WriteOnly) && file.write (content) == content.size () && file.commit ();
}

bool StationTally::load (QString const& path)
{
  m_logs.clear ();
  m_stations.clear ();
  m_read_at = 0;
  m_ahead = 0;
  m_complete = false;
  QFile file {path};
  if (path.isEmpty () || !file.open (QIODevice::ReadOnly) || file.read (heading ().size ()) != heading ()) return false;
  QByteArray const check = file.read (checksum ({}).size ());
  QByteArray const content = file.readAll ();
  if (check != checksum (content)) return false;

  QDataStream in {content};
  in.setVersion (QDataStream::Qt_6_0);
  qint64 read_at = 0;
  qint32 ahead = 0;
  quint32 count = 0;
  in >> m_complete >> read_at >> ahead >> count;
  for (; count && in.status () == QDataStream::Ok; --count)
    {
      QString name;
      Log log;
      in >> name >> log.read >> log.tail;
      m_logs.insert (name, log);
    }
  in >> count;
  for (; count && in.status () == QDataStream::Ok; --count)
    {
      quint64 call = 0;
      quint32 grid = 0, days = 0;
      qint64 last = 0;
      in >> call >> grid >> last >> days;
      Station station {grid, last, {}};
      for (; days && in.status () == QDataStream::Ok; --days)
        {
          quint16 day = 0;
          in >> day;
          station.days.push_back (day);
        }
      if (!station.days.empty ()) m_stations.emplace (call, std::move (station));
    }
  if (in.status () == QDataStream::Ok && in.atEnd ())
    {
      m_read_at = read_at;
      m_ahead = ahead;
      return true;
    }
  m_logs.clear ();
  m_stations.clear ();
  m_complete = false;
  return false;
}

StationLog::Setup StationLog::for_this_program ()
{
  QString const data = QStandardPaths::writableLocation (QStandardPaths::AppLocalDataLocation);
  return {data.isEmpty () ? QString {} : data + QStringLiteral ("/ftx_stations.dat"), known_logs, 30000, 300000, 15};
}

StationLog::StationLog (Changed changed, Setup setup)
  : m_changed {std::move (changed)}
  , m_setup {std::move (setup)}
{
}

StationLog::~StationLog ()
{
  stop ();
}

void StationLog::start ()
{
  if (qEnvironmentVariableIntValue ("DECODIUM_DISABLE_FT8_HASH_LOG_REFRESH") > 0) return;
  std::lock_guard<std::mutex> lock {m_mutex};
  if (m_worker.joinable ()) return;
  m_stopping = false;
  m_worker = decodium::QtWorkerThread {[this] { run (); }};
}

void StationLog::stop ()
{
  decodium::QtWorkerThread worker;
  {
    std::lock_guard<std::mutex> lock {m_mutex};
    m_stopping = true;
    worker = std::move (m_worker);
  }
  m_wake.notify_all ();
  if (worker.joinable ()) worker.join ();
}

std::vector<BookStation> StationLog::stations () const
{
  std::lock_guard<std::mutex> lock {m_mutex};
  return m_stations;
}

bool StationLog::sent_by_known (std::string const& message, bool given) const
{
  std::array<std::string_view, 8> words;
  std::size_t count = 0;
  for (std::size_t at = 0; count < words.size (); ++count)
    {
      at = message.find_first_not_of (' ', at);
      if (at == std::string::npos) break;
      std::size_t const end = std::min (message.find (' ', at), message.size ());
      words[count] = std::string_view {message}.substr (at, end - at);
      at = end;
    }
  std::size_t const sender = sender_at (words.data (), count);
  if (!sender) return false;
  std::size_t place = sender + 1;
  if (place < count && words[place] == "R") ++place;   // in a contest
  bool const located = place < count && is_locator (words[place]);
  if (!located && given) return false;

  std::lock_guard<std::mutex> lock {m_mutex};
  auto const known = std::lower_bound (m_byCall.begin (), m_byCall.end (), words[sender],
                                       [this] (std::uint32_t i, std::string_view call) { return m_stations[i].call < call; });
  return known != m_byCall.end () && m_stations[*known].call == words[sender]
         && (!located || m_stations[*known].grid == words[place]);
}

// False when it is time to stop.
bool StationLog::rest (int ms)
{
  std::unique_lock<std::mutex> lock {m_mutex};
  return !m_wake.wait_for (lock, std::chrono::milliseconds {ms}, [this] { return m_stopping; });
}

void StationLog::publish (StationTally const& tally)
{
  std::vector<BookStation> stations = tally.stations (QDateTime::currentSecsSinceEpoch ());
  std::vector<std::uint32_t> byCall (stations.size ());
  std::iota (byCall.begin (), byCall.end (), 0u);
  std::sort (byCall.begin (), byCall.end (), [&] (std::uint32_t a, std::uint32_t b) { return stations[a].call < stations[b].call; });
  {
    std::lock_guard<std::mutex> lock {m_mutex};
    auto const now = std::chrono::steady_clock::now ();
    if (!m_stations.empty () && now - m_told < std::chrono::milliseconds {m_setup.every}) return;
    if (!differ (m_stations, stations)) return;
    m_told = now;
    m_stations = stations;
    m_byCall = std::move (byCall);
  }
  if (m_changed) m_changed (stations);
}

void StationLog::run ()
{
  QThread* const thread = QThread::currentThread ();
  thread->setObjectName (QStringLiteral ("FtxStationLog"));
  thread->setPriority (QThread::LowPriority);

  // Nothing is lost by not saving: what the file does not know is read again from the logs.
  StationTally tally {m_setup.most};
  if (tally.load (m_setup.store) && tally.complete ()) publish (tally);
  qint64 saved = 0;
  auto when = std::chrono::steady_clock::now ();
  auto const save = [&] {
    tally.save (m_setup.store);
    saved = tally.bytes_read ();
    when = std::chrono::steady_clock::now ();
  };
  do
    {
      bool const done = tally.read (m_setup.logs (), QDateTime::currentSecsSinceEpoch (), [&] {
        if (tally.bytes_read () - saved >= kWorthSaving) save ();
        return rest (m_setup.pause);
      });
      if (!done) return;
      publish (tally);
      qint64 const fresh = tally.bytes_read () - saved;
      if (fresh >= kWorthSavingAtEnd || (fresh > 0 && std::chrono::steady_clock::now () - when >= kSaveEvery)) save ();
    }
  while (rest (m_setup.every));
}

}
}
