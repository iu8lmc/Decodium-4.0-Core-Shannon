// WinKeyer: i byte del protocollo K1EL.
#include "WinKeyer.h"
#include "CwProsign.h"

#include <QSerialPort>
#include <QSignalSpy>
#include <QTest>
#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
#include <QFile>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>
#endif

using namespace decodium::cw;

class TestWinKeyer : public QObject {
    Q_OBJECT

private slots:
    void bytes()
    {
        QCOMPARE(winkeyer::hostOpen(), QByteArray("\x00\x02", 2));
        QCOMPARE(winkeyer::hostClose(), QByteArray("\x00\x03", 2));
        QCOMPARE(winkeyer::speed(28), QByteArray("\x02\x1c", 2));
        QCOMPARE(winkeyer::speed(200), QByteArray("\x02\x63", 2));   // al massimo 99
        QCOMPARE(winkeyer::clearBuffer(), QByteArray("\x0a", 1));
        QCOMPARE(winkeyer::straightKey(true), QByteArray::fromHex("0b01"));
        QCOMPARE(winkeyer::straightKey(false), QByteArray::fromHex("0b00"));
        QCOMPARE(winkeyer::textBytes("cq test iu8lmc/p 5nn?"), QByteArray("CQ TEST IU8LMC/P 5NN?"));
        QCOMPARE(winkeyer::textBytes("&!;$_\"'"), QByteArray("&!;$_\"'"));
        // Quello che il WinKeyer non conosce non passa: niente comandi per sbaglio.
        QCOMPARE(winkeyer::textBytes(QString::fromUtf8("à\x01{B}")), QByteArray("B"));
    }

    void mergeOnlyForTheErrorProsign()
    {
        QCOMPARE(winkeyer::textBytes(QString(errorProsign)), QByteArray::fromHex("1b4848"));
        QCOMPARE(winkeyer::textBytes(QStringLiteral("HH")), QByteArray("HH"));
        QCOMPARE(winkeyer::textBytes(QStringLiteral("\x1bHH")), QByteArray("HH"));
    }

    void openMissingPort()
    {
        WinKeyer wk;
        QVERIFY(!wk.open("COM199"));
        QVERIFY(!wk.isOpen());
        QVERIFY(!wk.setStraightKey(true));
        QVERIFY(wk.setStraightKey(false));
    }

#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
    void manualContact_data()
    {
        QTest::addColumn<QString>("action");
        for (const auto* name : {"release", "stop", "close", "destruct", "fault"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void manualContact()
    {
        QFETCH(QString, action);
        const int fd = ::posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
        if (fd < 0)
            QSKIP("No pseudo-terminal available");
        QFile master;
        QVERIFY(master.open(fd, QIODevice::ReadWrite, QFile::AutoCloseHandle));
        QVERIFY(::grantpt(fd) == 0 && ::unlockpt(fd) == 0);
        const QString path = QString::fromLocal8Bit(::ptsname(fd));
        QVERIFY(!path.isEmpty());
        // Darwin discards unread PTY output on the last slave close. Keep
        // another descriptor alive to inspect the destructor's final bytes.
        QFile keepAlive(path);
        QVERIFY(keepAlive.open(QIODevice::ReadWrite));
        QByteArray wire;
        auto received = [&] {
            char bytes[128];
            ssize_t n;
            while ((n = ::read(fd, bytes, sizeof bytes)) > 0)
                wire.append(bytes, n);
            return wire;
        };
        QByteArray expected = winkeyer::hostOpen();
        {
            WinKeyer wk;
            QVERIFY(wk.open(path));
            QTRY_COMPARE(received(), expected);
            QVERIFY(!wk.setStraightKey(true)); // no host-open reply yet
            QCOMPARE(::write(fd, "\x1f", 1), 1);
            QTRY_COMPARE(wk.version(), 31);
            QVERIFY(wk.setStraightKey(true));
            QVERIFY(wk.setStraightKey(true));
            wk.send("MUST NOT BE SENT", 20);
            expected += winkeyer::straightKey(true);
            QTRY_COMPARE(received(), expected);
            if (action == "release") {
                QVERIFY(wk.setStraightKey(false));
                QVERIFY(wk.setStraightKey(false));
                wk.stop(); // may not flush the key-up away
            } else if (action == "stop") {
                wk.stop();
                QVERIFY(wk.setStraightKey(false));
            } else if (action == "close") {
                wk.close();
                wk.close();
            } else if (action == "fault") {
                QSignalSpy failures(&wk, &WinKeyer::failed);
                auto* port = wk.findChild<QSerialPort*>();
                QVERIFY(port);
                emit port->errorOccurred(QSerialPort::ResourceError);
                QTRY_COMPARE(failures.size(), 1);
                QVERIFY(!wk.isOpen());
            }
            expected += winkeyer::straightKey(false);
            if (action == "release" || action == "stop") {
                expected += winkeyer::clearBuffer();
                QTRY_COMPARE(received(), expected);
                wk.send("E", 0);
                QVERIFY(!wk.setStraightKey(true)); // text pending, no busy byte yet
                expected += "E ";
                QTRY_COMPARE(received(), expected);
            }
        }
        expected += winkeyer::hostClose();
        QTRY_COMPARE(received(), expected);
    }
#endif
};

QTEST_GUILESS_MAIN(TestWinKeyer)
#include "test_winkeyer.moc"
