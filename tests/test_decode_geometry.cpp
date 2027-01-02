#include "src/bridge/DecodeGeometry.h"

#include <QtTest>

namespace geo = decodium::decode_geometry;
namespace seq = decodium::seq;

class TestDecodeGeometry : public QObject
{
    Q_OBJECT

private slots:
    void directedReplyUsesTheSendersLocator()
    {
        QString const local = seq::normalizedBaseCall("9H1SR/P");
        auto const cq = geo::received(false, local, seq::decodedDxCallToken("CQ DL1ABC JO62"),
                                      "JM75", "JO62");
        QVERIFY(cq.distanceKm > 1850 && cq.distanceKm < 1950);
        QVERIFY(cq.bearing > 350 && cq.bearing < 360);
        for (auto const& message : {"9H1SR DL1ABC JO62", "<9H1SR> DL1ABC JO62",
                                    "9H1SR/P DL1ABC JO62", "K1ABC DL1ABC JO62"}) {
            auto const dx = geo::received(false, local, seq::decodedDxCallToken(message),
                                          "jm75", "jo62");
            QCOMPARE(dx.distanceKm, cq.distanceKm);
            QCOMPARE(dx.bearing, cq.bearing);
        }
    }

    void noPositionForTxEchoUnknownSenderOrInvalidGrid()
    {
        auto checkMissing = [](geo::Geometry const& value) {
            QCOMPARE(value.distanceKm, -1.0);
            QCOMPARE(value.bearing, -1.0);
        };
        checkMissing(geo::received(true, "9H1SR", "DL1ABC", "JM75", "JO62"));
        for (auto const& message : {"DL1ABC 9H1SR JM75", "CQ 9H1SR/P JM75", "9H1SR <...> JO62"})
            checkMissing(geo::received(false, "9H1SR", seq::decodedDxCallToken(message), "JM75", "JO62"));
        for (auto const& grid : {"", "RR73", "R-09", "ZZ23", "JO62ZZ", "JO621"}) {
            checkMissing(geo::received(false, "9H1SR", "DL1ABC", "JM75", grid));
            checkMissing(geo::received(false, "9H1SR", "DL1ABC", grid, "JO62"));
        }
    }

    void distanceForDisplayDoesNotRejectWeakNewCallers()
    {
        auto const dx = geo::received(false, "9H1SR", "VK2ABC", "JM75", "QF56aa");
        QVERIFY(dx.distanceKm > 10000);
        QVariantMap entry{{"message", "9H1SR VK2ABC QF56aa"}, {"fromCall", "VK2ABC"}};
        geo::write(entry, dx, true);
        QCOMPARE(entry.value("dxDistance").toDouble(), dx.distanceKm);
        QCOMPARE(entry.value("dxBearing").toDouble(), dx.bearing);
        bool ok = false;
        QCOMPARE(geo::filterDistance(entry, ok), -1.0);
        QVERIFY(ok);
        entry["message"] = "DL1ABC VK2ABC QF56aa";
        geo::write(entry, dx, false);
        QCOMPARE(geo::filterDistance(entry, ok), dx.distanceKm);
        QVERIFY(ok);
        entry.remove("dxDistance");
        geo::filterDistance(entry, ok);
        QVERIFY(!ok);
    }
};

QTEST_APPLESS_MAIN(TestDecodeGeometry)
#include "test_decode_geometry.moc"
