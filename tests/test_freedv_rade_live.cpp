#include "src/freedv/FreeDvRadeController.h"

#include "rade_api.h"
#include "rade_speech.h"

#include <QTest>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace {

std::vector<short> makeSyntheticRadeSignal(bool v2)
{
    rade_initialize();
    char model[] = "";
    struct rade* modem = rade_open(model, RADE_VERBOSE_0 | (v2 ? RADE_MODE_V2 : 0));
    rade_speech_enc* encoder = rade_speech_enc_open();
    if (!modem || !encoder) {
        if (encoder) rade_speech_enc_close(encoder);
        if (modem) rade_close(modem);
        rade_finalize();
        return {};
    }

    const int featureCount = rade_n_features_in_out(modem);
    const int txCount = rade_n_tx_out(modem);
    const int eooCount = rade_n_tx_eoo_out(modem);
    if (featureCount <= 0 || featureCount % RADE_SPEECH_NB_FEATURES != 0
            || txCount <= 0 || eooCount <= 0) {
        rade_speech_enc_close(encoder);
        rade_close(modem);
        rade_finalize();
        return {};
    }

    std::vector<float> pendingFeatures;
    pendingFeatures.reserve(static_cast<std::size_t>(featureCount));
    std::vector<RADE_COMP> output(static_cast<std::size_t>(std::max(txCount, eooCount)));
    std::vector<short> modemPcm;
    modemPcm.reserve(8000 * 8);
    constexpr double pi = 3.14159265358979323846;
    constexpr int frames = 800; // Eight seconds of deterministic speech-like audio.
    for (int frameIndex = 0; frameIndex < frames; ++frameIndex) {
        std::array<int16_t, RADE_SPEECH_FRAME_SAMPLES> speech{};
        const double envelope = 0.62 + 0.18 * std::sin(2.0 * pi * frameIndex / 75.0);
        for (int i = 0; i < RADE_SPEECH_FRAME_SAMPLES; ++i) {
            const double t = (frameIndex * RADE_SPEECH_FRAME_SAMPLES + i) / 16000.0;
            const double value = envelope * (0.55 * std::sin(2.0 * pi * 190.0 * t)
                                             + 0.23 * std::sin(2.0 * pi * 510.0 * t)
                                             + 0.12 * std::sin(2.0 * pi * 1120.0 * t));
            speech[static_cast<std::size_t>(i)] = static_cast<int16_t>(
                std::lround(std::clamp(value, -0.95, 0.95) * 22000.0));
        }
        std::array<float, RADE_SPEECH_NB_FEATURES> features{};
        rade_speech_enc_frame(encoder, speech.data(), features.data());
        pendingFeatures.insert(pendingFeatures.end(), features.begin(), features.end());
        if (pendingFeatures.size() >= static_cast<std::size_t>(featureCount)) {
            const int written = rade_tx(modem, output.data(), pendingFeatures.data());
            for (int i = 0; i < written; ++i)
                modemPcm.push_back(static_cast<short>(std::lround(std::clamp(
                    static_cast<double>(output[static_cast<std::size_t>(i)].real) * RADE_INT16_SCALE,
                    -32768.0, 32767.0))));
            pendingFeatures.clear();
        }
    }
    if (!pendingFeatures.empty()) {
        pendingFeatures.resize(static_cast<std::size_t>(featureCount), 0.0f);
        const int written = rade_tx(modem, output.data(), pendingFeatures.data());
        for (int i = 0; i < written; ++i)
            modemPcm.push_back(static_cast<short>(std::lround(std::clamp(
                static_cast<double>(output[static_cast<std::size_t>(i)].real) * RADE_INT16_SCALE,
                -32768.0, 32767.0))));
    }
    const int eooWritten = rade_tx_eoo(modem, output.data());
    for (int i = 0; i < eooWritten; ++i)
        modemPcm.push_back(static_cast<short>(std::lround(std::clamp(
            static_cast<double>(output[static_cast<std::size_t>(i)].real) * RADE_INT16_SCALE,
            -32768.0, 32767.0))));

    rade_speech_enc_close(encoder);
    rade_close(modem);
    rade_finalize();
    return modemPcm;
}

QVector<short> upsample8kTo12k(const std::vector<short>& input)
{
    QVector<short> output;
    output.reserve(static_cast<qsizetype>((input.size() * 3 + 1) / 2));
    const qsizetype count = static_cast<qsizetype>((input.size() * 3 + 1) / 2);
    for (qsizetype i = 0; i < count; ++i) {
        const double sourcePosition = static_cast<double>(i) * 2.0 / 3.0;
        const qsizetype left = std::min<qsizetype>(static_cast<qsizetype>(sourcePosition),
                                                    static_cast<qsizetype>(input.size() - 1));
        const qsizetype right = std::min(left + 1, static_cast<qsizetype>(input.size() - 1));
        const double fraction = sourcePosition - static_cast<double>(left);
        const double sample = input[static_cast<std::size_t>(left)] * (1.0 - fraction)
                            + input[static_cast<std::size_t>(right)] * fraction;
        output.append(static_cast<short>(std::lround(sample)));
    }
    return output;
}

} // namespace

class TestFreeDvRadeLive final : public QObject {
    Q_OBJECT
private slots:
    void defaultModeAndSelection()
    {
        decodium::freedv::FreeDvRadeController controller;
        QCOMPARE(controller.mode(), QStringLiteral("V2"));
        controller.setMode(QStringLiteral("V1"));
        QCOMPARE(controller.mode(), QStringLiteral("V1"));
        controller.setMode(QStringLiteral("V2"));
        QCOMPARE(controller.mode(), QStringLiteral("V2"));
    }
    void v1LiveReceiveLoopback() { verifyLiveReceive(false); }
    void v2LiveReceiveLoopback() { verifyLiveReceive(true); }

private:
    void verifyLiveReceive(bool v2)
    {
        const std::vector<short> modemPcm = makeSyntheticRadeSignal(v2);
        QVERIFY2(!modemPcm.empty(), "could not generate a synthetic RADE modem waveform");
        const QVector<short> radioRatePcm = upsample8kTo12k(modemPcm);
        QVERIFY(!radioRatePcm.isEmpty());

        decodium::freedv::FreeDvRadeController controller;
        controller.setAudioMonitoring(false);
        controller.setMode(v2 ? QStringLiteral("V2") : QStringLiteral("V1"));
        QVERIFY(controller.available());
        QVERIFY(controller.startReceive());

        // Feed the controller exactly as the live bridge does: mono 12 kHz
        // chunks, queued into its worker and resampled to the modem's 8 kHz.
        constexpr qsizetype chunkSamples = 600;
        bool sawSpeech = false;
        for (qsizetype offset = 0; offset < radioRatePcm.size(); offset += chunkSamples) {
            const qsizetype count = std::min(chunkSamples, radioRatePcm.size() - offset);
            controller.feedReceivedAudio(radioRatePcm.mid(offset, count));
            QTest::qWait(18); // 50 ms audio per 18 ms, keeping the worker queue bounded.
            if (controller.decodedSpeechFrames() > 0) {
                sawSpeech = true;
                break;
            }
        }
        if (!sawSpeech)
            QTRY_VERIFY_WITH_TIMEOUT(controller.decodedSpeechFrames() > 0, 12000);
        QVERIFY(controller.synced());
        QVERIFY(controller.decodedSpeechFrames() > 0);
        controller.stopReceive();
    }
};

QTEST_GUILESS_MAIN(TestFreeDvRadeLive)
#include "test_freedv_rade_live.moc"
