#pragma once

#include <QVector>
#include <QtGlobal>

// Caller holds the audio-buffer mutex. Direct audio inputs bypass
// DecodiumAudioSink, so keep their visual history bounded separately.
inline void trimDirectStreamingHistory(QVector<short>& buffer, int& waterfallPosition,
                                       bool streaming)
{
    constexpr int retainedSamples = 48000;
    if (!streaming || buffer.size() <= retainedSamples * 2)
        return;
    int const removed = static_cast<int>(buffer.size()) - retainedSamples;
    buffer.remove(0, removed);
    waterfallPosition = qMax(0, waterfallPosition - removed);
}
