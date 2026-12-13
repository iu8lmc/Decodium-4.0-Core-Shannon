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

// The macOS bridge sends a whole waveform. Even an immediate click
// cannot borrow time from the next receive period.
struct LegacyFrameWindow
{
    qint64 slotStartMs = 0;
    int periodMs = 0;
    int deadlineMs = 0;

    static LegacyFrameWindow forRequest(qint64 nowMs, int period, int maxStart, qint64 payloadMs)
    {
        if (period <= 0 || payloadMs <= 0) return {};
        // The playback timer includes 350 ms, then allow time for CAT OFF.
        constexpr int tailMs = 550;
        auto const room = qMax<qint64>(0, period - payloadMs - tailMs);
        return {nowMs - nowMs % period, period, int(qMin<qint64>(maxStart, room))};
    }

    int elapsedSilence(qint64 nowMs, int leadMs, int preparedMs) const
    {
        int const remaining = qMax(0, leadMs - int(nowMs - slotStartMs));
        return qMax(0, preparedMs - remaining);
    }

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
