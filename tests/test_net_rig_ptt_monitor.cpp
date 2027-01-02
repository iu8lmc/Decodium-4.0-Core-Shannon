#include <QtTest>
#include <QTcpServer>
#include <QTcpSocket>
#include <memory>

#include "Transceiver/NetRigPttMonitor.hpp"

class TestNetRigPttMonitor final : public QObject
{
    Q_OBJECT

    QTcpServer server;
    QTcpSocket* peer = nullptr;
    QList<bool> reports;
    std::unique_ptr<NetRigPttMonitor> monitor;

    void startQuery()
    {
        monitor->poll();
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 1000);
        peer = server.nextPendingConnection();
        QTRY_VERIFY_WITH_TIMEOUT(peer->canReadLine(), 1000);
        QCOMPARE(peer->readAll(), QByteArray("t\n"));
    }

    void expectNewQuery()
    {
        // Poll while the previous reply drains, just as a periodic CAT poll
        // would. The monitor must not put a second read on the wire early.
        QTimer poll;
        connect(&poll, &QTimer::timeout, monitor.get(), &NetRigPttMonitor::poll);
        poll.start(20);
        QTRY_VERIFY_WITH_TIMEOUT(peer->canReadLine(), 1000);
        QCOMPARE(peer->readAll(), QByteArray("t\n"));
    }

private slots:
    void init()
    {
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        monitor = std::make_unique<NetRigPttMonitor>(
            QHostAddress::LocalHost, server.serverPort(),
            [this](bool transmitting) { reports.append(transmitting); });
    }

    void cleanup()
    {
        monitor.reset();
        delete peer;
        peer = nullptr;
        server.close();
        reports.clear();
    }

    void acceptsOnlyLoopbackEndpointsWithValidPorts()
    {
        QHostAddress address;
        quint16 port = 0;
        QVERIFY(NetRigPttMonitor::loopbackEndpoint(QStringLiteral("127.0.0.1:4532"), address, port));
        QCOMPARE(address, QHostAddress(QHostAddress::LocalHost));
        QCOMPARE(port, quint16(4532));
        QVERIFY(NetRigPttMonitor::loopbackEndpoint(QStringLiteral("LOCALHOST:54321"), address, port));
        QCOMPARE(port, quint16(54321));
        QVERIFY(NetRigPttMonitor::loopbackEndpoint(QStringLiteral("[::1]:4532"), address, port));
        QCOMPARE(address, QHostAddress(QHostAddress::LocalHostIPv6));
        for (auto endpoint : {"192.0.2.1:4532", "[2001:db8::1]:4532", "rig.invalid:4532",
                              "0.0.0.0:4532", "localhost:0", "127.0.0.1:65536", "127.0.0.1"})
            QVERIFY2(!NetRigPttMonitor::loopbackEndpoint(QString::fromLatin1(endpoint), address, port),
                     endpoint);
    }

    void fragmentedSlowResponseAndNoDuplicateQueries()
    {
        monitor->poll();
        startQuery(); // a repeated poll while connecting
        QVERIFY(peer);
        QCOMPARE(peer->write("1\r"), qint64(2));
        for (int i = 0; i < 10; ++i) {
            monitor->poll();
            QTest::qWait(60);
        }
        QVERIFY(reports.isEmpty());
        QCOMPARE(peer->bytesAvailable(), qint64(0));
        QVERIFY(!server.hasPendingConnections());
        QCOMPARE(peer->write("\n"), qint64(1));
        QTRY_COMPARE_WITH_TIMEOUT(reports, QList<bool>{true}, 1000);
        expectNewQuery();
        QCOMPARE(peer->write("0\n"), qint64(2));
        QTRY_COMPARE_WITH_TIMEOUT(reports, (QList<bool>{true, false}), 1000);
    }

    void errorsNeverReportRx()
    {
        startQuery();
        QVERIFY(peer);
        QCOMPARE(peer->write("1\n"), qint64(2));
        QTRY_COMPARE_WITH_TIMEOUT(reports, QList<bool>{true}, 1000);
        expectNewQuery();
        for (QByteArray const& error : {QByteArray("RPRT -11\n"), QByteArray("-11\n")}) {
            QCOMPARE(peer->write(error), error.size());
            expectNewQuery();
            QCOMPARE(reports, QList<bool>{true});
        }
        QCOMPARE(peer->write("0\n"), qint64(2));
        QTRY_COMPARE_WITH_TIMEOUT(reports, (QList<bool>{true, false}), 1000);
    }

    void invalidationDiscardsOldReplyAndAcceptsFreshFeedback_data()
    {
        QTest::addColumn<QByteArray>("oldReply");
        QTest::addColumn<QByteArray>("freshReply");
        QTest::addColumn<bool>("expectedTx");
        QTest::newRow("key-up") << QByteArray("0\n") << QByteArray("3\n") << true;
        QTest::newRow("release") << QByteArray("2\n") << QByteArray("0\n") << false;
    }

    void invalidationDiscardsOldReplyAndAcceptsFreshFeedback()
    {
        QFETCH(QByteArray, oldReply);
        QFETCH(QByteArray, freshReply);
        QFETCH(bool, expectedTx);
        startQuery();
        QVERIFY(peer);
        monitor->invalidate();
        monitor->poll();
        QTest::qWait(50);
        QCOMPARE(peer->bytesAvailable(), qint64(0));
        QCOMPARE(peer->write(oldReply), oldReply.size());
        expectNewQuery();
        QVERIFY(reports.isEmpty());
        QCOMPARE(peer->write(freshReply), freshReply.size());
        QTRY_COMPARE_WITH_TIMEOUT(reports, QList<bool>{expectedTx}, 1000);
    }

    void timeoutIsSilentAndNextPollReconnects()
    {
        startQuery();
        QVERIFY(peer);
        QCOMPARE(peer->write("0"), qint64(1)); // incomplete RX reply
        QTRY_COMPARE_WITH_TIMEOUT(peer->state(), QAbstractSocket::UnconnectedState, 3500);
        QVERIFY(reports.isEmpty());
        delete peer;
        peer = nullptr;
        startQuery();
        QVERIFY(peer);
        QCOMPARE(peer->write("1\n"), qint64(2));
        QTRY_COMPARE_WITH_TIMEOUT(reports, QList<bool>{true}, 1000);
    }
};

QTEST_GUILESS_MAIN(TestNetRigPttMonitor)
#include "test_net_rig_ptt_monitor.moc"
