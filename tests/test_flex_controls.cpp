// FlexRadio nativo: i controlli del pannello (src/net/flex/FlexRadioControls.h)
// provati senza una radio: il sender raccoglie i comandi e fa da radio.
#include "src/net/flex/FlexRadioControls.h"

#include <QtTest>

using decodium::flex::FlexRadioControls;

namespace {

struct Bench {
    FlexRadioControls controls;
    QStringList commands;
    QList<FlexRadioControls::Reply> replies;
    int replyCode{0};   // la risposta che la radio finta da' al prossimo comando

    Bench()
    {
        controls.setSender([this](const QString& command, FlexRadioControls::Reply reply) {
            commands << command;
            if (reply)
                reply(replyCode, replyCode ? QStringLiteral("Invalid parameter") : QString());
        });
        QMap<QString, QString> slice;
        slice.insert(QStringLiteral("index_letter"), QStringLiteral("A"));
        slice.insert(QStringLiteral("nb"), QStringLiteral("0"));
        slice.insert(QStringLiteral("nb_level"), QStringLiteral("50"));
        slice.insert(QStringLiteral("agc_mode"), QStringLiteral("med"));
        slice.insert(QStringLiteral("RF_frequency"), QStringLiteral("14.100000"));
        slice.insert(QStringLiteral("filter_lo"), QStringLiteral("100"));
        slice.insert(QStringLiteral("filter_hi"), QStringLiteral("2800"));
        slice.insert(QStringLiteral("mode_list"), QStringLiteral("LSB,USB,DIGU"));
        slice.insert(QStringLiteral("ant_list"), QStringLiteral("ANT1,ANT2,XVTR"));
        slice.insert(QStringLiteral("tx_ant_list"), QStringLiteral("ANT1,ANT2"));
        controls.setSlice(0, slice);
    }

    // Su una macchina carica il timer dei comandi puo' scattare tardi.
    void settle()
    {
        QTest::qWait(120);
        QVERIFY(QTest::qWaitFor([this] { return !controls.hasPendingCommands(); }, 10000));
    }
};

} // namespace

class TestFlexControls : public QObject {
    Q_OBJECT

private slots:
    // I valori arrivano nel tipo giusto, e le liste restano testo.
    void stateIsTyped()
    {
        Bench b;
        const QVariantMap s = b.controls.slice();
        QCOMPARE(s.value(QStringLiteral("nb")).toInt(), 0);
        QCOMPARE(s.value(QStringLiteral("nb_level")).toInt(), 50);
        QCOMPARE(s.value(QStringLiteral("RF_frequency")).toDouble(), 14.1);
        QCOMPARE(s.value(QStringLiteral("agc_mode")).toString(), QStringLiteral("med"));
        QCOMPARE(s.value(QStringLiteral("ant_list")).toString(), QStringLiteral("ANT1,ANT2,XVTR"));
        QVERIFY(b.controls.available());
    }

    void toggleAndLevelAreSentOnePerCommand()
    {
        Bench b;
        QVERIFY(b.controls.setSliceOption(QStringLiteral("nb"), true));
        QVERIFY(b.controls.setSliceOption(QStringLiteral("nb_level"), 70));
        // Sul pannello vale subito...
        QCOMPARE(b.controls.slice().value(QStringLiteral("nb")).toInt(), 1);
        QCOMPARE(b.controls.slice().value(QStringLiteral("nb_level")).toInt(), 70);
        b.settle();
        // ...e alla radio va un parametro per comando.
        QVERIFY(b.commands.contains(QStringLiteral("slice set 0 nb=1")));
        QVERIFY(b.commands.contains(QStringLiteral("slice set 0 nb_level=70")));
    }

    void valuesStopAtTheLimits()
    {
        Bench b;
        QVERIFY(b.controls.setSliceOption(QStringLiteral("nb_level"), 150));
        QVERIFY(b.controls.setSliceOption(QStringLiteral("agc_threshold"), -4));
        QVERIFY(b.controls.setSliceOption(QStringLiteral("rit_freq"), -250000));
        b.settle();
        QVERIFY(b.commands.contains(QStringLiteral("slice set 0 nb_level=100")));
        QVERIFY(b.commands.contains(QStringLiteral("slice set 0 agc_threshold=0")));
        QVERIFY(b.commands.contains(QStringLiteral("slice set 0 rit_freq=-99999")));
    }

    // Quello che non e' in lista, o non e' un valore ammesso, non parte.
    void unknownNamesAndValuesAreRefused()
    {
        Bench b;
        QVERIFY(!b.controls.setSliceOption(QStringLiteral("tx"), 1));             // non e' un controllo
        QVERIFY(!b.controls.setSliceOption(QStringLiteral("dax"), 3));
        QVERIFY(!b.controls.setSliceOption(QStringLiteral("nb"), QStringLiteral("forse")));
        QVERIFY(!b.controls.setSliceOption(QStringLiteral("agc_mode"), QStringLiteral("turbo")));
        QVERIFY(!b.controls.setSliceOption(QStringLiteral("txant"), QStringLiteral("ANT9")));
        QVERIFY(!b.controls.setSliceOption(QStringLiteral("mode"), QStringLiteral("AM")));   // non e' in mode_list
        QVERIFY(!b.controls.setTransmitOption(QStringLiteral("mic_level"), 10));
        QVERIFY(!b.controls.setMixer(QStringLiteral("speaker"), QStringLiteral("gain"), 10));
        b.settle();
        QVERIFY2(b.commands.isEmpty(), qPrintable(b.commands.join(QLatin1Char('|'))));
    }

    void enumsAreMatchedWithoutCase()
    {
        Bench b;
        QVERIFY(b.controls.setSliceOption(QStringLiteral("agc_mode"), QStringLiteral("FAST")));
        QVERIFY(b.controls.setSliceOption(QStringLiteral("txant"), QStringLiteral("ant2")));
        QVERIFY(b.controls.setSliceOption(QStringLiteral("mode"), QStringLiteral("digu")));
        b.settle();
        QVERIFY(b.commands.contains(QStringLiteral("slice set 0 agc_mode=fast")));
        QVERIFY(b.commands.contains(QStringLiteral("slice set 0 txant=ANT2")));
        QVERIFY(b.commands.contains(QStringLiteral("slice set 0 mode=DIGU")));
    }

    // Un cursore trascinato manda l'ultimo valore, non uno per pixel.
    void aDraggedSliderSendsTheLastValue()
    {
        Bench b;
        for (int v = 1; v <= 40; ++v)
            QVERIFY(b.controls.setSliceOption(QStringLiteral("nr_level"), v));
        b.settle();
        int sent = 0;
        QString last;
        for (const QString& c : b.commands) {
            if (c.startsWith(QLatin1String("slice set 0 nr_level="))) {
                ++sent;
                last = c;
            }
        }
        QCOMPARE(sent, 1);
        QCOMPARE(last, QStringLiteral("slice set 0 nr_level=40"));
    }

    // La radio rifiuta: si torna a com'era e l'operatore legge perche'.
    void aRefusedCommandIsUndoneAndExplained()
    {
        Bench b;
        b.replyCode = 0x50000015;
        QVERIFY(b.controls.setSliceOption(QStringLiteral("nb_level"), 90));
        QVERIFY(b.controls.setSliceOption(QStringLiteral("nb_level"), 95));   // accorpati
        b.settle();
        QCOMPARE(b.controls.slice().value(QStringLiteral("nb_level")).toInt(), 50);
        QVERIFY(b.controls.lastError().contains(QStringLiteral("nb_level")));
        QVERIFY(b.controls.lastError().contains(QStringLiteral("50000015")));
        b.controls.clearError();
        QVERIFY(b.controls.lastError().isEmpty());
    }

    // L'eco della radio mentre si muove un cursore non lo riporta indietro.
    void theRadiosEchoDoesNotPullASliderBack()
    {
        Bench b;
        QVERIFY(b.controls.setSliceOption(QStringLiteral("nb_level"), 80));
        QMap<QString, QString> echo;
        echo.insert(QStringLiteral("nb_level"), QStringLiteral("50"));   // vecchio
        b.controls.applySliceUpdate(echo);
        QCOMPARE(b.controls.slice().value(QStringLiteral("nb_level")).toInt(), 80);
        QTest::qWait(650);
        // Dopo un po' e' la radio che comanda: se fuori da qui qualcuno lo cambia, si vede.
        echo.insert(QStringLiteral("nb_level"), QStringLiteral("33"));
        b.controls.applySliceUpdate(echo);
        QCOMPARE(b.controls.slice().value(QStringLiteral("nb_level")).toInt(), 33);
    }

    void filterIsOnePair()
    {
        Bench b;
        QVERIFY(b.controls.setSliceFilter(200, 2700));
        QVERIFY(!b.controls.setSliceFilter(1000, 1005));   // troppo stretto
        QCOMPARE(b.controls.slice().value(QStringLiteral("filter_lo")).toInt(), 200);
        QCOMPARE(b.controls.slice().value(QStringLiteral("filter_hi")).toInt(), 2700);
        b.settle();
        QVERIFY(b.commands.contains(QStringLiteral("filt 0 200 2700")));
        QCOMPARE(static_cast<int>(b.commands.count()), 1);
    }

    void transmitControls()
    {
        Bench b;
        QVERIFY(b.controls.setTransmitOption(QStringLiteral("rfpower"), 250));
        QVERIFY(b.controls.setTransmitOption(QStringLiteral("tunepower"), 12));
        QVERIFY(b.controls.setTransmitOption(QStringLiteral("compander"), false));
        QVERIFY(b.controls.setTransmitOption(QStringLiteral("speech_processor_enable"), 0));
        QVERIFY(b.controls.setTransmitOption(QStringLiteral("speech_processor_level"), 5));
        b.settle();
        QVERIFY(b.commands.contains(QStringLiteral("transmit set rfpower=100")));
        QVERIFY(b.commands.contains(QStringLiteral("transmit set tunepower=12")));
        QVERIFY(b.commands.contains(QStringLiteral("transmit set compander=0")));
        QVERIFY(b.commands.contains(QStringLiteral("transmit set speech_processor_enable=0")));
        QVERIFY(b.commands.contains(QStringLiteral("transmit set speech_processor_level=2")));
        QCOMPARE(b.controls.transmit().value(QStringLiteral("rfpower")).toInt(), 100);
    }

    void mixerAndTuner()
    {
        Bench b;
        QVERIFY(b.controls.setMixer(QStringLiteral("lineout"), QStringLiteral("gain"), 60));
        QVERIFY(b.controls.setMixer(QStringLiteral("headphone"), QStringLiteral("mute"), 1));
        QVERIFY(b.controls.setMixer(QStringLiteral("headphone"), QStringLiteral("mute"), 0));
        QVERIFY(!b.controls.setMixer(QStringLiteral("lineout"), QStringLiteral("balance"), 1));
        b.controls.atuStart();
        b.controls.atuBypass();
        b.settle();
        QVERIFY(b.commands.contains(QStringLiteral("mixer lineout gain 60")));
        QVERIFY(b.commands.contains(QStringLiteral("mixer headphone mute off")));
        QVERIFY(!b.commands.contains(QStringLiteral("mixer headphone mute on")));   // l'ultimo vince
        QVERIFY(b.commands.contains(QStringLiteral("atu start")));
        QVERIFY(b.commands.contains(QStringLiteral("atu bypass")));
    }

    void transmitProfiles()
    {
        Bench b;
        QMap<QString, QString> kvs;
        kvs.insert(QStringLiteral("list"), QStringLiteral("Default^Digitale FT8^SO2R_TX1^"));
        b.controls.applyStatus(QStringLiteral("profile tx"), kvs);
        QMap<QString, QString> cur;
        cur.insert(QStringLiteral("current"), QStringLiteral("Default"));
        b.controls.applyStatus(QStringLiteral("profile tx"), cur);
        QCOMPARE(b.controls.txProfiles(), (QStringList{QStringLiteral("Default"), QStringLiteral("Digitale FT8"),
                                                       QStringLiteral("SO2R_TX1")}));
        QCOMPARE(b.controls.txProfile(), QStringLiteral("Default"));
        QVERIFY(!b.controls.loadTxProfile(QStringLiteral("Non c'e'")));
        QVERIFY(b.controls.loadTxProfile(QStringLiteral("Digitale FT8")));
        QCOMPARE(b.controls.txProfile(), QStringLiteral("Digitale FT8"));
        QVERIFY(b.commands.contains(QStringLiteral("profile transmit load \"Digitale FT8\"")));
    }

    void radioAndAtuStatusAreKept()
    {
        Bench b;
        QMap<QString, QString> radio;
        radio.insert(QStringLiteral("lineout_gain"), QStringLiteral("60"));
        radio.insert(QStringLiteral("nickname"), QStringLiteral("Shack"));
        b.controls.applyStatus(QStringLiteral("radio"), radio);
        QMap<QString, QString> atu;
        atu.insert(QStringLiteral("status"), QStringLiteral("TUNE_SUCCESSFUL"));
        b.controls.applyStatus(QStringLiteral("atu"), atu);
        QMap<QString, QString> ignored;
        ignored.insert(QStringLiteral("level"), QStringLiteral("2"));
        b.controls.applyStatus(QStringLiteral("radio filter_sharpness"), ignored);
        QCOMPARE(b.controls.radio().value(QStringLiteral("lineout_gain")).toInt(), 60);
        QCOMPARE(b.controls.radio().value(QStringLiteral("nickname")).toString(), QStringLiteral("Shack"));
        QCOMPARE(b.controls.atu().value(QStringLiteral("status")).toString(), QStringLiteral("TUNE_SUCCESSFUL"));
        QVERIFY(!b.controls.radio().contains(QStringLiteral("level")));
    }

    // Un Power Genius XL come lo riferisce la radio: handle esadecimale e pochi campi.
    void amplifierStatusIsKept()
    {
        Bench b;
        QVERIFY(b.controls.amplifiers().isEmpty());
        QMap<QString, QString> amp;
        amp.insert(QStringLiteral("model"), QStringLiteral("PowerGeniusXL"));
        amp.insert(QStringLiteral("serial_num"), QStringLiteral("2-50/18-0005"));
        amp.insert(QStringLiteral("ip"), QStringLiteral("192.168.0.14"));
        amp.insert(QStringLiteral("ant"), QStringLiteral("ANT1:PORTA,ANT2:PORTB"));
        amp.insert(QStringLiteral("state"), QStringLiteral("STANDBY"));
        b.controls.applyStatus(QStringLiteral("amplifier 0x7BFE73CC"), amp);
        QVariantList list = b.controls.amplifiers();
        QCOMPARE(list.size(), 1);
        QVariantMap a = list.first().toMap();
        QCOMPARE(a.value(QStringLiteral("handle")).toString(), QStringLiteral("0x7BFE73CC"));
        QCOMPARE(a.value(QStringLiteral("model")).toString(), QStringLiteral("PowerGeniusXL"));
        QCOMPARE(a.value(QStringLiteral("serial")).toString(), QStringLiteral("2-50/18-0005"));
        QVERIFY(!a.value(QStringLiteral("operate")).toBool());

        const auto stateIs = [&b](const char* state) {
            QMap<QString, QString> u;
            u.insert(QStringLiteral("state"), QString::fromLatin1(state));
            b.controls.applyStatus(QStringLiteral("amplifier 0x7BFE73CC"), u);
            return b.controls.amplifiers().first().toMap();
        };
        a = stateIs("IDLE");
        QVERIFY(a.value(QStringLiteral("operate")).toBool());
        QVERIFY(!a.value(QStringLiteral("transmitting")).toBool());
        QCOMPARE(a.value(QStringLiteral("model")).toString(), QStringLiteral("PowerGeniusXL"));   // i campi si fondono
        a = stateIs("TRANSMIT_A");
        QVERIFY(a.value(QStringLiteral("operate")).toBool());
        QVERIFY(a.value(QStringLiteral("transmitting")).toBool());
        a = stateIs("FAULT");
        QVERIFY(a.value(QStringLiteral("fault")).toBool());
        a = stateIs("POWERUP");
        QVERIFY(a.value(QStringLiteral("starting")).toBool());
        a = stateIs("STANDBY");
        QVERIFY(!a.value(QStringLiteral("operate")).toBool());
        // Un secondo amplificatore ha il suo posto; uno stato senza campi non ne crea.
        b.controls.applyStatus(QStringLiteral("amplifier 0x11111111"), {});
        QCOMPARE(b.controls.amplifiers().size(), 1);
        // Una radio senza amplificatori, o lo stato di un'altra cosa, non ne mostra.
        Bench other;
        other.controls.applyStatus(QStringLiteral("radio"), amp);
        QVERIFY(other.controls.amplifiers().isEmpty());
    }

    void amplifierOperateIsSentShownAtOnceAndConfirmedByTheRadio()
    {
        Bench b;
        QMap<QString, QString> amp;
        amp.insert(QStringLiteral("model"), QStringLiteral("PowerGeniusXL"));
        amp.insert(QStringLiteral("state"), QStringLiteral("STANDBY"));
        b.controls.applyStatus(QStringLiteral("amplifier 0x7BFE73CC"), amp);
        QVERIFY(b.controls.setAmplifierOperate(QStringLiteral("0x7BFE73CC"), true));
        QVERIFY(b.commands.contains(QStringLiteral("amplifier set 0x7BFE73CC operate=1")));
        QVERIFY(b.controls.amplifiers().first().toMap().value(QStringLiteral("operate")).toBool());
        // Lo stato che torna subito (ancora quello vecchio) non lo riporta indietro...
        b.controls.applyStatus(QStringLiteral("amplifier 0x7BFE73CC"), amp);
        QVERIFY(b.controls.amplifiers().first().toMap().value(QStringLiteral("operate")).toBool());
        // ...quello nuovo lo conferma...
        QMap<QString, QString> idle;
        idle.insert(QStringLiteral("state"), QStringLiteral("IDLE"));
        b.controls.applyStatus(QStringLiteral("amplifier 0x7BFE73CC"), idle);
        QVERIFY(b.controls.amplifiers().first().toMap().value(QStringLiteral("operate")).toBool());
        // ...e standby si manda con operate=0.
        QVERIFY(b.controls.setAmplifierOperate(QStringLiteral("0x7BFE73CC"), false));
        QVERIFY(b.commands.contains(QStringLiteral("amplifier set 0x7BFE73CC operate=0")));
        QVERIFY(!b.controls.amplifiers().first().toMap().value(QStringLiteral("operate")).toBool());
    }

    // Se la radio non conferma, dopo lo scudo si torna a quello che dice lei.
    void amplifierWishExpiresWhenTheRadioDoesNotFollow()
    {
        Bench b;
        QMap<QString, QString> amp;
        amp.insert(QStringLiteral("state"), QStringLiteral("STANDBY"));
        b.controls.applyStatus(QStringLiteral("amplifier 0x7BFE73CC"), amp);
        QVERIFY(b.controls.setAmplifierOperate(QStringLiteral("0x7BFE73CC"), true));
        QVERIFY(b.controls.amplifiers().first().toMap().value(QStringLiteral("operate")).toBool());
        QTest::qWait(1700);
        QVERIFY(!b.controls.amplifiers().first().toMap().value(QStringLiteral("operate")).toBool());
    }

    void amplifierRefusalIsUndoneAndExplained()
    {
        Bench b;
        QMap<QString, QString> amp;
        amp.insert(QStringLiteral("state"), QStringLiteral("STANDBY"));
        b.controls.applyStatus(QStringLiteral("amplifier 0x7BFE73CC"), amp);
        b.replyCode = 0x500000A7;   // amplificatore non trovato
        QVERIFY(b.controls.setAmplifierOperate(QStringLiteral("0x7BFE73CC"), true));
        QVERIFY(!b.controls.amplifiers().first().toMap().value(QStringLiteral("operate")).toBool());
        QVERIFY(!b.controls.lastError().isEmpty());
    }

    void amplifierHandleIsCheckedBeforeItGoesInACommand()
    {
        Bench b;
        QMap<QString, QString> amp;
        amp.insert(QStringLiteral("state"), QStringLiteral("STANDBY"));
        b.controls.applyStatus(QStringLiteral("amplifier 0x7BFE73CC"), amp);
        b.controls.applyStatus(QStringLiteral("amplifier 0xZZ;slice"), amp);
        const int before = b.commands.size();
        QVERIFY(!b.controls.setAmplifierOperate(QStringLiteral("0x99999999"), true));   // sconosciuto
        QVERIFY(!b.controls.setAmplifierOperate(QStringLiteral("0xZZ;slice"), true));   // non esadecimale
        QCOMPARE(b.commands.size(), before);
    }

    // Il fattore dei meter: 1/128 per i dB, e dove la documentazione dice due
    // cose (volt, temperatura, SWR) vale quello che porta il valore nel suo intervallo.
    void meterScaling()
    {
        using C = FlexRadioControls;
        QCOMPARE(C::scaleMeter(static_cast<qint16>(128 * 10), QStringLiteral("dBm"), 0.0, 53.0), 10.0);
        QCOMPARE(C::scaleMeter(static_cast<qint16>(-128 * 20), QStringLiteral("dBFS"), -150.0, 20.0), -20.0);
        QVERIFY(std::abs(C::scaleMeter(static_cast<qint16>(std::lround(13.8 * 256)), QStringLiteral("Volts"), 10.5, 15.0) - 13.8) < 0.01);
        QVERIFY(std::abs(C::scaleMeter(static_cast<qint16>(std::lround(13.8 * 1024)), QStringLiteral("Volts"), 10.5, 15.0) - 13.8) < 0.01);
        QVERIFY(std::abs(C::scaleMeter(static_cast<qint16>(std::lround(38.5 * 64)), QStringLiteral("degC"), 0.0, 120.0) - 38.5) < 0.02);
        QVERIFY(std::abs(C::scaleMeter(static_cast<qint16>(std::lround(1.5 * 128)), QStringLiteral("SWR"), 1.0, 999.0) - 1.5) < 0.01);
    }

    void txMetersFromDefinitionsAndValues()
    {
        Bench b;
        b.controls.setMetersWanted(true);
        QMap<QString, QString> defs;
        const auto meter = [&defs](int id, const QString& src, const QString& name, const QString& unit, const QString& lo,
                                   const QString& hi) {
            const QString p = QString::number(id) + QLatin1Char('.');
            defs.insert(p + QStringLiteral("src"), src);
            defs.insert(p + QStringLiteral("nam"), name);
            defs.insert(p + QStringLiteral("unit"), unit);
            defs.insert(p + QStringLiteral("low"), lo);
            defs.insert(p + QStringLiteral("hi"), hi);
        };
        meter(6, QStringLiteral("TX-"), QStringLiteral("FWDPWR"), QStringLiteral("dBm"), QStringLiteral("0.0"), QStringLiteral("53.0"));
        meter(7, QStringLiteral("TX-"), QStringLiteral("REFPWR"), QStringLiteral("dBm"), QStringLiteral("0.0"), QStringLiteral("53.0"));
        meter(8, QStringLiteral("TX-"), QStringLiteral("SWR"), QStringLiteral("SWR"), QStringLiteral("1.0"), QStringLiteral("999.0"));
        meter(9, QStringLiteral("TX-"), QStringLiteral("PATEMP"), QStringLiteral("degC"), QStringLiteral("0.0"), QStringLiteral("120.0"));
        meter(4, QStringLiteral("RAD"), QStringLiteral("+13.8A"), QStringLiteral("Volts"), QStringLiteral("10.5"), QStringLiteral("15.0"));
        meter(19, QStringLiteral("TX-"), QStringLiteral("ALC"), QStringLiteral("dBFS"), QStringLiteral("-150.0"), QStringLiteral("20.0"));
        meter(20, QStringLiteral("COD-"), QStringLiteral("ALC"), QStringLiteral("dBFS"), QStringLiteral("-150.0"), QStringLiteral("20.0"));
        b.controls.applyMeterDefinitions(defs);
        QVERIFY(b.controls.meters().value(QStringLiteral("tx")).toBool());

        QHash<quint16, qint16> raw;
        raw.insert(6, static_cast<qint16>(128 * 50));      // 50 dBm = 100 W
        raw.insert(7, static_cast<qint16>(128 * 30));      // 30 dBm = 1 W
        raw.insert(8, static_cast<qint16>(std::lround(1.3 * 128)));
        raw.insert(9, static_cast<qint16>(std::lround(41.0 * 64)));
        raw.insert(4, static_cast<qint16>(std::lround(13.7 * 256)));
        raw.insert(19, static_cast<qint16>(-128 * 8));
        raw.insert(20, static_cast<qint16>(-128 * 90));    // l'ALC del codec non e' quello di trasmissione
        b.controls.applyMeterValues(raw);
        const QVariantMap m = b.controls.meters();
        QVERIFY(std::abs(m.value(QStringLiteral("fwdW")).toDouble() - 100.0) < 0.5);
        QVERIFY(std::abs(m.value(QStringLiteral("refW")).toDouble() - 1.0) < 0.05);
        QVERIFY(std::abs(m.value(QStringLiteral("swr")).toDouble() - 1.3) < 0.02);
        QVERIFY(std::abs(m.value(QStringLiteral("paTemp")).toDouble() - 41.0) < 0.1);
        QVERIFY(std::abs(m.value(QStringLiteral("supplyV")).toDouble() - 13.7) < 0.05);
        QVERIFY(std::abs(m.value(QStringLiteral("alc")).toDouble() + 8.0) < 0.05);
    }

    void resetClearsEverything()
    {
        Bench b;
        QVERIFY(b.controls.setTransmitOption(QStringLiteral("rfpower"), 40));
        b.controls.reset();
        QVERIFY(!b.controls.available());
        QVERIFY(b.controls.slice().isEmpty());
        QVERIFY(b.controls.transmit().isEmpty());
        QVERIFY(!b.controls.setSliceOption(QStringLiteral("nb"), 1));   // senza slice non si comanda
        b.settle();
        QVERIFY(b.commands.isEmpty());   // il comando in coda non parte dopo il reset
    }
};

QTEST_MAIN(TestFlexControls)
#include "test_flex_controls.moc"
