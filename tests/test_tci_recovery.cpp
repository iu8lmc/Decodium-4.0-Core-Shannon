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
#include "Detector/LegacyAudioTail.hpp"
#include <iostream>

// This test does not enable TCI audio.
int itone[250] = {};
int icw[250] = {};
dec_data_t dec_data = {};
decodium::legacy::LegacyAudioTail decodium::legacy::mainAudioTail {dec_data};
extern "C" void fil4_(short*, int*, short*, int*, short*) {}
float gran() { return 0.0f; }

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QWebSocketServer server("Fake TCI", QWebSocketServer::NonSecureMode);
    if (!server.listen(QHostAddress::LocalHost, 0)) return 2;

    Transceiver::logger_type logger;
    TCITransceiver rig(&logger, nullptr, "0",
                       QString("127.0.0.1:%1").arg(server.serverPort()), true, 0);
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
    peer->close();
    QTest::qWait(250);
    if (rig.inConnected) return 6;
    QTest::qWait(6500);
    if (connections != 2 || !rig.ptt_off_pending_ || rig.requested_PTT_) return 7;
    const QStringList recoveryMessages = messages.mid(beforeDisconnect);
    if (!recoveryMessages.contains("trx:0,false;")
        || recoveryMessages.contains("trx:0,true;")) return 8;

    // No new ON until RX is confirmed. A fresh operator request may then key.
    const int reconnected = messages.size();
    rig.do_ptt(true);
    QTest::qWait(250);
    if (messages.size() != reconnected) return 9;
    peer->sendTextMessage("trx:0,false;");
    QTest::qWait(250);
    rig.do_poll();
    QTest::qWait(100);
    rig.do_ptt(true);
    QTest::qWait(250);
    if (messages.size() <= reconnected || messages.last() != "trx:0,true;") return 10;
    rig.do_ptt(false);
    rig.do_stop();
    std::cout << "TCI recovery passed\n";
    return 0;
}
