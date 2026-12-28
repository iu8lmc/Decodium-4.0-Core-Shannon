#pragma once

#include "CwProsign.h"

#include <QString>

namespace decodium::cw {

// FT-991/A text memory holds 50 characters, including the end marker.
// Always send at least two characters: Hamlib treats one character as a
// memory-playback request, rather than text (including single typed digits).
inline constexpr int ft991TextLimit = 49;

// CI-V command 0x17 accepts at most 30 characters.  Also pace these chunks
// in CwController: Hamlib's asynchronous FIFO acknowledgement does not mean
// the radio has room for the remainder of a long message yet (issue #109).
inline constexpr int icomTextLimit = 30;

// IC-7100 manual, sections 4-8 and 20-11. CI-V 17 has no literal
// codes for these characters. '^' joins the following letters without
// the normal three-dot letter gap. Keep this syntax out of the UI and
// out of timing calculations: each group represents one Morse character.
inline QLatin1StringView icomJoinedMorse(QChar c)
{
    switch (c.unicode()) {
    case errorProsign.unicode(): return QLatin1StringView("^HH"); // ........
    case '&': return QLatin1StringView("^AS"); // .-...
    case '$': return QLatin1StringView("^SX"); // ...-..-
    case '!': return QLatin1StringView("^KW"); // -.-.--
    case '_': return QLatin1StringView("^UK"); // ..--.-
    case ';': return QLatin1StringView("^KR"); // -.-.-.
    default:  return {};
    }
}

// Return the number of *input* characters to schedule. Hamlib can split
// a 30-byte CI-V submission into 20-byte FIFO reads. Keep every generated
// group inside the first read, and end a join at a space or frame boundary
// so the next ordinary letter cannot become part of the same prosign.
inline int icomMorseChunkLength(QStringView text)
{
    constexpr int fifoLimit = 20;
    int bytes = 0;
    int count = 0;
    for (QChar c : text) {
        const auto joined = icomJoinedMorse(c);
        const int size = joined.isEmpty() ? 1 : int(joined.size());
        if (bytes + size > (joined.isEmpty() ? icomTextLimit : fifoLimit))
            break;
        bytes += size;
        ++count;
        if (!joined.isEmpty() && count < text.size() && !text.at(count).isSpace())
            break;
    }
    return count;
}

inline QString icomMorsePayload(QStringView text)
{
    QString payload;
    payload.reserve(text.size());
    for (QChar c : text) {
        const auto joined = icomJoinedMorse(c);
        if (joined.isEmpty())
            payload += c;
        else
            payload += joined;
    }
    return payload;
}

inline int catMorseTextLimit(const QString& manufacturer, bool isFt991)
{
    if (isFt991)
        return ft991TextLimit;
    if (manufacturer.trimmed().compare(QStringLiteral("Icom"), Qt::CaseInsensitive) == 0)
        return icomTextLimit;
    return 0; // Preserve other backends, including NET rigctl, unchanged.
}

inline QString ft991MorsePayload(QString text)
{
    if (text.endsWith(QLatin1Char('}')))
        text.chop(1);
    if (text.trimmed().isEmpty() || text.size() > ft991TextLimit || text.contains(errorProsign)
        || text.contains(QLatin1Char(';')) || text.contains(QLatin1Char('}')))
        return {};
    return text.toUpper() + QLatin1Char('}');
}

} // namespace decodium::cw
