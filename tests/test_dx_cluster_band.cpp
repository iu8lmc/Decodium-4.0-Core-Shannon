#include <QtTest>
#include <QStandardPaths>
#include <QTcpServer>
#include <QSignalSpy>

#include "DecodiumDxCluster.h"

class TestDxClusterBand final : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void mapsKnownClusterFrequenciesToBands()
    {
        QCOMPARE(DecodiumDxCluster::bandLabelFromFrequencyKhz(21075.1), QStringLiteral("15M"));
        QCOMPARE(DecodiumDxCluster::bandLabelFromFrequencyKhz(24915.0), QStringLiteral("12M"));
        QCOMPARE(DecodiumDxCluster::bandLabelFromFrequencyKhz(40680.0), QStringLiteral("8M"));
        QCOMPARE(DecodiumDxCluster::bandLabelFromFrequencyKhz(50313.0), QStringLiteral("6M"));
        QCOMPARE(DecodiumDxCluster::bandLabelFromFrequencyKhz(70154.0), QStringLiteral("4M"));
        QCOMPARE(DecodiumDxCluster::bandLabelFromFrequencyKhz(144175.1), QStringLiteral("2M"));
        QCOMPARE(DecodiumDxCluster::bandLabelFromFrequencyKhz(432174.0), QStringLiteral("70CM"));
    }

    void rejectsGapsInsteadOfMislabelingThem()
    {
        QCOMPARE(DecodiumDxCluster::bandLabelFromFrequencyKhz(69950.0), QStringLiteral("UNK"));
        QCOMPARE(DecodiumDxCluster::bandLabelFromFrequencyKhz(71050.0), QStringLiteral("UNK"));
        QCOMPARE(DecodiumDxCluster::bandLabelFromFrequencyKhz(130000.0), QStringLiteral("UNK"));
    }

    void identifiesReportedSummitsWithoutChangingOrdinarySpots()
    {
        DecodiumDxCluster cluster;
        auto* model = qobject_cast<QAbstractItemModel*>(cluster.spotModel());
        QVERIFY(model);
        const QVariantMap ordinary{{QStringLiteral("dxCall"), QStringLiteral("K1ABC")},
                                   {QStringLiteral("band"), QStringLiteral("20M")},
                                   {QStringLiteral("mode"), QStringLiteral("CW")},
                                   {QStringLiteral("comment"), QStringLiteral("CQ TEST")}};
        cluster.injectSpot(ordinary);
        QCOMPARE(model->rowCount(), 1);
        QCOMPARE(model->data(model->index(0, 0), Qt::UserRole + 1).toMap(), ordinary);

        QVariantMap summit = ordinary;
        summit[QStringLiteral("dxCall")] = QStringLiteral("G1ABC/P");
        summit[QStringLiteral("comment")] = QStringLiteral("CQ sota g/ld-001 599");
        cluster.injectSpot(summit);
        QCOMPARE(model->rowCount(), 2);
        QVariantMap expected = summit;
        expected[QStringLiteral("sotaRef")] = QStringLiteral("G/LD-001");
        QCOMPARE(model->data(model->index(1, 0), Qt::UserRole + 1).toMap(), expected);

        summit[QStringLiteral("dxCall")] = QStringLiteral("F1ABC/P");
        summit[QStringLiteral("comment")] = QStringLiteral("SOTA F/JU-XXX not known");
        cluster.injectSpot(summit);
        QCOMPARE(model->rowCount(), 3);
        QCOMPARE(model->data(model->index(2, 0), Qt::UserRole + 1).toMap(), summit);
    }

    void identifiesSummitInLiveClusterMessage()
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        DecodiumDxCluster cluster;
        cluster.setOfflineMode(false);
        cluster.setCallsign(QStringLiteral("K1TEST"));
        cluster.setHost(QStringLiteral("127.0.0.1"));
        cluster.setPort(server.serverPort());
        QSignalSpy received(&cluster, &DecodiumDxCluster::newSpot);
        cluster.connectCluster();
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 5000);
        auto* peer = server.nextPendingConnection();
        QVERIFY(peer);
        peer->write("DX de K2ABC: 14062.0 G1ABC/P SOTA G/LD-001 CW 1234Z\n");
        peer->flush();
        QTRY_COMPARE_WITH_TIMEOUT(received.size(), 1, 5000);
        QCOMPARE(received.first().first().toMap().value(QStringLiteral("sotaRef")).toString(),
                 QStringLiteral("G/LD-001"));
        cluster.disconnectCluster();
    }
};

QTEST_MAIN(TestDxClusterBand)

#include "test_dx_cluster_band.moc"
