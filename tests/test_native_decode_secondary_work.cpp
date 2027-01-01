#include <QtTest>
#include "Detector/Ft2AsyncRegistry.hpp"
#include "src/bridge/NativeDecodeSecondaryWork.h"

class TestNativeDecodeSecondaryWork : public QObject {
    Q_OBJECT
private slots:
    void myCallHiddenByCqOnly_data() {
        QTest::addColumn<QString>("message");
        QTest::newRow("incoming-call") << QStringLiteral("IU3VGK ON7GB JO21");
        QTest::newRow("report") << QStringLiteral("IU3VGK ON7GB R-06");
        QTest::newRow("signoff") << QStringLiteral("IU3VGK ON7GB 73");
    }
    void myCallHiddenByCqOnly() {
        QFETCH(QString, message);
        decodium::NativeDecodeSecondaryWork work;
        work.entry = {{"message", message}, {"isMyCall", true}, {"isCQ", false}};
        work.key = "070530|1092|" + message;
        work.route(false, false); // Valid unique row hidden by CQ Only.
        QVERIFY(work.hasWork());
        QVERIFY(work.playAlert);
        QCOMPARE(work.entry.value("message").toString(), message);
        QVERIFY(work.entry.value("isMyCall").toBool());
        QVERIFY(work.publishPsk);
        QVERIFY(!work.updateActiveStation);
        QVERIFY(!work.updateWorldMap);
        QVERIFY(!work.sendUdp);
        QVERIFY(!work.reportDecodeTiming);
    }
    void visibleCqRetainsSecondaryWork() {
        decodium::NativeDecodeSecondaryWork work;
        work.entry = {{"message", "CQ ON7GB JO21"}, {"isCQ", true}};
        work.route(true, false);
        QVERIFY(work.playAlert);
        QVERIFY(work.publishPsk);
        QVERIFY(work.updateActiveStation);
        QVERIFY(work.updateWorldMap);
        QVERIFY(work.sendUdp);
        QVERIFY(work.reportDecodeTiming);
    }
    void presentationDoesNotControlAlerts() {
        decodium::NativeDecodeSecondaryWork work;
        work.entry = {{"message", "CQ ON7GB JO21"}, {"isCQ", true}};
        work.route(false, false); // e.g. CQ hidden by My Call Only.
        QVERIFY(work.playAlert); // Actual CQ/Wanted settings still checked by bridge.
        work.route(true, false);
        QVERIFY(work.playAlert);
    }
    void deepDuringTxRemainsSilent() {
        decodium::NativeDecodeSecondaryWork work;
        work.entry = {{"message", "IU3VGK ON7GB R-06"}, {"isMyCall", true}};
        work.route(true, true);
        QVERIFY(!work.playAlert);
        QVERIFY(!work.publishPsk);
        QVERIFY(!work.sendUdp);
        QVERIFY(!work.reportDecodeTiming);
        QVERIFY(work.updateWorldMap);
        work.route(false, true);
        QVERIFY(!work.hasWork());
    }
    void storedListOnlyFlagSurvivesReplay() {
        using Work = decodium::NativeDecodeSecondaryWork;
        Work work;
        work.entry = {{"message", "CQ K0TT EN34"}, {"isCQ", true}, {"ft8ListOnly", true}};
        QVERIFY(Work::isListOnly(work.entry));
        work.route(true, false); // The worker serial is no longer available.
        QVERIFY(work.updateWorldMap);
        QVERIFY(!work.publishPsk);
        QVERIFY(!work.sendUdp);
        QVERIFY(!work.playAlert);
        QVERIFY(!work.updateActiveStation);
        QVERIFY(!work.reportDecodeTiming);

        work.entry.remove(QStringLiteral("ft8ListOnly"));
        QVERIFY(!Work::isListOnly(work.entry));
        work.route(true, false);
        QVERIFY(work.publishPsk);
        QVERIFY(work.sendUdp);
        QVERIFY(work.reportDecodeTiming);
    }
    void recognisedRowIsOnlyShown() {
        // Recognised from memory in an ordinary pass: nothing else says that it was not read.
        using Work = decodium::NativeDecodeSecondaryWork;
        QVariantMap const shown {{"message", "CQ K0TT EN34"}, {"isCQ", true}, {"freq", "1500"},
                                 {"timestamp", 30000ull}, {"aptype", "8"}, {"recognised", true}};
        QVERIFY(Work::isListOnly(shown));
        Work work;
        work.entry = shown;
        work.route(true, false);
        QVERIFY(work.updateWorldMap);
        QVERIFY(!work.publishPsk);
        QVERIFY(!work.sendUdp);
        QVERIFY(!work.playAlert);
        QVERIFY(!work.updateActiveStation);
        QVERIFY(!work.reportDecodeTiming);

        // The decode that reads the message takes its place in the list...
        QVariantMap read = shown;
        read.insert(QStringLiteral("aptype"), QString());
        read.insert(QStringLiteral("recognised"), false);
        QVariantList rows {shown};
        QVERIFY(Work::promote(rows, read, 5, 0));
        QCOMPARE(rows.size(), qsizetype(1));
        QVERIFY(!Work::isListOnly(rows.first().toMap()));
        // ...and one of the second search leaves it a list-only row.
        read.insert(QStringLiteral("ft8ListOnly"), true);
        rows = {shown};
        QVERIFY(Work::promote(rows, read, 5, 0));
        QVERIFY(Work::isListOnly(rows.first().toMap()));
        QVERIFY(!rows.first().toMap().value(QStringLiteral("recognised")).toBool());
    }
    void unresolvedPeerNeverSpotted() {
        decodium::NativeDecodeSecondaryWork work;
        work.entry = {{"message", "IU3VGK <...> -06"}, {"isMyCall", true},
                      {"hasUnresolvedPeer", true}};
        work.route(false, false);
        QVERIFY(work.playAlert);
        QVERIFY(!work.publishPsk);
        QVERIFY(!work.updateActiveStation);
    }
    void listOnlyKeysStayApart() {
        using Work = decodium::NativeDecodeSecondaryWork;
        QString const key = QStringLiteral("120000|1500|CQ K0TT EN34");
        QCOMPARE(Work::dedupKey(key, false), key);
        QVERIFY(Work::dedupKey(key, true) != key);
        QVERIFY(Work::dedupKey(QString(), true).isEmpty());
    }
    void ordinaryDecodePromotesTheShownRow() {
        using Work = decodium::NativeDecodeSecondaryWork;
        auto const row = [](QString const& message, int hz, qulonglong ms, int db, bool listOnly) {
            QVariantMap entry {{"message", message}, {"freq", QString::number(hz)},
                               {"timestamp", ms}, {"db", QString::number(db)}};
            if (listOnly) entry.insert(QStringLiteral("ft8ListOnly"), true);
            return entry;
        };
        QString const cq = QStringLiteral("CQ K0TT EN34"), other = QStringLiteral("CQ N0AA EN10");
        QVariantList rows {row(cq, 1500, 15000, -23, true),   // the same message, an earlier slot
                           row(cq, 1500, 30000, -24, true),
                           row(other, 1500, 30000, -20, true)};
        QVERIFY(!Work::promote(rows, row(cq, 1510, 30000, -21, false), 5, 0));
        QVERIFY(!Work::promote(rows, row(cq, 1500, 33750, -21, false), 5, 0));

        QVERIFY(Work::promote(rows, row(cq, 1503, 30000, -21, false), 5, 0));
        QCOMPARE(rows.size(), qsizetype(3));
        QVERIFY(!Work::isListOnly(rows.at(1).toMap()));
        // The filters judge the row again at every refresh: by the accepted values.
        QCOMPARE(rows.at(1).toMap().value("db").toString(), QStringLiteral("-21"));
        QVERIFY(Work::isListOnly(rows.at(0).toMap()));
        QVERIFY(Work::isListOnly(rows.at(2).toMap()));

        // A further pass finds an ordinary row: nothing to change, no second copy to add.
        QVariantList const before = rows;
        QVERIFY(Work::promote(rows, row(cq, 1500, 30000, -19, false), 5, 0));
        QCOMPARE(rows, before);
        // Nor does a doubtful copy take the place of a clean row, but the other way round.
        QVERIFY(Work::promote(rows, row(cq + QStringLiteral("  ?"), 1500, 30000, -25, false), 5, 0));
        QCOMPARE(rows, before);
        rows.append(row(QStringLiteral("K0TT N0AA -10      ?"), 700, 30000, -25, false));
        QVERIFY(Work::promote(rows, row(QStringLiteral("K0TT N0AA -10"), 701, 30000, -24, false), 5, 0));
        QCOMPARE(rows.size(), qsizetype(4));
        QCOMPARE(rows.last().toMap().value("message").toString(), QStringLiteral("K0TT N0AA -10"));
        // Two FT2 windows may put the same transmission in neighbouring slots.
        QVERIFY(Work::promote(rows, row(other, 1507, 33750, -18, false), 10, 4000));
        QVERIFY(!Work::isListOnly(rows.at(2).toMap()));
    }
    void ft2RegistryTellsShownFromHandled() {
        using Registry = decodium::ft2::AsyncRegistry<QString>;
        Registry registry;
        QString const cq = QStringLiteral("CQ K0TT EN34"), other = QStringLiteral("CQ N0AA EN10");
        Registry::Worth before = Registry::Unseen;
        QVERIFY(registry.admit(cq, 1500., 100., 104., Registry::OnlyShown, &before));    // second search: new
        QVERIFY(!registry.admit(cq, 1501., 100.1, 104.5, Registry::OnlyShown, &before));
        QCOMPARE(before, Registry::Unseen);
        QVERIFY(registry.admit(cq, 1502., 100.1, 105., Registry::Read, &before));  // ordinary: to be handled
        QCOMPARE(before, Registry::OnlyShown);
        before = Registry::Unseen;
        QVERIFY(!registry.admit(cq, 1500., 100., 105.5, Registry::Read, &before)); // once only
        QVERIFY(!registry.admit(cq, 1500., 100., 106., Registry::OnlyShown, &before));

        QVERIFY(registry.admit(other, 900., 100., 106., Registry::Read, &before)); // ordinary first
        QVERIFY(!registry.admit(other, 900., 100., 106.5, Registry::OnlyShown, &before));
        QCOMPARE(before, Registry::Unseen);

        // The clean copy of a doubtful row takes its place, whatever comes later does not.
        QString const answer = QStringLiteral("K0TT N0AA -10");
        QVERIFY(registry.admit(answer, 700., 100., 107., Registry::Doubtful, &before));
        QVERIFY(!registry.admit(answer, 700., 100., 107.1, Registry::Doubtful, &before));
        QVERIFY(!registry.admit(answer, 700., 100., 107.2, Registry::OnlyShown, &before));
        QCOMPARE(before, Registry::Unseen);
        QVERIFY(registry.admit(answer, 700., 100., 107.3, Registry::Read, &before));
        QCOMPARE(before, Registry::Doubtful);
        QVERIFY(!registry.admit(answer, 700., 100., 107.4, Registry::Doubtful, &before));

        // A message recognised in one window and read in the next is handled there.
        QString const again = QStringLiteral("CQ K1ABC FN42");
        before = Registry::Unseen;
        QVERIFY(registry.admit(again, 1100., 100., 108., Registry::Recognised, &before));
        QVERIFY(!registry.admit(again, 1100., 100., 108.1, Registry::Recognised, &before));
        QCOMPARE(before, Registry::Unseen);
        QVERIFY(registry.admit(again, 1101., 100., 108.2, Registry::Read, &before));
        QCOMPARE(before, Registry::Recognised);
        QVERIFY(!registry.admit(again, 1100., 100., 108.3, Registry::Recognised, &before));
    }
};

QTEST_GUILESS_MAIN(TestNativeDecodeSecondaryWork)
#include "test_native_decode_secondary_work.moc"
