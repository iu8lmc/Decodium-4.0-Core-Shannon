#pragma once

#include "DecodeMessageNormalization.h"
#include <QString>

namespace decodium {

// The two ALL.TXT formats can target the same file. Resolve both paths once
// for the whole callback so the choice of format and the write agree.
struct NativeDecodeLogBatch {
    QString mode;
    QString primaryPath;
    QString legacyPath;
    QString primaryText;
    QString legacyText;

    NativeDecodeLogBatch(QString const& decodeMode, QString const& primary, QString const& legacy)
        : mode(decodeMode), primaryPath(primary), legacyPath(legacy) {}

    // From type 7 up the sender, or the whole message, was expected and not read from the
    // signal. The log says so, as the one of WSJT-X does: whoever counts from it which stations
    // are heard (Detector/FtxStationLog.hpp) must not count the ones that were only expected.
    static QString recognisedMark(QString const& aptype)
    {
        QString const type = aptype.trimmed();
        return type.toInt() >= 7 ? QStringLiteral(" a") + type : QString {};
    }

    void append(QString const& utc, double dialMhz, QString const& snr, QString const& dt,
                QString const& audioHz, QString const& message, QString const& aptype = {})
    {
        QString const canonical = decode_message::canonicalDecodeMessage(message);
        bool const sharedFt8 = mode == QStringLiteral("FT8") && primaryPath == legacyPath;
        // Prefer the fixed-width line when FT8 has a single destination.
        // Fall back per row so an empty canonical form cannot lose a message.
        if (!sharedFt8 || canonical.isEmpty()) {
            primaryText += utc
                + QStringLiteral("  %1").arg(dialMhz, 10, 'f', 3)
                + QStringLiteral("  Rx  ")
                + QStringLiteral("%1").arg(mode, -6)
                + QStringLiteral("  %1").arg(snr.trimmed(), 4)
                + QStringLiteral("  %1").arg(dt.trimmed(), 5)
                + QStringLiteral("  %1").arg(audioHz.trimmed(), 5)
                + QStringLiteral("  ")
                + message
                + recognisedMark(aptype)
                + QLatin1Char('\n');
        }
        if (!canonical.isEmpty()) {
            QString& target = sharedFt8 ? primaryText : legacyText;
            target += QStringLiteral("%1 %2  Rx  %3%4%5%6  %7\n")
                .arg(utc)
                .arg(dialMhz, 10, 'f', 3)
                .arg(mode.leftJustified(6, QLatin1Char(' ')))
                .arg(snr.trimmed(), 4)
                .arg(dt.trimmed(), 5)
                .arg(audioHz.trimmed(), 5)
                .arg(canonical + recognisedMark(aptype));
        }
    }
};

} // namespace decodium
