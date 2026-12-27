#pragma once
#include <QString>

namespace decodium::seq {
constexpr int ft2NormalQuietMs = 400;

// Recheck when the recent-decode penalty can expire. Never bypass the
// live RMS, decode and safe-slot checks in the timer callback.
inline int ft2GatePollMs(bool adaptive, bool rmsQuiet, qint64 gapMs, const QString& call)
{
    if (!adaptive || !rmsQuiet || gapMs < 0 || gapMs > ft2NormalQuietMs)
        return 100;
    int hash = 0;
    for (auto c : call.trimmed())
        hash = (hash * 31 + c.unicode()) & 0xff;
    return ft2NormalQuietMs + 1 - int(gapMs) + hash % 50;
}

inline bool ft2SameTx(const QString& partner, int step, const QString& payload,
                      const QString& currentPartner, int currentStep, const QString& currentPayload)
{
    return partner == currentPartner && step == currentStep && payload == currentPayload;
}

// DT can be negative. The anchor is a slot boundary plus at most 800 ms.
inline qint64 ft2PartnerSlot(qint64 anchor, int period)
{
    return period > 0 ? (anchor + period / 2) / period : -1;
}

inline bool ft2CheckCollision(qint64 anchor, qint64 seen, qint64 now, int sends,
                              int step, int snr, bool adaptive)
{
    if (anchor <= 0 || seen <= 0 || now < seen || now - seen > 60000) return false;
    bool const early = adaptive && (step == 1 || step == 2)
        && snr > 0 && snr != 127 && now - seen <= 7500;
    return sends >= (early ? 1 : 2);
}

inline bool ft2YieldSlot(int step, const QString& myCall, const QString& partner)
{
    return step <= 2 || partner.trimmed().isEmpty()
        || myCall.trimmed().toUpper() < partner.trimmed().toUpper();
}

inline bool ft2CanResume(qint64 armed, qint64 now, bool rescued, int hz)
{
    return armed > 0 && now >= armed && now - armed <= 120000 && !rescued && hz > 0;
}
// A virtual loop with no connected radio does not establish an on-air TX.
inline bool isUnverifiedVirtualAudio(const QString& input, const QString& output, bool catConnected)
{
    return !catConnected && input.contains(QStringLiteral("VB-Audio"), Qt::CaseInsensitive)
        && output.contains(QStringLiteral("VB-Audio"), Qt::CaseInsensitive);
}

}
