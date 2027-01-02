// SPDX-License-Identifier: GPL-3.0-or-later
#include "MultiCwDecoder.h"
#include <QFile>
#include <QRandomGenerator>
#include <QtEndian>
#include <QtTest>
using namespace decodium::cw;
class MultiCwTest final : public QObject {
    Q_OBJECT
private slots:
    void readsFiveSimultaneousSignals()
    {
        QFile file(QStringLiteral(DECODIUM_SOURCE_DIR "/tests/fixtures/cw/multicw-5.s16le"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray bytes = file.readAll();
        QVector<short> samples(bytes.size() / 2);
        for (qsizetype i = 0; i < samples.size(); ++i)
            samples[i] = qFromLittleEndian<qint16>(reinterpret_cast<const uchar*>(bytes.constData() + 2*i));
        const QStringList expected{QStringLiteral("CQ CQ CQ DE Q1TST Q1TST PSE K"),
            QStringLiteral("Q1TST DE Q2ABC GM UR RST 599 599 NAME AL QTH NOWHERE HW? K"),
            QStringLiteral("CQ DE Q3XYZ Q3XYZ K"),
            QStringLiteral("Q3XYZ DE Q4KLM TNX FER CALL UR RST 579 579 OP ED BK"),
            QStringLiteral("TEST SIGNAL DE N0CALL K")};
        QStringList reference;
        for (int block : {127, 4096}) {
            MultiCwDecoder decoder(12000);
            QVERIFY(decoder.available());
            for (qsizetype i = 0; i < samples.size(); i += block)
                decoder.feed(samples.constData() + i, qMin<qsizetype>(block, samples.size() - i));
            QVector<short> tail(36000, 0); decoder.feed(tail.constData(), tail.size());
            const auto channels = decoder.channels();
            QCOMPARE(channels.size(), 5);
            QStringList result;
            const int frequencies[] = {500,800,1100,1450,1900};
            for (int i = 0; i < channels.size(); ++i) {
                QVERIFY(qAbs(channels.at(i).frequency - frequencies[i]) < 4);
                result << channels.at(i).text.trimmed();
            }
            for (int i = 0; i < 4; ++i) QCOMPARE(result.at(i), expected.at(i));
            QVERIFY(result.at(4).endsWith(expected.at(4)));
            if (reference.isEmpty()) reference = result; else QCOMPARE(result, reference);
        }
    }
    void silenceAndExclusiveOwnership()
    {
        MultiCwDecoder first(12000); QVERIFY(first.available());
        MultiCwDecoder second(12000); QVERIFY(!second.available());
        QVector<short> silence(12000 * 10, 0);
        first.feed(silence.constData(), silence.size());
        QVERIFY(first.channels().isEmpty());
    }
    void seededNoiseDoesNotCreateMessages()
    {
        MultiCwDecoder decoder(12000); QVERIFY(decoder.available());
        QRandomGenerator random(0x21907);
        QVector<short> noise(12000 * 20);
        for (auto& sample : noise) sample = short(int(random.bounded(6001U)) - 3000);
        for (int i = 0; i < noise.size(); i += 1024)
            decoder.feed(noise.constData() + i, qMin(1024, int(noise.size()) - i));
        QVERIFY2(decoder.channels().isEmpty(), "noise produced a CW message");
    }
};
QTEST_GUILESS_MAIN(MultiCwTest)
#include "test_multicw_decoder.moc"
