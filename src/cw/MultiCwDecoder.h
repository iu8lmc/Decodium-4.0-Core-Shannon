// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QMap>
#include <QString>
#include <QVector>

namespace decodium::cw {
struct MultiCwChannel {
    int id {0};
    double frequency {0};
    QString text;
    int transmissionStart {0};
};

// The imported engine owns static state and must have a single active user.
class MultiCwDecoder final {
public:
    explicit MultiCwDecoder(int sampleRate);
    ~MultiCwDecoder();
    MultiCwDecoder(const MultiCwDecoder&) = delete;
    MultiCwDecoder& operator=(const MultiCwDecoder&) = delete;
    bool available() const { return m_available; }
    void reset();
    void feed(const short* samples, int count);
    QList<MultiCwChannel> channels() const;
private:
    bool m_available {false};
    QMap<int, MultiCwChannel> m_channels;
};
}
