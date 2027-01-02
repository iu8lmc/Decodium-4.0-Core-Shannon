#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

namespace decodium::cat {

enum class FrequencyQuery { None, Yaesu, Kenwood, Icom };

struct SerialDefaults {
    int minimum = 0;
    int maximum = 0;
    int dataBits = 8;
    int stopBits = 1;
    QChar parity = QLatin1Char('N');
    QString handshake;
    FrequencyQuery query = FrequencyQuery::None;

    bool accepts(int rate) const
    {
        return rate > 0 && (!minimum || rate >= minimum) && (!maximum || rate <= maximum);
    }

    int preferredBaud(int lastGood) const
    {
        if (accepts(lastGood))
            return lastGood;
        if (query == FrequencyQuery::Icom && accepts(19200))
            return 19200;
        if (query == FrequencyQuery::Yaesu && accepts(38400))
            return 38400;
        // Match rig_init for drivers without a more specific recommendation.
        return maximum > 0 ? maximum : qMax(minimum, 4800);
    }

    QList<int> rates(int preferred) const
    {
        QList<int> result;
        if (query == FrequencyQuery::None || minimum <= 0 || maximum < minimum)
            return result;
        for (int rate : {preferred, 38400, 19200, 9600, 4800, 57600, 115200, 2400, 1200}) {
            if (accepts(rate) && !result.contains(rate))
                result.append(rate);
        }
        return result;
    }
};

// Read the dial. Never use a broadcast address, a mode change, VFO
// selection, auto-information setup or a PTT transaction to identify a rate.
inline QByteArray frequencyRequest(FrequencyQuery query, int civ)
{
    if (query == FrequencyQuery::Yaesu || query == FrequencyQuery::Kenwood)
        return QByteArrayLiteral("FA;");
    if (query == FrequencyQuery::Icom && civ > 0 && civ < 0xe0)
        return QByteArray("\xfe\xfe", 2) + char(civ) + QByteArray("\xe0\x03\xfd", 3);
    return {};
}

inline bool validFrequencyReply(FrequencyQuery query, int civ, QByteArray const& buffer)
{
    if (query == FrequencyQuery::Icom) {
        if (civ <= 0 || civ >= 0xe0)
            return false;
        // Match the addressed reply in the reverse direction, never the USB
        // echo or a transceive broadcast. Older radios have four BCD bytes.
        const QByteArray header = QByteArray("\xfe\xfe\xe0", 3) + char(civ) + char(3);
        for (auto pos = buffer.indexOf(header); pos >= 0; pos = buffer.indexOf(header, pos + 1)) {
            const auto first = pos + header.size();
            const auto count = buffer.indexOf(char(0xfd), first) - first;
            if (count < 4 || count > 6)
                continue;
            bool valid = true, nonzero = false;
            for (auto i = first; i < first + count; ++i) {
                const auto b = static_cast<unsigned char>(buffer.at(i));
                valid &= b <= 0x99 && (b & 15) <= 9;
                nonzero |= b != 0;
            }
            if (valid && nonzero)
                return true;
        }
        return false;
    }
    if (query != FrequencyQuery::Yaesu && query != FrequencyQuery::Kenwood)
        return false;
    for (auto pos = buffer.indexOf("FA"); pos >= 0; pos = buffer.indexOf("FA", pos + 2)) {
        if (pos && buffer.at(pos - 1) != ';' && buffer.at(pos - 1) != '\r' && buffer.at(pos - 1) != '\n')
            continue;
        const auto first = pos + 2;
        const auto count = buffer.indexOf(';', first) - first;
        if (query == FrequencyQuery::Yaesu ? (count != 8 && count != 9) : count != 11)
            continue;
        bool valid = true, nonzero = false;
        for (auto i = first; i < first + count; ++i) {
            const char c = buffer.at(i);
            valid &= c >= '0' && c <= '9';
            nonzero |= c != '0';
        }
        if (valid && nonzero)
            return true;
    }
    return false;
}

} // namespace decodium::cat
