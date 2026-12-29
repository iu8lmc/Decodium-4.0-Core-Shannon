// Il manipolatore CW su porta seriale: la tavola del codice e i tempi.
//
// Manipolare davvero vuol dire una porta e una radio attaccata, e qui non ci
// sono; quello che si prova e' tutto il resto — che il codice sia quello giusto
// e che la durata di un messaggio torni con i conti che fa ogni operatore CW.
#include "CwKeyer.h"
#include "CwProsign.h"

#include <QSignalSpy>
#include <QTest>
#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
#include <QFile>
#include <fcntl.h>
#include <stdlib.h>
#endif

using decodium::cw::CwKeyer;
using decodium::cw::errorProsign;

class TestCwKeyer : public QObject {
    Q_OBJECT

private slots:
    void theCodeIsTheCode()
    {
        QCOMPARE(CwKeyer::morseOf('E'), QString("."));
        QCOMPARE(CwKeyer::morseOf('T'), QString("-"));
        QCOMPARE(CwKeyer::morseOf('K'), QString("-.-"));
        QCOMPARE(CwKeyer::morseOf('5'), QString("....."));
        QCOMPARE(CwKeyer::morseOf('/'), QString("-..-."));
        QCOMPARE(CwKeyer::morseOf('?'), QString("..--.."));
        QCOMPARE(CwKeyer::morseOf('&'), QString(".-..."));
        QCOMPARE(CwKeyer::morseOf('!'), QString("-.-.--"));
        QCOMPARE(CwKeyer::morseOf(';'), QString("-.-.-."));
        QCOMPARE(CwKeyer::morseOf('$'), QString("...-..-"));
        QCOMPARE(CwKeyer::morseOf('_'), QString("..--.-"));
        QCOMPARE(CwKeyer::morseOf('"'), QString(".-..-."));
        QCOMPARE(CwKeyer::morseOf('\''), QString(".----."));
        // Le minuscole valgono come le maiuscole.
        QCOMPARE(CwKeyer::morseOf('k'), CwKeyer::morseOf('K'));
        // Quello che non si sa mandare non si manda: niente, non un errore.
        QCOMPARE(CwKeyer::morseOf(QChar(0x00E8)), QString());   // e accentata
        QCOMPARE(CwKeyer::morseOf('#'), QString());
    }

    void errorProsignHasNoLetterGap()
    {
        QCOMPARE(CwKeyer::morseOf(errorProsign), QStringLiteral("........"));
        QCOMPARE(CwKeyer::millisFor(QString(errorProsign), 20), 15 * 60);
        QCOMPARE(CwKeyer::millisFor(QStringLiteral("HH"), 20), 17 * 60);
    }

    // PARIS a 20 parole al minuto dura tre secondi: e' la definizione stessa
    // della velocita' in CW, e se questo conto torna tornano tutti i tempi.
    void parisIsTheYardstick()
    {
        // La parola PARIS piu' lo spazio che la segue: 50 punti tondi.
        const int dot = 1200 / 20;
        QCOMPARE(CwKeyer::millisFor(QStringLiteral("PARIS "), 20), 50 * dot);
        // Dieci volte in un minuto, a 10 wpm; venti a 20.
        QCOMPARE(CwKeyer::millisFor(QStringLiteral("PARIS "), 10) * 10, 60000);
        QCOMPARE(CwKeyer::millisFor(QStringLiteral("PARIS "), 20) * 20, 60000);
    }

    void aSingleLetterLastsWhatItShould()
    {
        // La E a 24 wpm e' un punto solo: 50 millisecondi.
        QCOMPARE(CwKeyer::millisFor(QStringLiteral("E"), 24), 50);
        // La O sono tre linee e due silenzi: 3*3 + 2 = 11 punti.
        QCOMPARE(CwKeyer::millisFor(QStringLiteral("O"), 24), 11 * 50);
        // Due lettere hanno tre punti in mezzo.
        QCOMPARE(CwKeyer::millisFor(QStringLiteral("EE"), 24), (1 + 3 + 1) * 50);
        // Quello che non si manda non dura niente.
        QCOMPARE(CwKeyer::millisFor(QStringLiteral("#"), 24), 0);
        QCOMPARE(CwKeyer::millisFor(QString(), 24), 0);
    }

    void characterStartsUseMorseGapsAndCumulativeRounding()
    {
        QVector<decodium::cw::CharacterStart> starts;
        // At 18 WPM each unit lasts 66 2/3 ms. '#' has no Morse code.
        QCOMPARE(CwKeyer::millisFor("e#t e", 18, &starts), 1000);
        QCOMPARE(starts.size(), 3);
        QCOMPARE(starts[0].index, 0);
        QCOMPARE(starts[0].atMs, 0);
        QCOMPARE(starts[1].index, 2);
        QCOMPARE(starts[1].atMs, 267);
        QCOMPARE(starts[2].index, 4);
        QCOMPARE(starts[2].atMs, 933);
        QCOMPARE(CwKeyer::millisFor("#", 18, &starts), 0);
        QVERIFY(starts.isEmpty());
    }

    // Senza porta aperta non si manipola, e soprattutto non si pianta niente:
    // chi preme F1 con il manipolatore spento deve solo non vedere succedere
    // nulla.
    void withoutAPortNothingHappens()
    {
        CwKeyer keyer;
        QVERIFY(!keyer.isOpen());
        QVERIFY(!keyer.open(QString(), QStringLiteral("DTR")));
        keyer.send(QStringLiteral("CQ CQ DE IU8LMC"), 25);
        QVERIFY(!keyer.sending());
        QVERIFY(!keyer.setStraightKey(true));
        QVERIFY(keyer.setStraightKey(false));
        keyer.stop();
        keyer.close();
    }

#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
    void serialCharacterStartsIdentifyTheQueuedMessage()
    {
        const int fd = ::posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
        if (fd < 0)
            QSKIP("No pseudo-terminal available");
        QFile master;
        QVERIFY(master.open(fd, QIODevice::ReadWrite, QFile::AutoCloseHandle));
        QVERIFY(::grantpt(fd) == 0 && ::unlockpt(fd) == 0);
        CwKeyer keyer;
        QVERIFY(keyer.open(QString::fromLocal8Bit(::ptsname(fd)), "DTR"));
        QSignalSpy started(&keyer, &CwKeyer::charStarted);
        QSignalSpy finished(&keyer, &CwKeyer::finished);
        const auto first = keyer.send("a# t", 60);
        const auto second = keyer.send("e", 60);
        QVERIFY(first && second > first);
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 2000);
        QCOMPARE(started.size(), 3);
        QCOMPARE(started.at(0).at(0).toULongLong(), first);
        QCOMPARE(started.at(0).at(1).toInt(), 0);
        QCOMPARE(started.at(1).at(0).toULongLong(), first);
        QCOMPARE(started.at(1).at(1).toInt(), 3);
        QCOMPARE(started.at(2).at(0).toULongLong(), second);
        QCOMPARE(started.at(2).at(1).toInt(), 0);
    }

    void manualContact_data()
    {
        QTest::addColumn<QString>("line");
        QTest::newRow("DTR") << QStringLiteral("DTR");
        QTest::newRow("RTS") << QStringLiteral("RTS");
    }

    void manualContact()
    {
        QFETCH(QString, line);
        const int fd = ::posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
        if (fd < 0)
            QSKIP("No pseudo-terminal available");
        QFile master;
        QVERIFY(master.open(fd, QIODevice::ReadWrite, QFile::AutoCloseHandle));
        QVERIFY(::grantpt(fd) == 0 && ::unlockpt(fd) == 0);
        const QString path = QString::fromLocal8Bit(::ptsname(fd));
        QVERIFY(!path.isEmpty());
        CwKeyer keyer;
        QSignalSpy charSent(&keyer, &CwKeyer::charSent);
        QSignalSpy sent(&keyer, &CwKeyer::textSent);
        QSignalSpy finished(&keyer, &CwKeyer::finished);
        QSignalSpy failures(&keyer, &CwKeyer::failed);
        QVERIFY(keyer.open(path, line));
        keyer.send("TT", 5);
        QVERIFY(!keyer.setStraightKey(true)); // never queue behind text
        keyer.stop();
        if (keyer.setStraightKey(true)) {
            QVERIFY(keyer.setStraightKey(true));
            keyer.send("E", 60);
            QVERIFY(!keyer.sending());
            QVERIFY(keyer.setStraightKey(false));
            QVERIFY(keyer.setStraightKey(false));
            QVERIFY(keyer.setStraightKey(true));
            keyer.stop();
            QVERIFY(keyer.setStraightKey(true));
            keyer.close();
            QCOMPARE(failures.size(), 0);
        } else {
            // Some PTYs have no modem-control lines. A failed edge must
            // release the port, not report a successful key-down.
            QVERIFY(!keyer.isOpen());
            QTRY_COMPARE(failures.size(), 1);
        }
        QVERIFY(!keyer.setStraightKey(true));
        QVERIFY(keyer.setStraightKey(false));
        QCoreApplication::processEvents();
        QCOMPARE(charSent.size(), 0);
        QCOMPARE(sent.size(), 0);
        QCOMPARE(finished.size(), 0);
    }
#endif

    // Una porta che non esiste si rifiuta di aprirsi e lo dice, invece di far
    // finta di niente.
    void aPortThatIsNotThereSaysSo()
    {
        CwKeyer keyer;
        QSignalSpy failures(&keyer, &CwKeyer::failed);
        QVERIFY(!keyer.open(QStringLiteral("COM99"), QStringLiteral("DTR")));
        QVERIFY(!keyer.isOpen());
        // Il messaggio viene dal thread del manipolatore: arriva appena il
        // giro degli eventi glielo lascia passare.
        QVERIFY(failures.wait(3000));
        QVERIFY(failures.first().first().toString().contains(QStringLiteral("COM99")));
    }
};

QTEST_GUILESS_MAIN(TestCwKeyer)
#include "test_cw_keyer.moc"
