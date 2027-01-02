#include <QtTest>
#include <QRandomGenerator>
#include "src/bridge/CompactDecodeKeySet.h"
#include <thread>
#include <vector>

class TestCompactDecodeKeySet final : public QObject
{
    Q_OBJECT
private slots:
    void matchesQStringSet();
    void oldKeysSurviveRotationAndIndependentAppends();
    void longKeysTriggerByteLimit();
    void borrowedKeysAreCopied();
    void unwritableTempDirectoryRetainsKeys();
    void snapshotRemainsStableWhileSourceChanges();
    void chunkBoundariesAndLongKeysRemainExact();
    void pairedSetsPreserveIndependentSnapshots();
    void pairedSetsMatchIndependentReferences();
};

void TestCompactDecodeKeySet::matchesQStringSet()
{
    CompactDecodeKeySet compact;
    QSet<QString> reference;
    for (int i = 0; i < 40000; ++i) {
        QString key = QStringLiteral("%1|%2|CQ W1XYZ FN31|0")
                          .arg(i / 20, 6, 10, QChar('0')).arg(500 + i % 20);
        if (i % 173 == 0) key += QChar(0xd800);
        if (i % 397 == 0) key += QChar(0x20ac);
        compact.insert(key);
        reference.insert(key);
        QVERIFY(compact.contains(key));
        QString const missing = key + QChar(0);
        QCOMPARE(compact.contains(missing), reference.contains(missing));
    }
    QCOMPARE(compact.size(), reference.size());
    for (QString const& key : reference) QVERIFY(compact.contains(key));
    CompactDecodeKeySet copy;
    copy = reference;
    QCOMPARE(copy.size(), reference.size());
    for (QString const& key : reference) QVERIFY(copy.contains(key));
    compact.clear();
    QVERIFY(compact.isEmpty());
}

void TestCompactDecodeKeySet::snapshotRemainsStableWhileSourceChanges()
{
    CompactDecodeKeySet source;
    for (int i = 0; i < 10000; ++i)
        source.insert(QStringLiteral("old-%1").arg(i));
    CompactDecodeKeySet const snapshot = source;
    CompactDecodeKeySet assignedSnapshot;
    assignedSnapshot = source;
    bool snapshotValid = false;
    std::thread reader([&snapshot, &snapshotValid] {
        snapshotValid = snapshot.size() == 10000;
        for (int i = 0; i < 10000 && snapshotValid; ++i)
            snapshotValid = snapshot.contains(QStringLiteral("old-%1").arg(i));
        snapshotValid = snapshotValid && !snapshot.contains(QStringLiteral("new-entry"));
    });
    source.insert(QStringLiteral("new-entry"));
    source.clear();
    reader.join();
    QVERIFY(snapshotValid);
    QVERIFY(source.isEmpty());
    QCOMPARE(snapshot.size(), 10000);
    QCOMPARE(assignedSnapshot.size(), 10000);
    QVERIFY(assignedSnapshot.contains(QStringLiteral("old-9999")));
    QVERIFY(!assignedSnapshot.contains(QStringLiteral("new-entry")));
}

void TestCompactDecodeKeySet::chunkBoundariesAndLongKeysRemainExact()
{
    CompactDecodeKeySet keys;
    QSet<QString> reference;
    QRandomGenerator random(12345);
    for (int i = 0; i < 20000; ++i) {
        QString key;
        int const length = int(random.bounded(97u));
        for (int j = 0; j < length; ++j) {
            uint const choice = random.bounded(40u);
            ushort const unit = choice == 0 ? 0xd800
                : choice == 1 ? 0x20ac : ushort(random.bounded(128u));
            key.append(QChar(unit));
        }
        keys.insert(key);
        reference.insert(key);
    }
    // Exercise inline-buffer and storage-block boundaries for ASCII and UTF-16.
    for (int length : {126, 127, 128, 254, 255, 256, 257, 16381, 16382, 16383, 16384, 32763, 32764, 32765, 32766, 32767, 32768, 40000}) {
        QString const ascii = QString(length, QChar('A')) + QString::number(length);
        QString const unicode(length, QChar(0x20ac));
        keys.insert(ascii);
        keys.insert(unicode);
        keys.insert(ascii); // duplicate must not increase the count
        reference.insert(ascii);
        reference.insert(unicode);
    }
    QCOMPARE(keys.size(), reference.size());
    for (QString const& key : reference) QVERIFY(keys.contains(key));
    auto snapshot = keys;
    keys.insert(QStringLiteral("after-snapshot"));
    keys.clear();
    QVERIFY(keys.isEmpty());
    QCOMPARE(snapshot.size(), reference.size());
    QVERIFY(!snapshot.contains(QStringLiteral("after-snapshot")));
    for (QString const& key : reference) QVERIFY(snapshot.contains(key));
    keys = reference;
    QCOMPARE(keys.size(), reference.size());
    for (QString const& key : reference) QVERIFY(keys.contains(key));
}

void TestCompactDecodeKeySet::pairedSetsPreserveIndependentSnapshots()
{
    CompactDecodeKeySet left;
    CompactDecodeKeySet right;
    for (int i = 0; i < 10000; ++i) {
        QString const key = QStringLiteral("common-%1").arg(i);
        CompactDecodeKeySet::insertPair(left, key, right, key);
    }
    QCOMPARE(left.size(), 10000);
    QCOMPARE(right.size(), 10000);

    auto oldLeft = left;
    auto oldRight = right;
    CompactDecodeKeySet::insertPair(left, QStringLiteral("new"), right, QStringLiteral("new"));
    QVERIFY(left.contains(QStringLiteral("new")));
    QVERIFY(right.contains(QStringLiteral("new")));
    QVERIFY(!oldLeft.contains(QStringLiteral("new")));
    QVERIFY(!oldRight.contains(QStringLiteral("new")));

    CompactDecodeKeySet::insertPair(left, QStringLiteral("left-only"), right,
                                    QStringLiteral("right-only"));
    QVERIFY(left.contains(QStringLiteral("left-only")));
    QVERIFY(!left.contains(QStringLiteral("right-only")));
    QVERIFY(right.contains(QStringLiteral("right-only")));
    QVERIFY(!right.contains(QStringLiteral("left-only")));
    QString const longKey(40000, QChar(0x20ac));
    CompactDecodeKeySet::insertPair(left, longKey, right, longKey);
    QVERIFY(left.contains(longKey));
    QVERIFY(right.contains(longKey));
    right.clear();
    QVERIFY(right.isEmpty());
    QVERIFY(left.contains(longKey));
    QVERIFY(oldRight.contains(QStringLiteral("common-9999")));

    CompactDecodeKeySet::insertPair(left, QStringLiteral("alias-a"), left,
                                    QStringLiteral("alias-b"));
    QVERIFY(left.contains(QStringLiteral("alias-a")));
    QVERIFY(left.contains(QStringLiteral("alias-b")));
    CompactDecodeKeySet::insertPair(left, QString(), right, QStringLiteral("after-clear"));
    QVERIFY(right.contains(QStringLiteral("after-clear")));
    QCOMPARE(right.size(), 1);

    CompactDecodeKeySet overflowLeft;
    CompactDecodeKeySet overflowRight;
    CompactDecodeKeySet::insertPair(overflowLeft, longKey, overflowRight, longKey);
    auto overflowSnapshot = overflowLeft;
    CompactDecodeKeySet::insertPair(overflowLeft, QStringLiteral("later"),
                                    overflowRight, QStringLiteral("later"));
    QVERIFY(overflowSnapshot.contains(longKey));
    QVERIFY(!overflowSnapshot.contains(QStringLiteral("later")));
    QVERIFY(overflowRight.contains(longKey));

    CompactDecodeKeySet concurrentLeft;
    CompactDecodeKeySet concurrentRight;
    for (int i = 0; i < 2000; ++i) {
        QString const key = QStringLiteral("concurrent-%1").arg(i);
        CompactDecodeKeySet::insertPair(concurrentLeft, key, concurrentRight, key);
    }
    CompactDecodeKeySet const concurrentSnapshot = concurrentLeft;
    bool snapshotValid = true;
    std::thread reader([&] {
        for (int pass = 0; pass < 4 && snapshotValid; ++pass)
            for (int i = 0; i < 2000 && snapshotValid; ++i)
                snapshotValid = concurrentSnapshot.contains(QStringLiteral("concurrent-%1").arg(i));
        snapshotValid = snapshotValid && !concurrentSnapshot.contains(QStringLiteral("concurrent-2000"));
    });
    for (int i = 2000; i < 4000; ++i) {
        QString const key = QStringLiteral("concurrent-%1").arg(i);
        CompactDecodeKeySet::insertPair(concurrentLeft, key, concurrentRight, key);
    }
    reader.join();
    QVERIFY(snapshotValid);
    QCOMPARE(concurrentSnapshot.size(), 2000);
    QCOMPARE(concurrentLeft.size(), 4000);
    QCOMPARE(concurrentRight.size(), 4000);
}

void TestCompactDecodeKeySet::pairedSetsMatchIndependentReferences()
{
    struct Snapshot {
        CompactDecodeKeySet left;
        CompactDecodeKeySet right;
        QSet<QString> leftReference;
        QSet<QString> rightReference;
    };
    CompactDecodeKeySet left;
    CompactDecodeKeySet right;
    QSet<QString> leftReference;
    QSet<QString> rightReference;
    QRandomGenerator random(612803);
    std::vector<Snapshot> snapshots;
    auto makeKey = [](unsigned value) {
        QString key = QStringLiteral("key-%1").arg(value);
        if (value % 173 == 0) key += QChar(0xd800);
        if (value % 397 == 0) key += QChar(0x20ac);
        if (value % 1901 == 0) key += QString(33000, QChar('x'));
        return key;
    };
    for (int i = 0; i < 20000; ++i) {
        unsigned const op = random.bounded(100u);
        QString const first = makeKey(random.bounded(18000u) + 1);
        QString const second = op % 2 ? first : makeKey(random.bounded(18000u) + 1);
        if (op < 58) {
            CompactDecodeKeySet::insertPair(left, first, right, second);
            leftReference.insert(first);
            rightReference.insert(second);
        } else if (op < 68) {
            left.insert(first);
            leftReference.insert(first);
        } else if (op < 78) {
            right.insert(first);
            rightReference.insert(first);
        } else if (op < 80) {
            left.clear();
            leftReference.clear();
        } else if (op < 82) {
            right.clear();
            rightReference.clear();
        } else if (op < 84) {
            left = right;
            leftReference = rightReference;
        } else if (op < 86) {
            right = left;
            rightReference = leftReference;
        } else if (op < 88) {
            CompactDecodeKeySet::insertPair(left, first, left, second);
            leftReference.insert(first);
            leftReference.insert(second);
        } else if (op < 90) {
            snapshots.push_back({left, right, leftReference, rightReference});
            if (snapshots.size() > 12) snapshots.erase(snapshots.begin());
        } else if (op < 92) {
            CompactDecodeKeySet::insertPair(left, QString(), right, first);
            rightReference.insert(first);
        }
        QCOMPARE(left.size(), leftReference.size());
        QCOMPARE(right.size(), rightReference.size());
        QCOMPARE(left.contains(first), leftReference.contains(first));
        QCOMPARE(right.contains(first), rightReference.contains(first));
        QCOMPARE(left.contains(second), leftReference.contains(second));
        QCOMPARE(right.contains(second), rightReference.contains(second));
        if (i % 1000 == 0) {
            for (auto const &snapshot : snapshots) {
                QCOMPARE(snapshot.left.size(), snapshot.leftReference.size());
                QCOMPARE(snapshot.right.size(), snapshot.rightReference.size());
                for (auto const &key : snapshot.leftReference) QVERIFY(snapshot.left.contains(key));
                for (auto const &key : snapshot.rightReference) QVERIFY(snapshot.right.contains(key));
            }
        }
    }
}

void TestCompactDecodeKeySet::oldKeysSurviveRotationAndIndependentAppends()
{
    auto key = [](int i) {
        return QStringLiteral("%1|%2|CQ %3 FN31|0")
            .arg(i % 86400, 6, 10, QChar('0')).arg(500 + i % 20).arg(i);
    };
    CompactDecodeKeySet a, b;
    for (int i = 0; i < 24576; ++i)
        CompactDecodeKeySet::insertPair(a, key(i), b, key(i));
    QVERIFY(a.archivedCount() > 0);
    QVERIFY(a.size() - a.archivedCount() <= 8192);
    auto const snapshot = a;
    bool valid = true;
    std::thread reader([&] {
        for (int i = 0; i < 24576 && valid; ++i)
            valid = snapshot.contains(key(i)) && !snapshot.contains(key(i + 24576));
    });
    for (int i = 24576; i < 98304; ++i) {
        a.insert(key(i));
        b.insert(key(-i));
        a.insert(key(i % 24576));
    }
    reader.join();
    QVERIFY(valid);
    QCOMPARE(a.size(), 98304);
    QCOMPARE(b.size(), 98304);
    QVERIFY(a.size() - a.archivedCount() <= 8192);
    QVERIFY(b.size() - b.archivedCount() <= 8192);
    for (int i = 0; i < 98304; ++i) {
        QVERIFY(a.contains(key(i)));
        QCOMPARE(b.contains(key(i)), i < 24576);
        if (i >= 24576) {
            QVERIFY(!a.contains(key(-i)));
            QVERIFY(b.contains(key(-i)));
        }
    }
    a.clear();
    b.clear();
    QCOMPARE(snapshot.size(), 24576);
    QVERIFY(snapshot.contains(key(0)));
    QVERIFY(!snapshot.contains(key(50000)));
}

void TestCompactDecodeKeySet::longKeysTriggerByteLimit()
{
    CompactDecodeKeySet keys;
    QSet<QString> reference;
    for (int i = 0; i < 50; ++i) {
        QString key = QString(40000, QChar(0xd800)) + QChar(0) + QString::number(i);
        reference.insert(key);
        keys.insert(key);
    }
    QVERIFY(keys.archivedCount() > 0);
    for (auto const& key : reference) {
        QVERIFY(keys.contains(key));
        QVERIFY(!keys.contains(key + QChar(0)));
        keys.insert(key);
    }
    QCOMPARE(keys.size(), reference.size());
}

void TestCompactDecodeKeySet::borrowedKeysAreCopied()
{
    CompactDecodeKeySet keys;
    QChar units[] = {QChar('A'), QChar(0), QChar('B')};
    QString const original(units, 3);
    keys.insert(QString::fromRawData(units, 3));
    units[0] = QChar('X');
    QVERIFY(keys.contains(original));
    QVERIFY(!keys.contains(QString(units, 3)));
    keys.insert(QString());
    for (int i = 0; i < 9000; ++i) keys.insert(QString::number(i));
    QVERIFY(keys.archivedCount() > 0);
    QVERIFY(keys.contains(original));
    QVERIFY(keys.contains(QStringLiteral("")));
    QVERIFY(!keys.contains(QString(units, 3)));
}

void TestCompactDecodeKeySet::unwritableTempDirectoryRetainsKeys()
{
#ifdef Q_OS_UNIX
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QTemporaryFile invalidDirectory(directory.filePath("file-XXXXXX"));
    QVERIFY(invalidDirectory.open());
    auto const oldTemp = qgetenv("TMPDIR");
    qputenv("TMPDIR", invalidDirectory.fileName().toUtf8());
    auto restore = qScopeGuard([&] {
        if (oldTemp.isNull()) qunsetenv("TMPDIR");
        else qputenv("TMPDIR", oldTemp);
    });
    CompactDecodeKeySet keys;
    for (int i = 0; i < 16000; ++i) keys.insert(QString::number(i));
    QCOMPARE(keys.archivedCount(), 0);
    QCOMPARE(keys.size(), 16000);
    for (int i = 0; i < 16000; ++i) QVERIFY(keys.contains(QString::number(i)));
    qputenv("TMPDIR", directory.path().toUtf8());
    QStringList const before = QDir(directory.path()).entryList(QDir::Files);
    for (int i = 16000; i < 25000; ++i) keys.insert(QString::number(i));
    QVERIFY(keys.size() - keys.archivedCount() <= 8192);
    QCOMPARE(keys.size(), 25000);
    auto snapshot = keys;
    keys.clear();
    for (int i = 0; i < 25000; ++i) QVERIFY(snapshot.contains(QString::number(i)));
    snapshot.clear();
    QCOMPARE(QDir(directory.path()).entryList(QDir::Files), before);
#endif
}

QTEST_GUILESS_MAIN(TestCompactDecodeKeySet)
#include "test_compact_decode_key_set.moc"
