#include "DecodeSequenceCounter.h"
#include "DecodeListModel.h"
#include "DecodeChronology.h"
#include "DecodeUtcTime.h"
#include "DecodiumLogging.hpp"
#include <QTimeZone>
#include <QtTest>

void DecodiumLogging::diag(DiagCategory, QString const&) {}

namespace {
QVariantMap rx(QString const& time, QString const& message, int hz = 1500)
{
    return {{"time", time}, {"message", message}, {"freq", QString::number(hz)},
            {"db", "-10"}, {"dt", "0.1"}, {"isTx", false}};
}

void setup(DecodeSequenceCounter& counter, DecodeListModel* model = nullptr)
{
    counter.setMode(QStringLiteral("FT8"));
    counter.setPeriodMs(15000);
    if (model) counter.setModel(model);
}
}

class TestDecodeSequenceCounter : public QObject
{
    Q_OBJECT
private slots:
    void fourPassesAcrossHistoryTrim()
    {
        DecodeListModel model;
        DecodeSequenceCounter counter;
        setup(counter, &model);
        QVariantList rows;
        for (int i = 0; i < 498; ++i)
            rows.append(rx("115945", QStringLiteral("OLD %1").arg(i), 200 + i));
        const auto first = rx("120000", "CQ K1ABC FN42");
        const auto second = rx("120000", "CQ W1XYZ FN31", 1200);
        rows << first << second;
        model.setEntries(rows);
        QCOMPARE(counter.count(), 2);

        // The second pass adds a decode without growing the 500-row history.
        rows.removeFirst();
        rows.append(rx("120000", "9H1SR K2ABC -05", 900));
        model.setEntries(rows);
        QCOMPARE(counter.count(), 3);

        // A disjoint snapshot of the same sequence must retain earlier hits.
        model.setEntries({rx("120000", "CQ DK1ABC JO30", 730)});
        QCOMPARE(counter.count(), 4);
        auto improved = first;
        improved["db"] = "+05";
        auto ap = second;
        ap["aptype"] = "1";
        ap["message"] = "CQ W1XYZ FN31  a1";
        model.setEntries({improved, ap, rx("120000", "CQ K1ABC FN42", 2200)});
        QCOMPARE(counter.count(), 5);
    }

    void onlyNewRxSequencesAdvanceTheCount()
    {
        DecodeListModel model;
        DecodeSequenceCounter counter;
        setup(counter, &model);
        auto tx = rx("120015", "CQ 9H1SR JM75");
        tx["isTx"] = true;
        auto separator = rx("120015", "--------");
        separator["isSeparator"] = true;
        QVariantList rows{rx("120000", "CQ K1ABC FN42"), rx("120000", "CQ W1XYZ FN31")};
        model.setEntries(rows);
        rows << separator << tx;
        model.setEntries(rows);
        QCOMPARE(counter.count(), 2);
        rows << rx("120015", "CQ K1ABC FN42");
        model.setEntries(rows);
        QCOMPARE(counter.count(), 1);
        rows << rx("120000", "CQ N1ABC FN31", 950);
        model.setEntries(rows);
        QCOMPARE(counter.count(), 1);

        model.setEntries({});
        QCOMPARE(counter.count(), 0);
        model.setEntries({rx("120000", "CQ K1ABC FN42")});
        QCOMPARE(counter.count(), 1);
        model.resetForContextChange();
        QCOMPARE(counter.count(), 0);
    }

    void latePassUsesAudioUtcAndDisplayIdentity()
    {
        DecodeListModel model;
        DecodeSequenceCounter counter;
        auto first = rx("120000", "CQ K1ABC FN42", 1500);
        first["timestamp"] = 1'800'000'000'000LL;
        model.setEntries({first});
        setup(counter, &model); // A view opened with an existing snapshot.
        QCOMPARE(counter.count(), 1);
        auto improved = rx({}, "CQ K1ABC FN42  a2", 1503);
        improved["utc"] = "12:00:00";
        improved["timestamp"] = first["timestamp"].toLongLong() + 16000;
        auto second = rx("120000", "CQ 9H1SR JM75", 1300);
        second["timestamp"] = improved["timestamp"];
        auto tx = rx("120015", "CQ W1XYZ FN31");
        tx["db"] = "TX";
        model.setEntries({tx, second, improved, first});
        QCOMPARE(counter.count(), 2);
        model.setEntries({first, improved, second, tx});
        QCOMPARE(counter.count(), 2);
        model.setEntries({rx("120015", "CQ K1ABC FN42")});
        QCOMPARE(counter.count(), 1);
    }

    void budgetedPrependPublishesOncePerSnapshot()
    {
        DecodeListModel model;
        DecodeSequenceCounter counter;
        setup(counter, &model);
        model.setEntries({rx("120000", "CQ K1ABC FN42")});
        QSignalSpy applied(&model, &DecodeListModel::snapshotApplied);
        connect(&model, &QAbstractItemModel::rowsInserted, &counter, [&] {
            QCOMPARE(counter.count(), 1);
        });
        const QVariantList extra{rx("120000", "CQ W1XYZ FN31", 650),
                                 rx("120000", "CQ DK1ABC JO30", 840),
                                 rx("120000", "CQ N1ABC FN31", 910)};
        model.appendEntriesBudgeted(extra, true, 1);
        model.appendEntriesBudgeted(extra, true, 1);
        QTRY_COMPARE(applied.count(), 1);
        QCOMPARE(counter.count(), 4);
        model.setEntriesBudgeted(QVariantList{rx("120015", "CQ W1XYZ FN31")}, 1);
        QTRY_COMPARE(applied.count(), 2);
        QCOMPARE(counter.count(), 1);
    }

    void ft4TruncatedHalfSecondAndMidnight()
    {
        DecodeSequenceCounter counter;
        counter.setMode(QStringLiteral("FT4"));
        counter.setPeriodMs(7500);
        counter.observeRows({rx("235952", "CQ K1ABC FN42"), rx("235952", "CQ N1ABC FN31")});
        QCOMPARE(counter.count(), 2);
        counter.observeRows({rx("000000", "CQ W1XYZ FN31")});
        QCOMPARE(counter.count(), 1);
        counter.observeRows({rx("000000", "CQ N1ABC FN31")});
        QCOMPARE(counter.count(), 2);
        counter.observeRows({rx("000007", "CQ K1ABC FN42"), rx("235952", "CQ DK1ABC JO30")});
        QCOMPARE(counter.count(), 1);
        counter.observeRows({rx("000007", "CQ N1ABC FN31")});
        QCOMPARE(counter.count(), 2);
        counter.observeRows({rx("000015", "CQ K1ABC FN42")});
        QCOMPARE(counter.count(), 1);
    }

    void fullSpectrumRetainsEqualMessagesInAdjacentShortSlots()
    {
        for (auto const& mode : {QStringLiteral("FT4"), QStringLiteral("FT2")}) {
            QString const second = mode == "FT4" ? "120007" : "120003";
            QVariantList rows{rx("120000", "CQ K1ABC FN42"), rx("120000", "CQ 9H1SR JM75"),
                              rx(second, "CQ K1ABC FN42"), rx(second, "CQ K1ABC FN42", 1502)};
            decodiumBridgeNormalizeDecodeEntries(rows, 1500, mode);
            QCOMPARE(rows.size(), 3);
            DecodeSequenceCounter counter;
            counter.setMode(mode);
            counter.setPeriodMs(mode == "FT4" ? 7500 : 3750);
            counter.observeRows(rows);
            QCOMPARE(counter.count(), 1);
        }
    }

    void lastMinuteAndLateMidnightPass()
    {
        DecodeSequenceCounter counter;
        setup(counter);
        const auto midnight = QDateTime(QDate(2026, 12, 29), QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        auto stamped = [midnight](QString const& utc, qint64 arrivalMs, int hz) {
            auto row = rx(utc, "CQ 9H1SR JM75", hz);
            row["timestamp"] = decodeEntryTimestampMsecs(utc, midnight + arrivalMs);
            return row;
        };
        counter.observeRows({stamped("235845", -61000, 900), stamped("235845", -61000, 1500)});
        QCOMPARE(counter.count(), 2);
        const auto lastMinute = stamped("235900", -46500, 900);
        QCOMPARE(lastMinute.value("timestamp").toLongLong(), midnight - 60000);
        counter.observeRows({lastMinute});
        QCOMPARE(counter.count(), 1);
        counter.observeRows({stamped("235945", -2000, 900), stamped("235945", 1200, 1500)});
        QCOMPARE(counter.count(), 2);
        counter.observeRows({stamped("000000", 13500, 900), stamped("235945", 14000, 2200)});
        QCOMPARE(counter.count(), 1);
    }

    void quietPeriodExpiresWithoutRecountingHistory()
    {
        DecodeListModel model;
        DecodeSequenceCounter counter;
        counter.setPeriodMs(100);
        counter.setModel(&model);
        auto first = rx({}, "CQ K1ABC FN42");
        first["timestamp"] = 1'800'000'000'000LL;
        model.setEntries({first});
        QCOMPARE(counter.count(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(counter.count(), 0, 1000);
        first["db"] = "+05";
        model.setEntries({first});
        QCOMPARE(counter.count(), 0);
        first["timestamp"] = 1'800'000'000'200LL;
        model.setEntries({first});
        QCOMPARE(counter.count(), 1);
    }

    void epochMillisecondsWithoutUtc()
    {
        DecodeSequenceCounter counter;
        setup(counter);
        const auto stamped = [](qint64 offset, int hz) {
            auto row = rx({}, "CQ 9H1SR JM75", hz);
            row["timestamp"] = 1'800'000'000'000LL + offset;
            return row;
        };
        counter.observeRows({stamped(0, 900), stamped(100, 1500)});
        QCOMPARE(counter.count(), 2);
        counter.observeRows({stamped(15000, 900)});
        QCOMPARE(counter.count(), 1);
        counter.observeRows({});
        QCOMPARE(counter.count(), 0);
    }

    void ft2FractionalSlotsUseTheConfiguredPeriod()
    {
        DecodeSequenceCounter counter;
        counter.setMode(QStringLiteral("FT2"));
        counter.setPeriodMs(3750);
        counter.observeRows({rx("130000", "CQ K1ABC FN42"), rx("130000", "CQ 9H1SR JM75")});
        QCOMPARE(counter.count(), 2);
        counter.observeRows({rx("130003", "CQ K1ABC FN42")});
        QCOMPARE(counter.count(), 1);
        counter.observeRows({rx("130003", "CQ 9H1SR JM75")});
        QCOMPARE(counter.count(), 2);
        counter.observeRows({rx("130007", "CQ K1ABC FN42")});
        QCOMPARE(counter.count(), 1);
        counter.setMode(QStringLiteral("FT8"));
        QCOMPARE(counter.count(), 0);
    }
};

QTEST_GUILESS_MAIN(TestDecodeSequenceCounter)
#include "test_decode_sequence_counter.moc"
