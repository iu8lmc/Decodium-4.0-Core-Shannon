#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <QString>
#include <QVector>
#include <cmath>
#include <iostream>

#include "Modulator/FtxMessageEncoder.hpp"
#include "Modulator/FtxWaveformGenerator.hpp"
#include "src/bridge/DecodiumBridgeTxWave.h"
#include "src/bridge/DecodiumBridgeTxTimingMath.h"
#include "src/cw/CwProsign.h"

#define q65PeriodSecondsFromModeLabel originalQ65Period
#define q65SubmodeIndexFromModeLabel originalQ65Submode
#define q65SamplesPerSymbolAt48k originalQ65Samples
#define fst4PeriodSecondsForMode originalFst4Period
#define fst4SamplesPerSymbolAt12k originalFst4Samples12k
#define fst4SamplesPerSymbolAt48k originalFst4Samples48k
#define decodiumBridgeFst4SamplesPerSymbol originalFst4Wrapper
#define decodiumBridgeQ65SamplesPerSymbol originalQ65SamplesWrapper
#define decodiumBridgeQ65SubmodeIndex originalQ65SubmodeWrapper
#include "bridge_refactor_fixtures/txwave_timing_before.inc"
#define buildTxWaveformForMessage originalTxWaveformForMessage
#include "bridge_refactor_fixtures/txwave_before.inc"
#undef buildTxWaveformForMessage
#undef q65PeriodSecondsFromModeLabel
#undef q65SubmodeIndexFromModeLabel
#undef q65SamplesPerSymbolAt48k
#undef fst4PeriodSecondsForMode
#undef fst4SamplesPerSymbolAt12k
#undef fst4SamplesPerSymbolAt48k
#undef decodiumBridgeFst4SamplesPerSymbol
#undef decodiumBridgeQ65SamplesPerSymbol
#undef decodiumBridgeQ65SubmodeIndex

static bool cwErrorProsignHasEightDits()
{
    using decodium::txwave::generateCwWaveWpm;
    constexpr int samplesPerDit = 48000 * 12 / (10 * 20); // 20 WPM
    const auto wave = generateCwWaveWpm(QString(decodium::cw::errorProsign), 600, 20);
    const auto letters = generateCwWaveWpm(QStringLiteral("HH"), 600, 20);
    // Ordinary HH retains two more silent units between the two letters.
    if (wave.size() < 15 * samplesPerDit || letters.size() != wave.size() + 2 * samplesPerDit)
        return false;
    for (int unit = 0; unit < 15; ++unit) {
        // Avoid the shaped edges of the keying envelope.
        const int centre = unit * samplesPerDit + samplesPerDit / 2;
        bool keyed = false;
        for (int i = centre; i < centre + samplesPerDit / 4; ++i)
            keyed |= std::abs(wave.at(i)) > 0.5f;
        if (keyed != (unit % 2 == 0))
            return false;
    }
    return true;
}

static bool cwWeatherReportReachesFinalLetter()
{
    using decodium::txwave::generateCwWaveWpm;
    const auto wave = generateCwWaveWpm(
        QStringLiteral("WX SUNNY SUNNY TEMP 17.4 DEG C 17.4 DEG C"), 600, 20);
    constexpr int samplesPerDit = 48000 * 12 / (10 * 20);
    // Ten words including the repeated temperature, plus nine word gaps.
    constexpr int units = 23 + 2 * 47 + 31 + 2 * (67 + 23 + 11) + 9 * 7;
    if (wave.size() < units * samplesPerDit)
        return false;
    // Verify the final C (-.-.) in the audio, well beyond the old 250-unit limit.
    constexpr char finalC[] = "11101011101";
    constexpr int length = sizeof(finalC) - 1;
    for (int unit = 0; unit < length; ++unit) {
        const int centre = (units - length + unit) * samplesPerDit + samplesPerDit / 2;
        bool keyed = false;
        for (int i = centre; i < centre + samplesPerDit / 4; ++i)
            keyed |= std::abs(wave.at(i)) > 0.5f;
        if (keyed != (finalC[unit] == '1'))
            return false;
    }
    return true;
}

int main()
{
    if (!cwErrorProsignHasEightDits()) {
        std::cerr << "CW error prosign must be eight dits with one-unit gaps\n";
        return 1;
    }
    if (!cwWeatherReportReachesFinalLetter()) {
        std::cerr << "CW weather report truncated before the final temperature\n";
        return 1;
    }
    QFile source(QStringLiteral(DECODIUM_SOURCE_DIR "/src/bridge/DecodiumBridgeTxTimingMath.cpp"));
    QFile fixture(QStringLiteral(DECODIUM_SOURCE_DIR "/tests/bridge_refactor_fixtures/txwave_timing_before.inc"));
    if (!source.open(QIODevice::ReadOnly) || !fixture.open(QIODevice::ReadOnly)) return 1;
    const QByteArray original = source.readAll();
    const QByteArray first = "int q65PeriodSecondsFromModeLabel(";
    const auto start = original.indexOf(first);
    QByteArray expectedTiming = fixture.readAll();
    expectedTiming.replace("static int ", "int ");
    if (start < 0 || original.mid(start) != expectedTiming) {
        std::cerr << "Timing helpers changed; update the A/B test deliberately\n";
        return 1;
    }
    for (const QString& label : {QStringLiteral("Q65"), QStringLiteral("Q65-15A"),
                                 QStringLiteral("Q65-30B"), QStringLiteral("Q65-60C"),
                                 QStringLiteral("Q65-120D"), QStringLiteral("Q65-300E"),
                                 QStringLiteral("Q65-99Z"), QStringLiteral("FST4-15"),
                                 QStringLiteral("FST4-30"), QStringLiteral("FST4-60"),
                                 QStringLiteral("FST4W-120"), QStringLiteral("FST4-300"),
                                 QStringLiteral("FST4-900"), QStringLiteral("FST4-1800")}) {
        if (originalQ65Period(label) != q65PeriodSecondsFromModeLabel(label)
            || originalQ65Submode(label) != q65SubmodeIndexFromModeLabel(label)
            || originalQ65Samples(label) != q65SamplesPerSymbolAt48k(label)
            || originalFst4Period(label, 15) != fst4PeriodSecondsForMode(label, 15)
            || originalFst4Samples48k(label, 15) != fst4SamplesPerSymbolAt48k(label, 15)) {
            std::cerr << "Timing mismatch: " << label.toStdString() << '\n';
            return 1;
        }
    }
    struct Case { const char* mode; const char* message; double period; };
    const Case cases[] = {
        {"FT2", "CQ 9H1SR JM75", 15}, {"FT4", "CQ 9H1SR JM75", 15},
        {"FT8", "CQ 9H1SR JM75", 15}, {"JT65", "CQ 9H1SR JM75", 60},
        {"JT4", "CQ 9H1SR JM75", 60}, {"JT9", "CQ 9H1SR JM75", 60},
        {"MSK144", "CQ 9H1SR JM75", 15}, {"WSPR", "9H1SR JM75 37", 120},
        {"FST4-15", "CQ 9H1SR JM75", 15}, {"FST4W-120", "9H1SR JM75 37", 120},
        {"Q65-15A", "CQ 9H1SR JM75", 15}
    };
    for (const auto& c : cases) {
        const QString mode = QString::fromLatin1(c.mode);
        const QString message = QString::fromLatin1(c.message);
        QString oldError, newError;
        const auto before = originalTxWaveformForMessage(mode, message, 1500, c.period, &oldError);
        const auto after = buildTxWaveformForMessage(mode, message, 1500, c.period, &newError);
        if (before.isEmpty() || before != after || oldError != newError) {
            std::cerr << c.mode << " mismatch/empty: " << oldError.toStdString() << " / " << newError.toStdString() << '\n';
            return 1;
        }
        const auto bytes = QByteArray::fromRawData(reinterpret_cast<const char*>(after.constData()),
                                                   static_cast<int>(after.size() * sizeof(float)));
        const auto digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
        std::cout << c.mode << ' ' << after.size() << ' ' << digest.constData() << '\n';
    }
    return 0;
}
