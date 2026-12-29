// SPDX-License-Identifier: GPL-3.0-or-later
#include "MultiCwDecoder.h"
#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <algorithm>

extern "C" {
int cw_init(double, double);
float* cw_input(void);
int cw_process(int);
int cw_max_channels(void);
float* cw_channels(void);
int* cw_events(void);
int cw_event_count(void);
const char* cw_revision_text(int);
void cw_events_clear(void);
void cw_retune(void);
void cw_set_decode(int);
void cw_set_range(double, double);
}
namespace decodium::cw {
namespace { QMutex mutex; MultiCwDecoder* owner = nullptr; }
MultiCwDecoder::MultiCwDecoder(int sampleRate)
{
    QMutexLocker lock(&mutex);
    if (owner || !cw_init(sampleRate, 4000)) return;
    cw_set_decode(1);
    cw_set_range(250, 4000);
    owner = this;
    m_available = true;
}
MultiCwDecoder::~MultiCwDecoder()
{
    QMutexLocker lock(&mutex);
    if (owner == this) owner = nullptr;
}
void MultiCwDecoder::reset()
{
    QMutexLocker lock(&mutex);
    if (owner != this) return;
    // Drop in-progress transmissions too: a later revision can replay their full text.
    cw_retune();
    cw_events_clear();
    m_channels.clear();
}
void MultiCwDecoder::feed(const short* samples, int count)
{
    if (!samples || count <= 0) return;
    QMutexLocker lock(&mutex);
    if (!m_available || owner != this) return;
    for (int offset = 0; offset < count;) {
        const int n = std::min(128, count - offset);
        auto* input = cw_input();
        for (int i = 0; i < n; ++i) input[i] = samples[offset + i] / 32768.0f;
        if (cw_process(n)) {
            const float* values = cw_channels();
            for (int i = 0; i < cw_max_channels(); ++i) {
                const float* row = values + 8 * i;
                if (row[5] == 0) continue;
                const int id = int(row[0]);
                if (!m_channels.contains(id) && m_channels.size() >= 128)
                    m_channels.erase(m_channels.begin());
                auto& channel = m_channels[id];
                channel.id = id;
                channel.frequency = row[1];
            }
            const int* events = cw_events();
            for (int i = 0; i < cw_event_count(); ++i) {
                const int id = events[2*i], code = events[2*i+1];
                if (!m_channels.contains(id) && m_channels.size() >= 128)
                    m_channels.erase(m_channels.begin());
                auto& channel = m_channels[id]; channel.id = id;
                if (code == 1) {
                    if (!channel.text.isEmpty() && !channel.text.endsWith(QLatin1Char(' '))) channel.text += QLatin1Char(' ');
                    channel.transmissionStart = channel.text.size();
                } else if (code < 0) {
                    const char* revision = cw_revision_text(-code - 1);
                    if (revision) {
                        const QString before = channel.text.left(channel.transmissionStart);
                        QString after = QString::fromLatin1(revision).simplified();
                        channel.text = before + (before.isEmpty() || before.endsWith(QLatin1Char(' ')) ? QString() : QStringLiteral(" ")) + after;
                    }
                } else if (code >= 32 && code <= 126) {
                    if (code != ' ' || (!channel.text.isEmpty() && !channel.text.endsWith(QLatin1Char(' '))))
                        channel.text += QChar(code);
                }
                if (channel.text.size() > 400) {
                    const int excess = channel.text.size() - 400;
                    channel.text.remove(0, excess);
                    channel.transmissionStart = qMax(0, channel.transmissionStart - excess);
                }
            }
            cw_events_clear();
        }
        offset += n;
    }
}
QList<MultiCwChannel> MultiCwDecoder::channels() const
{
    QMutexLocker lock(&mutex);
    QList<MultiCwChannel> result;
    for (const auto& channel : m_channels) if (!channel.text.trimmed().isEmpty()) result.append(channel);
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) { return a.frequency < b.frequency; });
    return result;
}
}
