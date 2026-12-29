#include <QtTest>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include "src/app/DecodiumUpdateSupport.hpp"

class TestDecodiumUpdateSupport final : public QObject
{
    Q_OBJECT

private slots:
    void releaseVersionsAreComparedNumerically()
    {
        QVERIFY(decodium::update::isVersionNewer(
            QStringLiteral("1.0.560"), QStringLiteral("1.0.99")));
        QVERIFY(!decodium::update::isVersionNewer(
            QStringLiteral("1.0.559"), QStringLiteral("1.0.559")));
    }

    void primaryNewReleaseStopsTheFallback()
    {
        QCOMPARE(decodium::update::releaseCheckDecision(
                     QStringLiteral("1.0.560"), QStringLiteral("1.0.559"), true),
                 decodium::update::ReleaseCheckDecision::UseUpdate);
    }

    void primaryWithoutNewReleaseChecksTheFallback()
    {
        QCOMPARE(decodium::update::releaseCheckDecision(
                     QStringLiteral("1.0.559"), QStringLiteral("1.0.559"), true),
                 decodium::update::ReleaseCheckDecision::CheckFallback);
        QCOMPARE(decodium::update::releaseCheckDecision(
                     QString(), QStringLiteral("1.0.559"), true),
                 decodium::update::ReleaseCheckDecision::CheckFallback);
    }

    void secondaryWithoutNewReleaseCompletesTheCheck()
    {
        QCOMPARE(decodium::update::releaseCheckDecision(
                     QStringLiteral("1.0.559"), QStringLiteral("1.0.559"), false),
                 decodium::update::ReleaseCheckDecision::NoUpdate);
    }

    void linuxX86DoesNotSelectArmFirst()
    {
        const QStringList assets {
            QStringLiteral("decodium4-ft2-1.0.548-linux-aarch64.AppImage"),
            QStringLiteral("decodium4-ft2-1.0.548-linux-aarch64.AppImage.sha256.txt"),
            QStringLiteral("decodium4-ft2-1.0.548-linux-x86_64.AppImage")
        };
        QCOMPARE(decodium::update::bestAssetIndex(
                     assets, QStringLiteral("linux"), QStringLiteral("x86_64")), 2);
    }

    void linuxArmDoesNotSelectX86First()
    {
        const QStringList assets {
            QStringLiteral("decodium4-ft2-1.0.548-linux-x86_64.AppImage"),
            QStringLiteral("decodium4-ft2-1.0.548-linux-aarch64.AppImage")
        };
        QCOMPARE(decodium::update::bestAssetIndex(
                     assets, QStringLiteral("linux"), QStringLiteral("arm64")), 1);
    }

    void architectureSpecificPackageBeatsGenericPackage()
    {
        const QStringList assets {
            QStringLiteral("decodium4-ft2-linux.AppImage"),
            QStringLiteral("decodium4-ft2-linux-x86_64.AppImage")
        };
        QCOMPARE(decodium::update::bestAssetIndex(
                     assets, QStringLiteral("linux"), QStringLiteral("amd64")), 1);
    }

    void macArchitectureIsAlsoRespected_data()
    {
        QTest::addColumn<QStringList>("assets");
        QTest::addColumn<QString>("architecture");
        QTest::addColumn<int>("expectedIndex");

        const QString prefix = QStringLiteral("decodium4-ft2-1.0.1067-macos-");
        const QString arm = prefix + QStringLiteral("arm64.dmg");
        const QString intel = prefix + QStringLiteral("x86_64.dmg");
        const QString armHash = prefix + QStringLiteral("arm64-sha256.txt");
        const QString intelHash = prefix + QStringLiteral("x86_64-sha256.txt");
        const QStringList armFirst {armHash, arm, intelHash, intel};
        const QStringList intelFirst {intelHash, intel, armHash, arm};
        QTest::newRow("arm-first-arm") << armFirst << QStringLiteral("arm64") << 1;
        QTest::newRow("arm-first-intel") << armFirst << QStringLiteral("x86_64") << 3;
        QTest::newRow("intel-first-arm") << intelFirst << QStringLiteral("aarch64") << 3;
        QTest::newRow("intel-first-intel") << intelFirst << QStringLiteral("amd64") << 1;

        // A release may be partially uploaded while the other CPU is still building.
        QTest::newRow("missing-intel-dmg")
            << QStringList{intelHash, arm, armHash} << QStringLiteral("x86_64") << -1;
        QTest::newRow("missing-arm-dmg")
            << QStringList{armHash, intel, intelHash} << QStringLiteral("arm64") << -1;

        const QStringList sequoia {
            QStringLiteral("decodium4-ft2-1.0.1064-macos-sequoia-arm64.dmg"),
            QStringLiteral("decodium4-ft2-1.0.1064-macos-sequoia-x86_64.dmg")
        };
        QTest::newRow("legacy-sequoia-intel") << sequoia << QStringLiteral("x86_64") << 1;
        QTest::newRow("legacy-sequoia-arm") << sequoia << QStringLiteral("arm64") << 0;
        const QStringList historical {
            QStringLiteral("decodium4-ft2-1.0.1064-macos-ventura-x86_64.dmg"),
            QStringLiteral("decodium4-ft2-1.0.1064-macos-tahoe-arm64.dmg")
        };
        QTest::newRow("legacy-ventura-intel") << historical << QStringLiteral("x86_64") << 0;
        QTest::newRow("legacy-tahoe-arm") << historical << QStringLiteral("arm64") << 1;
        QTest::newRow("legacy-sonoma-intel")
            << QStringList{sequoia.first(), QStringLiteral("decodium4-ft2-1.0.1064-macos-sonoma-x86_64.dmg")}
            << QStringLiteral("x86_64") << 1;
    }

    void macArchitectureIsAlsoRespected()
    {
        QFETCH(QStringList, assets);
        QFETCH(QString, architecture);
        QFETCH(int, expectedIndex);
        QCOMPARE(decodium::update::bestAssetIndex(
                     assets, QStringLiteral("macos"), architecture, 26), expectedIndex);
    }

    void macDeploymentTargets()
    {
        const QString mac = QStringLiteral("macos");
        const QString intel = QStringLiteral("x86_64");
        const QString arm = QStringLiteral("arm64");
        const QStringList assets {
            QStringLiteral("decodium4-ft2-1.0.1067-macos-arm64.dmg"),
            QStringLiteral("decodium4-ft2-1.0.1067-macos-x86_64.dmg")
        };
        using decodium::update::bestAssetIndex;
        QCOMPARE(bestAssetIndex(assets, mac, intel, 12), -1);
        QCOMPARE(bestAssetIndex(assets, mac, intel, 13), 1);
        QCOMPARE(bestAssetIndex(assets, mac, intel, 14), 1);
        QCOMPARE(bestAssetIndex(assets, mac, arm, 14), -1);
        QCOMPARE(bestAssetIndex(assets, mac, arm, 15), 0);
        QCOMPARE(bestAssetIndex(assets, mac, arm, 27), 0);
        QCOMPARE(bestAssetIndex(assets, mac, QStringLiteral("unknown"), 26), -1);

        const QStringList previous {
            QStringLiteral("decodium-macos-tahoe-arm64.dmg"),
            QStringLiteral("decodium-macos-sequoia-x86_64.dmg"),
            QStringLiteral("decodium-macos-ventura-x86_64.dmg"),
            QStringLiteral("decodium-macos-sonoma-x86_64.dmg"),
            QStringLiteral("decodium-macos-sequoia-arm64.dmg")
        };
        QCOMPARE(bestAssetIndex(previous, mac, intel, 12), -1);
        QCOMPARE(bestAssetIndex(previous, mac, intel, 13), 2);
        QCOMPARE(bestAssetIndex(previous, mac, intel, 14), 3);
        QCOMPARE(bestAssetIndex(previous, mac, intel, 15), 1);
        QCOMPARE(bestAssetIndex(previous, mac, arm, 14), -1);
        QCOMPARE(bestAssetIndex(previous, mac, arm, 15), 4);
        QCOMPARE(bestAssetIndex(previous, mac, arm, 26), 0);
    }

    void macZipIsOnlyAvailableToTheLegacyUpdater()
    {
        const QString mac = QStringLiteral("macos");
        const QString intel = QStringLiteral("x86_64");
        const QString zip = QStringLiteral("decodium-macos-monterey-x86_64.zip");
        using decodium::update::assetMatchScore;
        QCOMPARE(assetMatchScore(zip, mac, intel, 12), 0);
        QCOMPARE(assetMatchScore(zip, mac, intel, 11, true), 0);
        QVERIFY(assetMatchScore(zip, mac, intel, 12, true) > 0);
        QCOMPARE(assetMatchScore(zip, mac, QStringLiteral("arm64"), 15, true), 0);
    }

    void windowsStillSelectsTheSetupExecutable()
    {
        const QStringList assets {
            QStringLiteral("Decodium-portable.exe"),
            QStringLiteral("Decodium_1.0.548_Setup_x64.exe")
        };
        QCOMPARE(decodium::update::bestAssetIndex(
                     assets, QStringLiteral("windows"), QStringLiteral("x86_64")), 1);
    }

    void unknownArchitectureRejectsTaggedPackages()
    {
        const QStringList assets {
            QStringLiteral("decodium-linux-aarch64.AppImage"),
            QStringLiteral("decodium-linux-x86_64.AppImage"),
            QStringLiteral("decodium-linux.AppImage")
        };
        QCOMPARE(decodium::update::bestAssetIndex(
                     assets, QStringLiteral("linux"), QStringLiteral("riscv64")), 2);
    }

    void appImageReplacementIsAtomicAndExecutable()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString target = directory.filePath(QStringLiteral("Decodium.AppImage"));

        QFile original(target);
        QVERIFY(original.open(QIODevice::WriteOnly));
        QCOMPARE(original.write("old-image"), qint64(9));
        original.close();

        QSaveFile update(target);
        update.setDirectWriteFallback(false);
        QVERIFY(update.open(QIODevice::WriteOnly));
        QCOMPARE(update.write("new-image"), qint64(9));

        const QFileDevice::Permissions permissions =
            QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
            | QFileDevice::ReadUser | QFileDevice::WriteUser | QFileDevice::ExeUser
            | QFileDevice::ReadGroup | QFileDevice::ExeGroup
            | QFileDevice::ReadOther | QFileDevice::ExeOther;
        QString error;
        QVERIFY2(decodium::update::commitAtomicFile(update, permissions, &error),
                 qPrintable(error));

        QFile installed(target);
        QVERIFY(installed.open(QIODevice::ReadOnly));
        QCOMPARE(installed.readAll(), QByteArray("new-image"));
    #ifdef Q_OS_UNIX
    // Il bit di esecuzione esiste su Unix. Su Windows QFileInfo lo deduce
    // dall'estensione, quindi un file .AppImage risulterebbe non eseguibile
    // e la prova fallirebbe per costruzione, non per un difetto.
    QVERIFY(QFileInfo(installed).permission(QFileDevice::ExeOwner));
#endif
    }
};

QTEST_MAIN(TestDecodiumUpdateSupport)
#include "test_decodium_update_support.moc"
