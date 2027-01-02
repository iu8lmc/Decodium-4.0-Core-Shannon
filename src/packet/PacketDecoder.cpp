// SPDX-License-Identifier: GPL-3.0-or-later
#include "PacketDecoder.h"

#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <cstdint>

extern "C" {
void pkt_init(double);
int pkt_add_afsk(double, int, double, double, double, double);
int pkt_afsk_slicer(double);
int pkt_add_fsk(double);
int pkt_add_bank(double, int, int);
int pkt_add_chan(int, double);
float* pkt_input(void);
std::uint8_t* pkt_frames(void);
int pkt_max_in(void);
int pkt_process(int);
}

namespace decodium::packet {
namespace {
QMutex engineMutex;
PacketDecoder* owner = nullptr;

std::uint16_t checksum(const std::uint8_t* bytes, int length)
{
    std::uint16_t value = 0xffff;
    for (int i = 0; i < length; ++i) {
        value ^= bytes[i];
        for (int j = 0; j < 8; ++j)
            value = (value & 1) ? (value >> 1) ^ 0x8408 : value >> 1;
    }
    return value ^ 0xffff;
}

void decodeAprs(Frame& frame)
{
    const QString text = QString::fromLatin1(frame.information);
    if (text.startsWith(QLatin1Char(':')) && text.size() >= 11 && text.at(10) == QLatin1Char(':')) {
        frame.addressee = text.mid(1, 9).trimmed();
        frame.message = text.mid(11);
    }
    if (text.isEmpty()) return;
    const QChar type = text.at(0);
    if (type != QLatin1Char('!') && type != QLatin1Char('=')
        && type != QLatin1Char('/') && type != QLatin1Char('@')) return;
    const int start = (type == QLatin1Char('/') || type == QLatin1Char('@')) ? 8 : 1;
    if (text.size() < start + 19) return;
    // Keep the final symbol separate: it may be any printable APRS symbol.
    static const QRegularExpression coordinates(QStringLiteral(
        "^(\\d{2})(\\d{2}\\.\\d{2})([NS])(.)(\\d{3})(\\d{2}\\.\\d{2})([EW])(.{1})"));
    const auto match = coordinates.match(text.mid(start, 19));
    if (!match.hasMatch()) return;
    const double latMinutes = match.captured(2).toDouble();
    const double lonMinutes = match.captured(6).toDouble();
    const int latDegrees = match.captured(1).toInt();
    const int lonDegrees = match.captured(5).toInt();
    if (latMinutes >= 60 || lonMinutes >= 60 || latDegrees > 90 || lonDegrees > 180
        || (latDegrees == 90 && latMinutes != 0) || (lonDegrees == 180 && lonMinutes != 0)) return;
    frame.latitude = (latDegrees + latMinutes / 60) * (match.captured(3) == QStringLiteral("S") ? -1 : 1);
    frame.longitude = (lonDegrees + lonMinutes / 60) * (match.captured(7) == QStringLiteral("W") ? -1 : 1);
    frame.symbolTable = match.captured(4).at(0);
    frame.symbol = match.captured(8).at(0);
    frame.hasPosition = true;
}

bool decodeFrame(const std::uint8_t* data, int length, Frame& frame)
{
    if (length < 17 || checksum(data, length - 2) != (data[length - 2] | (data[length - 1] << 8)))
        return false;
    QStringList addresses;
    int position = 0;
    bool end = false;
    while (!end && position + 7 <= length - 2 && addresses.size() < 10) {
        QString address;
        for (int i = 0; i < 6; ++i) {
            const auto c = data[position + i];
            if ((c & 1) || (c >> 1) < 32 || (c >> 1) > 126) return false;
            if ((c >> 1) != ' ') address += QChar(c >> 1);
        }
        if (address.isEmpty()) return false;
        const auto flags = data[position + 6];
        const auto ssid = (flags >> 1) & 15;
        if (ssid) address += QStringLiteral("-%1").arg(ssid);
        if (addresses.size() >= 2 && (flags & 0x80)) address += QLatin1Char('*');
        addresses.append(address);
        end = flags & 1;
        position += 7;
    }
    // APRS is carried in AX.25 UI frames with the no-layer-3 PID.
    if (!end || addresses.size() < 2 || position + 2 > length - 2
        || data[position] != 0x03 || data[position + 1] != 0xf0)
        return false;
    frame.destination = addresses.at(0);
    frame.source = addresses.at(1);
    frame.path = addresses.mid(2);
    frame.information = QByteArray(reinterpret_cast<const char*>(data + position + 2),
                                   length - 2 - position - 2);
    decodeAprs(frame);
    return true;
}
} // namespace

PacketDecoder::PacketDecoder(int sampleRate, int modes, int maximumHz) : m_rate(sampleRate)
{
    QMutexLocker lock(&engineMutex);
    if (owner || sampleRate < 8000 || sampleRate > 192000) return;
    pkt_init(sampleRate);
    constexpr double pi = 3.14159265358979323846;
    const double mark = 2 * pi * 1200 / sampleRate;
    const double space = 2 * pi * 2200 / sampleRate;
    if (modes & Afsk) {
        if (pkt_add_afsk(1200, qMax(4, qRound(sampleRate / 1200.0)),
                         std::cos(mark), std::sin(mark), std::cos(space), std::sin(space)) < 0)
            return;
        for (const double gain : {0.5, 0.7, 1.0, 1.4, 2.0, 2.8})
            if (pkt_afsk_slicer(gain) < 0) return;
    }
    if (modes & Fsk) {
        for (const int baud : {9600, 4800, 2400, 1200, 19200}) {
            if (sampleRate < baud * (baud > 9600 ? 4 : 2)) continue;
            if (pkt_add_fsk(baud) < 0) return;
            m_fskBauds.append(baud);
        }
    }
    if (modes & Bpsk) {
        for (const int baud : {1200, 2400, 9600}) {
            const int down = qMax(1, sampleRate / (baud * 8));
            const double rate = double(sampleRate) / down;
            const int symbols = qRound(rate / baud);
            if (symbols < 4) continue;
            const double step = baud / 8.0;
            const double lo = 250 + baud * 0.5;
            const double hi = qMin(double(maximumHz), rate / 2) - baud * 0.5;
            if (lo > hi) continue;
            const int bank = pkt_add_bank(baud, down, symbols);
            if (bank < 0) return;
            double hz = std::ceil(lo / step) * step;
            if (hz > hi) hz = std::round((lo + hi) / 2);
            for (; hz <= hi; hz += step) {
                if (pkt_add_chan(bank, hz) < 0) return;
                m_bpskBauds.append(baud);
            }
        }
    }
    owner = this;
    m_available = true;
}

PacketDecoder::~PacketDecoder()
{
    QMutexLocker lock(&engineMutex);
    if (owner == this) owner = nullptr;
}

QList<Frame> PacketDecoder::feed(const short* samples, int count)
{
    QList<Frame> result;
    if (!samples || count <= 0) return result;
    QMutexLocker lock(&engineMutex);
    if (!m_available || owner != this) return result;
    for (int offset = 0; offset < count;) {
        const int n = std::min({pkt_max_in(), count - offset, std::max(128, m_rate / 10)});
        float* input = pkt_input();
        for (int i = 0; i < n; ++i) input[i] = samples[offset + i] / 32768.0f;
        const int size = pkt_process(n);
        const auto* bytes = pkt_frames();
        m_sampleCount += n;
        for (int at = 0; at + 6 <= size;) {
            const int kind = bytes[at];
            const int length = bytes[at + 4] | (bytes[at + 5] << 8);
            const int start = at + 6 + (kind == 3 ? 8 : 0);
            if (start + length > size) break;
            Frame frame;
            const int number = bytes[at + 2] | (bytes[at + 3] << 8);
            const bool known = kind == 2 || (kind == 0 && number < m_fskBauds.size())
                || (kind == 1 && number < m_bpskBauds.size());
            if (known && decodeFrame(bytes + start, length, frame)) {
                frame.modulation = kind == 2 ? QStringLiteral("AFSK")
                    : kind == 0 ? QStringLiteral("FSK") : QStringLiteral("BPSK");
                frame.baud = kind == 2 ? 1200 : kind == 0 ? m_fskBauds.at(number) : m_bpskBauds.at(number);
                const QByteArray raw(reinterpret_cast<const char*>(bytes + start), length);
                const auto found = m_recentFrames.constFind(raw);
                if (found == m_recentFrames.cend() || m_sampleCount - found.value() > 2 * m_rate) {
                    result.append(frame);
                    if (m_recentFrames.size() >= 128) {
                        auto oldest = m_recentFrames.begin();
                        for (auto it = m_recentFrames.begin(); it != m_recentFrames.end(); ++it)
                            if (it.value() < oldest.value()) oldest = it;
                        m_recentFrames.erase(oldest);
                    }
                    m_recentFrames.insert(raw, m_sampleCount);
                }
            }
            at = start + length;
        }
        offset += n;
    }
    return result;
}
} // namespace decodium::packet
