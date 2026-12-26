// SPDX-License-Identifier: GPL-3.0-or-later
#include "SotaSpotTracker.h"
#include <QDateTime>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest>

class SotaSpotTrackerTest final : public QObject {
    Q_OBJECT
private slots:
    void optionalLookupAndSpotExpiry()
    {
        QTcpServer server; QVERIFY(server.listen(QHostAddress::LocalHost));
        const QUrl endpoint(QStringLiteral("http://127.0.0.1:%1/api/summits/").arg(server.serverPort()));
        SotaSpotTracker tracker(nullptr, endpoint);
        QVariantMap spot{{QStringLiteral("sotaRef"), QStringLiteral("G/LD-001")},
                         {QStringLiteral("dxCall"), QStringLiteral("G1ABC/P")},
                         {QStringLiteral("comment"), QStringLiteral("SOTA G/LD-001 CW")},
                         {QStringLiteral("mode"), QStringLiteral("CW")},
                         {QStringLiteral("frequency"), 14062.0},
                         {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}};
        tracker.setSpots({spot});
        QTest::qWait(50); QVERIFY(!server.hasPendingConnections());
        tracker.setEnabled(true);
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 5000);
        auto* socket = server.nextPendingConnection(); QVERIFY(socket);
        QTRY_VERIFY_WITH_TIMEOUT(socket->bytesAvailable() > 0, 5000);
        const QByteArray request = socket->readAll();
        QVERIFY(request.contains("GET /api/summits/G/LD-001"));
        const QByteArray body = R"({"summitCode":"G/LD-001","valid":true,"latitude":54.45426,"longitude":-3.211682,"name":"Scafell Pike","altM":978,"points":10,"locator":"IO84jk"})";
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
        socket->disconnectFromHost();
        QTRY_COMPARE_WITH_TIMEOUT(tracker.markers().size(), 1, 5000);
        const QVariantMap marker = tracker.markers().first().toMap();
        QCOMPARE(marker.value(QStringLiteral("reference")).toString(), QStringLiteral("G/LD-001"));
        QCOMPARE(marker.value(QStringLiteral("call")).toString(), QStringLiteral("G1ABC/P"));
        QCOMPARE(marker.value(QStringLiteral("latitude")).toDouble(), 54.45426);
        QCOMPARE(marker.value(QStringLiteral("name")).toString(), QStringLiteral("Scafell Pike"));
        auto second = spot; second[QStringLiteral("dxCall")] = QStringLiteral("G2ABC/P");
        tracker.setSpots({spot, second});
        QCOMPARE(tracker.markers().size(), 2);
        QVERIFY(!server.hasPendingConnections());
        auto qrt = spot; qrt[QStringLiteral("comment")] = QStringLiteral("QRT G/LD-001");
        tracker.setSpots({spot, second, qrt});
        QCOMPARE(tracker.markers().size(), 1);
        QCOMPARE(tracker.markers().first().toMap().value(QStringLiteral("call")).toString(), QStringLiteral("G2ABC/P"));
        second[QStringLiteral("timestamp")] = QDateTime::currentDateTimeUtc().addSecs(-3600).toString(Qt::ISODate);
        tracker.setSpots({second}); QVERIFY(tracker.markers().isEmpty());
        tracker.setEnabled(false); QVERIFY(tracker.markers().isEmpty());
    }
    void offlineDoesNotContactNetwork()
    {
        QTcpServer server; QVERIFY(server.listen(QHostAddress::LocalHost));
        SotaSpotTracker tracker(nullptr, QUrl(QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort())));
        tracker.setOffline(true);
        tracker.setSpots({QVariantMap{{"sotaRef", "G/LD-001"}, {"dxCall", "G1ABC"},
            {"timestamp", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}}});
        tracker.setEnabled(true);
        QTest::qWait(200); QVERIFY(!server.hasPendingConnections());
        QVERIFY(tracker.markers().isEmpty());
    }
};
QTEST_GUILESS_MAIN(SotaSpotTrackerTest)
#include "test_sota_spot_tracker.moc"
