// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QHash>

namespace decodium::packet {

struct Frame {
    QString source;
    QString destination;
    QStringList path;
    QByteArray information;
    int baud {1200};
    QString modulation;
    bool hasPosition {false};
    double latitude {0};
    double longitude {0};
    QChar symbolTable;
    QChar symbol;
    QString addressee;
    QString message;
};

// The underlying DSP uses process-wide static state. Until it is made
// reentrant, a second decoder is explicitly rejected instead of corrupting
// the first decoder's stream.
class PacketDecoder final {
public:
    enum Mode { Afsk = 1, Fsk = 2, Bpsk = 4 };
    explicit PacketDecoder(int sampleRate, int modes = Afsk, int maximumHz = 4000);
    ~PacketDecoder();
    PacketDecoder(const PacketDecoder&) = delete;
    PacketDecoder& operator=(const PacketDecoder&) = delete;
    bool available() const { return m_available; }
    QList<Frame> feed(const short* samples, int count);
private:
    int m_rate {0};
    bool m_available {false};
    qint64 m_sampleCount {0};
    QHash<QByteArray, qint64> m_recentFrames;
    QVector<int> m_fskBauds;
    QVector<int> m_bpskBauds;
};

} // namespace decodium::packet
