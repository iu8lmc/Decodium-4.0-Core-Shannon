// SPDX-License-Identifier: GPL-3.0-or-later
#include "PacketDecoder.h"
#include "PacketController.h"
#include <QFile>
#include <QtEndian>
#include <QtTest>

using namespace decodium::packet;

class PacketDecoderTest final : public QObject {
    Q_OBJECT
private slots:
    void readsFiveIndependentFramesAcrossChunkSizes()
    {
        QFile file(QStringLiteral(DECODIUM_SOURCE_DIR "/tests/fixtures/packet/aprs-1200.s16le"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray bytes = file.readAll();
        QVERIFY(bytes.size() > 0 && bytes.size() % 2 == 0);
        QVector<short> samples(bytes.size() / 2);
        for (qsizetype i = 0; i < samples.size(); ++i)
            samples[i] = qFromLittleEndian<qint16>(reinterpret_cast<const uchar*>(bytes.constData() + i * 2));
        QStringList reference;
        for (const int block : {127, 4096, 32768}) {
            PacketDecoder decoder(12000, PacketDecoder::Afsk | PacketDecoder::Fsk | PacketDecoder::Bpsk);
            QVERIFY(decoder.available());
            QList<Frame> frames;
            for (qsizetype i = 0; i < samples.size(); i += block)
                frames.append(decoder.feed(samples.constData() + i, qMin<qsizetype>(block, samples.size() - i)));
            QStringList result;
            for (const auto& frame : frames)
                result << frame.source + QLatin1Char('>') + frame.destination + QLatin1Char(':') + QString::fromLatin1(frame.information);
            QCOMPARE(result.size(), 5);
            QVERIFY(result.at(0).startsWith(QStringLiteral("Q1TST-9>APRS:")));
            QVERIFY(result.at(1).startsWith(QStringLiteral("Q2ABC>APRS:")));
            QVERIFY(result.at(2).startsWith(QStringLiteral("Q1TST-9>APRS:")));
            QVERIFY(result.at(3).startsWith(QStringLiteral("Q4WX-13>APRS:")));
            QVERIFY(result.at(4).startsWith(QStringLiteral("Q3DIG-1>APRS:")));
            QVERIFY(frames.at(0).hasPosition);
            QVERIFY(qAbs(frames.at(0).latitude - 47.6208333333) < 0.00001);
            QVERIFY(qAbs(frames.at(0).longitude + 122.3416666667) < 0.00001);
            QCOMPARE(frames.at(0).symbolTable, QChar('/'));
            QCOMPARE(frames.at(0).symbol, QChar('>'));
            QCOMPARE(frames.at(2).addressee, QStringLiteral("Q5RX-7"));
            QVERIFY(frames.at(2).message.contains(QStringLiteral("Hello")));
            if (reference.isEmpty()) reference = result;
            else QCOMPARE(result, reference);
        }
    }

    void rejectsAnotherOwnerAndSilence()
    {
        PacketDecoder one(12000);
        QVERIFY(one.available());
        PacketDecoder two(12000);
        QVERIFY(!two.available());
        QVector<short> silence(12000 * 2, 0);
        QVERIFY(one.feed(silence.constData(), silence.size()).isEmpty());
    }

    void receivesSatelliteModes_data()
    {
        QTest::addColumn<QString>("fixture");
        QTest::addColumn<int>("rate");
        QTest::addColumn<int>("mode");
        QTest::addColumn<int>("expected");
        QTest::newRow("fsk-slow") << QStringLiteral("packet-sat-fsk.s16le") << 12000 << int(PacketDecoder::Fsk) << 4;
        QTest::newRow("fsk-fast") << QStringLiteral("packet-sat-fsk9600.s16le") << 48000 << int(PacketDecoder::Fsk) << 4;
        QTest::newRow("bpsk-slow") << QStringLiteral("packet-sat-bpsk.s16le") << 12000 << int(PacketDecoder::Bpsk) << 5;
        QTest::newRow("bpsk-fast") << QStringLiteral("packet-sat-bpsk9600.s16le") << 48000 << int(PacketDecoder::Bpsk) << 3;
    }

    void receivesSatelliteModes()
    {
        QFETCH(QString, fixture); QFETCH(int, rate); QFETCH(int, mode); QFETCH(int, expected);
        QFile file(QStringLiteral(DECODIUM_SOURCE_DIR "/tests/fixtures/packet/") + fixture);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray bytes = file.readAll();
        QVector<short> samples(bytes.size() / 2);
        for (qsizetype i = 0; i < samples.size(); ++i)
            samples[i] = qFromLittleEndian<qint16>(reinterpret_cast<const uchar*>(bytes.constData() + i * 2));
        PacketDecoder decoder(rate, mode, rate == 48000 ? 24000 : 4000);
        QVERIFY(decoder.available());
        QList<Frame> frames;
        for (qsizetype i = 0; i < samples.size(); i += 1024)
            frames.append(decoder.feed(samples.constData() + i, qMin<qsizetype>(1024, samples.size() - i)));
        for (const auto& frame : frames)
            qInfo() << frame.modulation << frame.baud << frame.source << frame.destination << frame.information;
        QCOMPARE(frames.size(), expected);
    }

    void controllerConsumesAudioOnlyWhenEnabled()
    {
        QFile file(QStringLiteral(DECODIUM_SOURCE_DIR "/tests/fixtures/packet/aprs-1200.s16le"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray bytes = file.readAll();
        QVector<short> samples(bytes.size() / 2);
        for (qsizetype i = 0; i < samples.size(); ++i)
            samples[i] = qFromLittleEndian<qint16>(reinterpret_cast<const uchar*>(bytes.constData() + i * 2));
        PacketController controller;
        controller.feed(samples, 12000);
        QVERIFY(controller.frames().isEmpty());
        controller.setActive(true);
        QVERIFY(controller.active());
        for (qsizetype i = 0; i < samples.size(); i += 1024)
            controller.feed(samples.mid(i, qMin<qsizetype>(1024, samples.size() - i)), 12000);
        QCOMPARE(controller.frames().size(), 5);
        QCOMPARE(controller.frames().first().toMap().value(QStringLiteral("source")).toString(), QStringLiteral("Q1TST-9"));
        QVERIFY(controller.frames().first().toMap().value(QStringLiteral("hasPosition")).toBool());
        QVERIFY(!controller.markers().isEmpty());
        controller.setActive(false);
        controller.clear();
        QVERIFY(controller.markers().isEmpty());
        controller.feed(samples, 12000);
        QVERIFY(controller.frames().isEmpty());
    }

    void repeatedFramesSurviveLargeInputBlocks()
    {
        QFile file(QStringLiteral(DECODIUM_SOURCE_DIR "/tests/fixtures/packet/aprs-1200.s16le"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray bytes = file.readAll();
        QVector<short> samples(bytes.size() / 2);
        for (qsizetype i = 0; i < samples.size(); ++i)
            samples[i] = qFromLittleEndian<qint16>(reinterpret_cast<const uchar*>(bytes.constData() + i * 2));
        QVector<short> repeated = samples;
        repeated.append(QVector<short>(12000 * 3, 0));
        repeated.append(samples);
        PacketDecoder decoder(12000, PacketDecoder::Afsk);
        QVERIFY(decoder.available());
        const auto frames = decoder.feed(repeated.constData(), repeated.size());
        QCOMPARE(frames.size(), 10);
    }
};
QTEST_GUILESS_MAIN(PacketDecoderTest)
#include "test_packet_decoder.moc"
