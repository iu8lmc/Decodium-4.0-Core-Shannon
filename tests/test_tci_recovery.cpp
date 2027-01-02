#include <QtCore>
#include <QtNetwork>
#include <QtTest>
#include <QtWebSockets/QWebSocket>
#include <QtWebSockets/QWebSocketServer>
#include <boost/log/trivial.hpp>

// Exercise the real transport directly without creating a radio or bridge.
#define private public
#define protected public
#include "Transceiver/TCITransceiver.hpp"
#undef protected
#undef private
#include "src/core/commons.h"
#include "Detector/Fil4Filter.hpp"
#include "Detector/LegacyAudioTail.hpp"
#include <iostream>
#include <limits>

// The transport owns deinterleaving and block assembly. Sample every fourth
// frame in place of the FIR so any lost or repeated sample is observable.
int itone[250] = {};
int icw[250] = {};
dec_data_t dec_data = {};
decodium::legacy::LegacyAudioTail decodium::legacy::mainAudioTail {dec_data};
extern "C" void fil4_(short* input, int* frames, short* output, int* samples, short*)
{
    if (*frames != 4 * *samples) qFatal("Incorrect TCI decimation ratio");
    for (int i = 0; i < *samples; ++i) output[i] = input[4 * i];
}
float gran() { return 0.0f; }

static bool strongRxAudio(TCITransceiver& rig)
{
    // Preserve the existing in-range truncation, including the negative rail.
    constexpr float invalid = std::numeric_limits<float>::quiet_NaN();
    float stereo[] = {2.f, 0.f, -2.f, 0.f, 0.5f, 0.f, -0.5f, 0.f,
                      1.f, 0.f, -1.f, 0.f, invalid, 0.f};
    QVector<short> pcm(7);
    rig.store(stereo, pcm.size(), pcm.data());
    if (pcm != QVector<short>{32767, -32768, 16383, -16383, 32767, -32767, 0})
        return false;

    // A valid near-full-scale input can overshoot in the 49-tap FIR.
    // Check the real decimator, independently of the transport stub above.
    for (short level : {32000, -32000}) {
        QVector<short> input(64, level), output(16);
        int samples = 0;
        fil4_cpp(input.constData(), input.size(), output.data(), samples);
        if (samples != 16 || output.last() != (level > 0 ? 32767 : -32768))
            return false;
    }
    return true;
}

static bool continuousFt8Audio(TCITransceiver& rig)
{
    constexpr int framesPerSlot = 15 * 48000;
    constexpr int totalFrames = 12 * framesPerSlot; // exactly 625 blocks
    constexpr qint64 startMs = 86400000 - 30000; // also cross UTC midnight
    auto signal = [](int frame) { return float((frame / 4) % 2048 - 1024) / 2048.0f; };
    int samples = 0;
    bool ordered = true;
    const auto connection = QObject::connect(&rig, &Transceiver::tciPcmSamplesReady,
        [&](const QVector<short>& pcm) {
            for (short sample : pcm) {
                if (sample != short(32767.0f * signal(4 * samples))) ordered = false;
                ++samples;
            }
        });
    rig.do_audio(true);
    QVector<float> packet(2048 * 2);
    for (int first = 0; first < totalFrames; first += 2048) {
        int const frames = qMin(2048, totalFrames - first);
        for (int i = 0; i < frames; ++i) packet[2 * i] = signal(first + i);
        rig.writeAudioData(packet.data(), 2 * frames, startMs + first / 48);
    }
    QObject::disconnect(connection);
    std::cout << "TCI 12 slots: " << samples << " samples, ordered=" << ordered << '\n';
    if (samples != totalFrames / 4 || !ordered || rig.m_bufferPos != 0) return false;

    // The global legacy write index still wraps even as the stream continues.
    constexpr qint64 endMs = startMs + totalFrames / 48;
    rig.writeAudioData(packet.data(), 4096, endMs);
    if (dec_data.params.kin != 0 || rig.m_bufferPos != 2048) return false;
    // A busy event loop can delay a packet by 600 ms without a stream break.
    for (int i = 1; i <= 6; ++i) rig.writeAudioData(packet.data(), 4096, endMs + i * 43);
    rig.writeAudioData(packet.data(), 4096, endMs + 858);
    if (dec_data.params.kin != 3456 || rig.m_bufferPos != 2560) return false;
    // A real gap, a backward clock step or a new stream must drop the tail.
    rig.writeAudioData(packet.data(), 4096, endMs + 2000);
    if (dec_data.params.kin != 3456 || rig.m_bufferPos != 2048) return false;
    rig.writeAudioData(packet.data(), 4096, endMs + 1900);
    if (dec_data.params.kin != 3456 || rig.m_bufferPos != 2048) return false;
    rig.do_audio(false);
    rig.do_audio(true);
    rig.writeAudioData(packet.data(), 4096, endMs + 1940);
    if (dec_data.params.kin != 0 || rig.m_bufferPos != 2048) return false;
    rig.do_period(7.5);
    if (rig.m_bufferPos != 0) return false;
    rig.writeAudioData(packet.data(), 4096, endMs + 7480);
    rig.writeAudioData(packet.data(), 4096, endMs + 7520);
    if (rig.m_bufferPos != 2048) return false;
    rig.do_period(15.0);
    rig.do_blocksize(2048);
    rig.writeAudioData(packet.data(), 4096, endMs + 14980);
    rig.writeAudioData(packet.data(), 4096, endMs + 15020);
    if (rig.m_bufferPos != 2048) return false;
    rig.do_blocksize(3456);
    if (rig.m_bufferPos != 0) return false;
    rig.do_audio(false);
    return true;
}

// FT2 stations answer as soon as the other one stops: the receiver searches a
// ring that must hold every sample, also across the 3.75 s periods.
static bool continuousFt2Audio(TCITransceiver& rig)
{
    constexpr int totalFrames = 1024 * 3456 * 4 / 16; // 64 blocks, 18.4 s
    auto signal = [](int frame) { return float((frame / 4) % 2048 - 1024) / 2048.0f; };
    int samples = 0;
    bool ordered = true;
    const auto connection = QObject::connect(&rig, &Transceiver::tciPcmSamplesReady,
        [&](const QVector<short>& pcm) {
            for (short sample : pcm) {
                if (sample != short(32767.0f * signal(4 * samples))) ordered = false;
                ++samples;
            }
        });
    rig.do_audio(true);
    rig.do_period(3.75);
    QVector<float> packet(2048 * 2);
    for (int first = 0; first < totalFrames; first += 2048) {
        for (int i = 0; i < 2048; ++i) packet[2 * i] = signal(first + i);
        rig.writeAudioData(packet.data(), 4096, 86400000 + first / 48);
    }
    QObject::disconnect(connection);
    std::cout << "TCI FT2: " << samples << " samples, ordered=" << ordered << '\n';
    rig.do_audio(false);
    rig.do_period(15.0);
    return samples == totalFrames / 4 && ordered;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QWebSocketServer server("Fake TCI", QWebSocketServer::NonSecureMode);
    if (!server.listen(QHostAddress::LocalHost, 0)) return 2;

    Transceiver::logger_type logger;
    TCITransceiver rig(&logger, nullptr, "0",
                       QString("127.0.0.1:%1").arg(server.serverPort()), true, 0);
    if (!strongRxAudio(rig)) return 12;
    if (!continuousFt8Audio(rig)) return 11;
    if (!continuousFt2Audio(rig)) return 16;
    QStringList messages;
    QWebSocket *peer = nullptr;
    int connections = 0;
    QObject::connect(&server, &QWebSocketServer::newConnection, [&] {
        peer = server.nextPendingConnection();
        ++connections;
        QObject::connect(peer, &QWebSocket::textMessageReceived,
                         [&](QString const& message) { messages.append(message); });
        peer->sendTextMessage("start;");
    });
    rig.do_start();
    QElapsedTimer timer;
    timer.start();
    while ((!peer || !rig.inConnected || !rig._power_) && timer.elapsed() < 4000)
        QTest::qWait(10);
    if (!peer || !rig.inConnected || !rig._power_) return 3;
    rig.do_poll();
    QTest::qWait(200);
    messages.clear();

    // No acknowledgement of ON must never prevent an immediate OFF.
    rig.do_ptt(true);
    QTest::qWait(150);
    rig.do_ptt(false);
    QTest::qWait(250);
    if (!messages.contains("trx:0,true;") || !messages.contains("trx:0,false;")) return 4;

    // A server reporting TX after OFF causes a bounded additional OFF.
    const int before = messages.size();
    peer->sendTextMessage("trx:0,true;");
    QTest::qWait(1400);
    if (messages.size() != before + 1 || messages.last() != "trx:0,false;") return 5;

    const int beforeDisconnect = messages.size();
    rig.set_cw_mode_active(true);
    peer->close();
    QTest::qWait(250);
    if (rig.inConnected) return 6;
    QTest::qWait(6500);
    if (connections != 2 || !rig.ptt_off_pending_ || rig.requested_PTT_) return 7;
    const QStringList recoveryMessages = messages.mid(beforeDisconnect);
    if (!recoveryMessages.contains("trx:0,false;")
        || recoveryMessages.contains("trx:0,true;")) return 8;
    if (recoveryMessages.contains("split_enable:0,false;")) return 13;

    // No new ON until RX is confirmed. A fresh operator request may then key.
    const int reconnected = messages.size();
    rig.do_ptt(true);
    QTest::qWait(250);
    if (messages.size() != reconnected) return 9;
    peer->sendTextMessage("trx:0,false;");
    QTest::qWait(250);
    rig.do_poll();
    QTest::qWait(100);
    // A front-panel split and a manual VFO B change in CW must remain
    // visible without a command restoring the previous digital TX dial.
    const int beforeSplit = messages.size();
    rig.requested_other_frequency_ = "14075000";
    peer->sendTextMessage("split_enable:0,true;");
    peer->sendTextMessage("vfo:0,1,14027000;");
    QTest::qWait(300);
    rig.do_poll();
    QTest::qWait(100);
    if (!rig.state().split() || rig.state().tx_frequency() != 14027000) return 14;
    for (const auto& command : messages.mid(beforeSplit)) {
        if (command.startsWith("split_enable:") || command.startsWith("vfo:")) return 15;
    }
    rig.do_ptt(true);
    QTest::qWait(250);
    if (messages.size() <= reconnected || messages.last() != "trx:0,true;") return 10;
    rig.do_ptt(false);
    rig.do_stop();
    std::cout << "TCI recovery passed\n";
    return 0;
}
