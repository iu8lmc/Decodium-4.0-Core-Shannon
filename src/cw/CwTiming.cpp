#include "CwTiming.h"

#include "CwKeyer.h"

#include <QtGlobal>

namespace decodium::cw {

QVector<KeyEvent> timelineFor(const QString& text, int wpm)
{
    const int speed = qBound(5, wpm, 60);
    QVector<KeyEvent> out;
    qint64 elapsedUnits = 0;
    int elapsedMs = 0;
    int gap = 0;           // punti prima del prossimo "giu'"
    bool first = true;     // niente spazio di lettera prima della prima lettera di una parola
    auto appendAfterUnits = [&](int units, bool down) {
        elapsedUnits += units;
        const int atMs = static_cast<int>((elapsedUnits * 1200 + speed / 2) / speed);
        out.append({static_cast<quint16>(atMs - elapsedMs), down});
        elapsedMs = atMs;
    };
    for (const QChar c : text.toUpper()) {
        if (c == QLatin1Char(' ')) {
            gap = 7;
            first = true;
            continue;
        }
        const QString code = CwKeyer::morseOf(c);
        if (code.isEmpty())
            continue;
        if (!first)
            gap = 3;
        first = false;
        for (qsizetype i = 0; i < code.size(); ++i) {
            const int length = code.at(i) == QLatin1Char('-') ? 3 : 1;
            appendAfterUnits(gap, true);
            appendAfterUnits(length, false);
            gap = 1;       // un punto fra gli elementi
        }
    }
    return out;
}

int totalMs(const QVector<KeyEvent>& events)
{
    int total = 0;
    for (const KeyEvent& e : events)
        total += e.deltaMs;
    return total;
}

QVector<KeyEvent> takeWindow(QVector<KeyEvent>& events, int windowMs)
{
    // Gli eventi vengono sempre a coppie (giu', su): si taglia solo fra due
    // coppie, perche' un pezzo che finisse a tasto giu' lascerebbe la nota
    // accesa se il resto non arrivasse.
    int elapsed = 0;
    int taken = 0;
    while (taken + 1 < events.size()) {
        const int pair = events.at(taken).deltaMs + events.at(taken + 1).deltaMs;
        if (taken > 0 && elapsed + pair > windowMs)
            break;
        elapsed += pair;
        taken += 2;
    }
    const QVector<KeyEvent> head = events.mid(0, taken);
    events.remove(0, taken);
    return head;
}

}  // namespace decodium::cw
