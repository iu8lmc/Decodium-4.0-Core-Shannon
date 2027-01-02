// -*- Mode: C++ -*-
#ifndef FTX_STATION_LOG_HPP
#define FTX_STATION_LOG_HPP

#include "Detector/FtxStationBook.hpp"
#include "QtWorkerThread.hpp"

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace decodium
{
namespace ftx
{

// WHO IS ON THE AIR, FROM THE LOGS OF DECODES (FT2, FT4, FT8).
//
// StationBook looks for the calls of the stations it knows of. This is where it gets to know
// them: the logs the program already reads to learn the callsigns, which are its own and those
// of WSJT-X and JTDX. The messages that count are the ones that say the locator of a station:
// its CQ, and its first answer to the CQ of somebody else. Of a station it takes the last
// locator, on how many days it was heard, and when the last time was.
//
// What StationBook finds goes to the log like everything else. If it counted, a mistake would
// make itself likelier every time, and the station would never leave the list. So a row counts
// only when its message was read from the signal, and not when it was recognised because it was
// expected: the logs mark those rows, with a7 and up (WSJT-X, Decodium) or with ^ (JTDX). And
// what is counted is the day, not the row: several programs may be listening to the same radio.

// What the logs say so far. One thread at a time.
class StationTally
{
public:
  // Asked between one piece of a log and the next, and the place to take a rest. False: stop.
  using Rest = std::function<bool ()>;

  explicit StationTally (std::size_t most);

  // Reads what was added to the logs since the last time, and from the beginning the ones that
  // are not the same file any more. False if it was stopped: what it had read counts, and the
  // next time it goes on from there. `now`: seconds since 1970-01-01, UTC.
  bool read (QStringList const& logs, std::int64_t now, Rest const& rest);

  // The likeliest first.
  std::vector<BookStation> stations (std::int64_t now) const;

  // A file that is damaged, or from another version, is the same as none.
  bool load (QString const& path);
  bool save (QString const& path) const;

  bool complete () const { return m_complete; }    // it has got to the end of all the logs once
  qint64 bytes_read () const { return m_bytes_read; }

private:
  struct Station
  {
    std::uint32_t grid {0};
    std::int64_t last {0};               // the time, as `now`
    std::vector<std::uint16_t> days;     // since 1970-01-01, in order
  };
  struct Log
  {
    qint64 read {0};                     // up to the end of a row
    QByteArray tail;                     // the bytes before that point: another file has others
  };

  bool read_log (QString const& path, int today, Rest const& rest, QByteArray& piece);
  void add_rows (char const* text, qint64 size, int today);
  void tidy (std::int64_t now);

  std::size_t const m_most;
  std::unordered_map<std::uint64_t, Station> m_stations;   // by callsign
  QHash<QString, Log> m_logs;
  std::int64_t m_read_at {0};            // the clock, the last time
  int m_ahead {0};                       // the first day after that one in the logs; 0: none
  bool m_complete {false};
  qint64 m_bytes_read {0};
};

// The same, kept up to date by a thread of its own while the program runs.
class StationLog
{
public:
  struct Setup
  {
    QString store;                       // where it keeps what it has read
    std::function<QStringList ()> logs;  // asked every time: a new month can be a new file
    std::size_t most;                    // stations
    int every;                           // ms, between two readings and between two notices
    int pause;                           // ms, between one piece of a long log and the next
  };
  static Setup for_this_program ();

  // `changed` gets the stations, the likeliest first, on the thread of this object: when there
  // is a list, and then when it is no longer the same, but never sooner than `every`.
  using Changed = std::function<void (std::vector<BookStation> const& stations)>;

  explicit StationLog (Changed changed, Setup setup = for_this_program ());
  ~StationLog ();
  StationLog (StationLog const&) = delete;
  StationLog& operator= (StationLog const&) = delete;

  // Does nothing if the program was told to leave the logs alone.
  void start ();
  // Waits for the piece it is reading, or for `changed`. To be called while Qt is still there,
  // and not from `changed`.
  void stop ();

  std::vector<BookStation> stations () const;

  // Does the message come from a station of the logs, with the locator that they give it if the
  // message has one? Any of 262 million callsigns fits in a message, and any locator: a mistake
  // of the decoder does not find one of these. `given`: the decoder took the sender for granted,
  // so only the locator can tell. From any thread.
  bool sent_by_known (std::string const& message, bool given) const;

private:
  void run ();
  bool rest (int ms);
  void publish (StationTally const& tally);

  Changed const m_changed;
  Setup const m_setup;

  mutable std::mutex m_mutex;
  std::condition_variable m_wake;
  bool m_stopping {false};
  std::vector<BookStation> m_stations;
  std::vector<std::uint32_t> m_byCall;   // the same, in the order of the callsigns
  std::chrono::steady_clock::time_point m_told;
  decodium::QtWorkerThread m_worker;
};

}
}

#endif
