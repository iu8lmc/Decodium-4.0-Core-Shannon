// Tuner Genius XL (src/net/flex/TunerGeniusLink.h) provato contro un
// accordatore finto che parla il protocollo del costruttore.
#include "src/net/flex/TunerGeniusLink.h"
#include "tests/tunergenius_fake.h"

#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

using decodium::flex::TunerGeniusLink;

namespace {
constexpr quint16 kTestUdpPort = 47911;

bool waitFor(const std::function<bool()>& condition, int timeoutMs = 4000)
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < timeoutMs) {
        if (condition())
            return true;
        QTest::qWait(20);
    }
    return condition();
}
} // namespace

class TestTunerGenius : public QObject {
    Q_OBJECT

    QTemporaryDir m_settingsDir;

private slots:
    void initTestCase()
    {
        // Il ricordo dell'ultimo indirizzo non deve toccare le impostazioni vere.
        QCoreApplication::setOrganizationName(QStringLiteral("DecodiumTest"));
        QCoreApplication::setApplicationName(QStringLiteral("TunerGeniusTest"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
    }

    void init()
    {
        QSettings settings;
        settings.remove(QStringLiteral("TunerGenius"));
    }

    void announcementIsParsed()
    {
        const auto d = TunerGeniusLink::parseAnnouncement(
            "TunerGenius ip=192.168.1.193 v=1.1.8 serial=210387-1 nickname=Tuner_Genius_XL\n");
        QVERIFY(d.isValid());
        QCOMPARE(d.address, QStringLiteral("192.168.1.193"));
        QCOMPARE(d.version, QStringLiteral("1.1.8"));
        QCOMPARE(d.serial, QStringLiteral("210387-1"));
        QCOMPARE(d.nickname, QStringLiteral("Tuner Genius XL"));
        // Un annuncio di un'altra cosa non conta.
        QVERIFY(!TunerGeniusLink::parseAnnouncement("FLEX-6600 ip=1.2.3.4").isValid());
        QVERIFY(!TunerGeniusLink::parseAnnouncement("TunerGenius v=1.1.8").isValid());
    }

    void unitsAreConverted()
    {
        QVERIFY(qAbs(TunerGeniusLink::wattsFromDbm(40.0) - 10.0) < 1e-9);
        QVERIFY(qAbs(TunerGeniusLink::wattsFromDbm(30.0) - 1.0) < 1e-9);
        // -60 dB = nessun segnale; -20 dB di perdita di ritorno = SWR 1,22.
        QCOMPARE(TunerGeniusLink::swrFromReturnLoss(-60.0), 0.0);
        QCOMPARE(TunerGeniusLink::swrFromReturnLoss(3.0), 0.0);
        QVERIFY(qAbs(TunerGeniusLink::swrFromReturnLoss(-20.0) - 1.2222) < 0.001);
        QVERIFY(qAbs(TunerGeniusLink::swrFromReturnLoss(-9.54) - 2.0) < 0.01);
    }

    void connectsAndReadsStatus()
    {
        FakeTunerGenius fake;
        QVERIFY(fake.start());
        fake.operate = true;
        fake.fwdDbm = 40.0;           // 10 W
        fake.returnLossDb = -20.0;
        TunerGeniusLink link;
        link.setPorts(kTestUdpPort, fake.port);
        link.connectToAddress(QStringLiteral("127.0.0.1"));
        QVERIFY(waitFor([&] { return link.connected(); }));
        QVERIFY(waitFor([&] { return link.operate() && link.forwardWatts() > 9.0; }));
        QCOMPARE(link.version(), QStringLiteral("1.1.8"));
        QVERIFY(waitFor([&] { return link.nickname() == QStringLiteral("Tuner Genius XL"); }));
        QVERIFY(link.swrValid());
        QVERIFY(qAbs(link.swr() - 1.2222) < 0.01);
        QVERIFY(link.ptt());
        QCOMPARE(link.relayC1(), 80);
        QCOMPARE(link.relayL(), 120);
        QCOMPARE(link.relayC2(), 40);
        QCOMPARE(link.activeChannel(), 1);
        // L'indirizzo che ha funzionato si ricorda.
        QCOMPARE(link.lastAddress(), QStringLiteral("127.0.0.1"));
        // Senza potenza l'SWR non vale niente.
        fake.fwdDbm = -100.0;
        fake.returnLossDb = -60.0;
        QVERIFY(waitFor([&] { return !link.swrValid() && link.forwardWatts() == 0.0; }));
    }

    void operateBypassAndAutotuneReachTheTuner()
    {
        FakeTunerGenius fake;
        QVERIFY(fake.start());
        TunerGeniusLink link;
        link.setPorts(kTestUdpPort, fake.port);
        link.connectToAddress(QStringLiteral("127.0.0.1"));
        QVERIFY(waitFor([&] { return link.connected(); }));
        QVERIFY(!link.operate());

        link.setOperate(true);
        QVERIFY(link.operate());                       // si vede subito
        QVERIFY(waitFor([&] { return fake.operate; }));
        QVERIFY(fake.received.contains(QStringLiteral("operate set=1")));
        // Il ritorno dello stato non lo riporta indietro e lo conferma.
        QTest::qWait(1200);
        QVERIFY(link.operate());

        link.setBypass(true);
        QVERIFY(waitFor([&] { return fake.bypass; }));
        QVERIFY(fake.received.contains(QStringLiteral("bypass set=1")));
        QTest::qWait(1200);
        QVERIFY(link.bypass());
        link.setBypass(false);
        QVERIFY(waitFor([&] { return !fake.bypass; }));

        link.setOperate(false);
        QVERIFY(waitFor([&] { return !fake.operate; }));
        QVERIFY(fake.received.contains(QStringLiteral("operate set=0")));

        link.autotune();
        QVERIFY(waitFor([&] { return fake.received.contains(QStringLiteral("autotune")); }));
        QVERIFY(waitFor([&] { return link.tuning(); }));
        const int c1 = link.relayC1();
        QVERIFY(waitFor([&] { return !link.tuning() && link.relayC1() != c1; }, 3500));
    }

    void refusedCommandIsUndoneAndExplained()
    {
        FakeTunerGenius fake;
        QVERIFY(fake.start());
        TunerGeniusLink link;
        link.setPorts(kTestUdpPort, fake.port);
        link.connectToAddress(QStringLiteral("127.0.0.1"));
        QVERIFY(waitFor([&] { return link.connected(); }));
        fake.refuseNext = true;
        link.setOperate(true);
        QVERIFY(link.operate());                       // provvisorio
        QVERIFY(waitFor([&] { return !link.operate() && !link.error().isEmpty(); }));
        QVERIFY(link.error().contains(QStringLiteral("operate")));
        QVERIFY(!fake.operate);
        link.clearError();
        QVERIFY(link.error().isEmpty());
    }

    void messagesFromTheTunerAreShownAndCleared()
    {
        FakeTunerGenius fake;
        QVERIFY(fake.start());
        TunerGeniusLink link;
        link.setPorts(kTestUdpPort, fake.port);
        link.connectToAddress(QStringLiteral("127.0.0.1"));
        QVERIFY(waitFor([&] { return link.connected(); }));
        fake.sendMessage(QStringLiteral("High SWR"));
        QVERIFY(waitFor([&] { return link.message() == QStringLiteral("High SWR"); }));
        fake.sendMessage(QString());
        QVERIFY(waitFor([&] { return link.message().isEmpty(); }));
    }

    void anExternalConnectionThatAsksForACodeIsReportedNotRetried()
    {
        FakeTunerGenius fake;
        QVERIFY(fake.start());
        fake.askAuth = true;
        TunerGeniusLink link;
        link.setPorts(kTestUdpPort, fake.port);
        link.connectToAddress(QStringLiteral("127.0.0.1"));
        QVERIFY(waitFor([&] { return !link.error().isEmpty(); }));
        QVERIFY(!link.connected());
        // Con l'accordatore che non chiede piu' il codice ci si riesce solo a mano.
        fake.askAuth = false;
        QTest::qWait(300);
        QVERIFY(!link.connected());
        link.connectToAddress(QStringLiteral("127.0.0.1"));
        QVERIFY(waitFor([&] { return link.connected(); }));
        QVERIFY(link.error().isEmpty());
    }

    void commandsAreIgnoredWhenNotConnected()
    {
        TunerGeniusLink link;
        link.setOperate(true);
        link.setBypass(true);
        link.autotune();
        QVERIFY(!link.operate());
        QVERIFY(!link.bypass());
        QVERIFY(!link.connected());
    }

    void announcementTriggersConnection()
    {
        FakeTunerGenius fake;
        QVERIFY(fake.start());
        TunerGeniusLink link;
        link.setPorts(kTestUdpPort, fake.port);
        link.start();
        QVERIFY(link.searching());
        QVERIFY(!link.connected());
        // La radio vera manda l'annuncio una volta al secondo.
        QVERIFY(waitFor([&] {
            fake.announceTo(kTestUdpPort);
            return link.connected();
        }, 6000));
        QVERIFY(!link.searching());
        QCOMPARE(link.devices().size(), 1);
        QCOMPARE(link.devices().first().toMap().value(QStringLiteral("address")).toString(),
                 QStringLiteral("127.0.0.1"));
        // Stop: chiude tutto.
        link.stop();
        QVERIFY(!link.connected());
        QVERIFY(link.devices().isEmpty());
    }

    void lastAddressIsTriedAtStart()
    {
        FakeTunerGenius fake;
        QVERIFY(fake.start());
        {
            QSettings s;
            s.setValue(QStringLiteral("TunerGenius/lastAddress"), QStringLiteral("127.0.0.1"));
        }
        TunerGeniusLink link;
        link.setPorts(kTestUdpPort, fake.port);
        link.start();
        QVERIFY(waitFor([&] { return link.connected(); }));
        link.stop();
    }

    void reconnectsAfterTheTunerGoesAway()
    {
        auto fake = std::make_unique<FakeTunerGenius>();
        QVERIFY(fake->start());
        const quint16 port = fake->port;
        TunerGeniusLink link;
        link.setPorts(kTestUdpPort, port);
        link.start();
        link.connectToAddress(QStringLiteral("127.0.0.1"));
        QVERIFY(waitFor([&] { return link.connected(); }));
        fake.reset();                                   // l'accordatore si spegne
        QVERIFY(waitFor([&] { return !link.connected(); }));
        QVERIFY(link.searching());
        auto again = std::make_unique<FakeTunerGenius>();
        QVERIFY(again->start(port));                    // e si riaccende
        QVERIFY(waitFor([&] { return link.connected(); }, 9000));
        link.stop();
    }
};

QTEST_MAIN(TestTunerGenius)
#include "test_tunergenius.moc"
