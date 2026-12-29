#pragma once

#include <QString>

namespace decodium {
namespace tx {

enum class PttConfirmationMode
{
    RigFeedback,
    CommandDispatch,
    AudioActivity
};

inline PttConfirmationMode pttConfirmationMode(const QString& pttMethod,
                                                bool catCanPtt)
{
    Q_UNUSED(catCanPtt)
    const QString method = pttMethod.trimmed().toUpper();
    if (method == QStringLiteral("VOX")) {
        return PttConfirmationMode::AudioActivity;
    }
    if (method == QStringLiteral("DTR") || method == QStringLiteral("RTS")) {
        return PttConfirmationMode::CommandDispatch;
    }
    return PttConfirmationMode::RigFeedback;
}

inline bool legacyReportedTxIsAuthoritative(bool bridgeManagedAudioPath)
{
    return !bridgeManagedAudioPath;
}

// The macOS bridge either plays a whole frame or seeks to the remaining
// FT8 samples. Neither path can borrow time from the next receive period.
struct LegacyFrameWindow
{
    qint64 slotStartMs = 0;
    int periodMs = 0;
    int deadlineMs = 0;
    bool alignedFt8 = false;

    static LegacyFrameWindow forRequest(qint64 nowMs, int period, int maxStart, qint64 payloadMs)
    {
        if (period <= 0 || payloadMs <= 0) return {};
        // The playback timer includes 350 ms, then allow time for CAT OFF.
        constexpr int tailMs = 550;
        auto const room = qMax<qint64>(0, period - payloadMs - tailMs);
        return {nowMs - nowMs % period, period, int(qMin<qint64>(maxStart, room))};
    }

    // The sample stream stays anchored to the nominal slot. A late start
    // skips samples that have already elapsed instead of shifting the frame.
    static LegacyFrameWindow forAlignedFrame(qint64 nowMs, int period, int leadMs, qint64 payloadMs)
    {
        if (period <= 0 || payloadMs <= 0) return {};
        return {nowMs - nowMs % period, period,
                int(qMin<qint64>(period, qMax<qint64>(0, leadMs + payloadMs))), true};
    }

    int elapsedSilence(qint64 nowMs, int leadMs, int preparedMs) const
    {
        int const remaining = qMax(0, leadMs - int(nowMs - slotStartMs));
        return qMax(0, preparedMs - remaining);
    }

    int alignedSkipMs(qint64 nowMs, int leadMs, int preparedMs) const
    {
        const qint64 elapsed = qMax<qint64>(0, nowMs - slotStartMs);
        return elapsedSilence(nowMs, leadMs, preparedMs)
            + int(qMax<qint64>(0, elapsed - leadMs));
    }

    // Both the CAT worker and the audio callback count down to the same
    // absolute instants, even if opening the output device takes time.
    int remainingMs(qint64 nowMs, int tailMs = 0) const
    {
        qint64 const end = slotStartMs + qMin(periodMs, deadlineMs + tailMs);
        if (nowMs < slotStartMs || nowMs >= end) return 0;
        return int(end - nowMs);
    }

    static constexpr int releaseTailMs = 300;
    static constexpr int pttTailMs = 350;

    bool allows(qint64 nowMs) const
    {
        return !periodMs || (nowMs >= slotStartMs && nowMs - slotStartMs < deadlineMs);
    }
};

inline bool shouldRetryLegacyPttOff(bool txRequested, bool transmitting, bool tuning)
{
    // txRequested covers both waiting for PTT and waiting for audio after
    // confirmation. Other TX paths and Tune can also take over during the delay.
    return !txRequested && !transmitting && !tuning;
}

inline int pttFeedbackTimeoutMs()
{
    // Hamlib's Icom CI-V transaction timeout is 1 s.  The bridge must not
    // declare PTT failed before that worker transaction can report its result.
    return 1500;
}

} // namespace tx
} // namespace decodium
