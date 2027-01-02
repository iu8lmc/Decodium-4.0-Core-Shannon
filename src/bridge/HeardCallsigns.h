#pragma once

#include <QHash>
#include <QString>

#include <algorithm>

namespace decodium::decode_validation {

// WHO HAS BEEN HEARD IN THIS SESSION. A message that the CRC lets through by chance has callsigns
// taken at random, never the same one twice: a station heard well, or again in another slot of the
// last ten minutes, is really there, however weak or far away.
class HeardCallsigns
{
public:
    static constexpr int Never = -99;
    static constexpr int Twice = 0;

    // How well it has been heard, in dB: the best row, or Twice. Ask before adding the row of
    // `slot`, which cannot prove itself. Twice is for good: the list is judged again when it is
    // drawn, and a row that was accepted must not go away after ten minutes.
    int level(QString const& call, QString const& slot, qint64 now)
    {
        auto const heard = m_calls.find(call);
        if (heard == m_calls.end()) return Never;
        if (heard->slot != slot && now - heard->time <= kMemoryMs) heard->best = std::max<int>(heard->best, Twice);
        return heard->best;
    }

    void add(QString const& call, int db, QString const& slot, qint64 now)
    {
        if (m_calls.size() >= kMost)
            m_calls.removeIf([now](auto const& heard) { return now - heard->time > kMemoryMs; });
        if (m_calls.size() >= kMost) m_calls.clear();
        Heard& heard = m_calls[call];
        heard.best = std::max(heard.best, db);
        heard.slot = slot;
        heard.time = now;
    }

private:
    static constexpr qint64 kMemoryMs = 10 * 60 * 1000;
    static constexpr qsizetype kMost = 16384;

    struct Heard
    {
        int best {Never};
        QString slot;
        qint64 time {0};
    };
    QHash<QString, Heard> m_calls;
};

} // namespace decodium::decode_validation
