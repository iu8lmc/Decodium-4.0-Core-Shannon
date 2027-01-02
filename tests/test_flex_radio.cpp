// FlexRadio nativo (src/net/flex): pacchetti VITA-49, annunci, righe di stato,
// conversione 24/12 kHz, e il dialogo intero con una radio finta che parla
// l'API SmartSDR come una FLEX-6000.
//
// Non prova che una radio vera si comporti cosi'. Prova che Decodium si
// comporta come deve con una radio che si comporta cosi': i comandi giusti
// nell'ordine giusto, l'audio DAX nel formato e al ritmo giusti, alla porta
// giusta (4991, non 4992).
#include "src/net/flex/FlexApiClient.h"
#include "src/net/flex/FlexAudio.h"
#include "src/net/flex/FlexDiscovery.h"
#include "src/net/flex/FlexRadioLink.h"
#include "src/net/flex/FlexTrace.h"
#include "src/net/flex/FlexVita.h"
#include "src/net/flex/FlexVitaStream.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QMutex>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QNetworkDatagram>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUdpSocket>
#include <QtEndian>
#include <QtTest>

#include <cmath>
#include <cstring>

using namespace decodium::flex;

namespace {

constexpr double kPi = 3.14159265358979323846;

// Ampiezza di un tono alla frequenza data (Goertzel), su segnale reale.
double toneAmplitude(const std::vector<float>& x, double freq, double rate, size_t skip = 0)
{
    if (x.size() <= skip + 16)
        return 0.0;
    const double w = 2.0 * kPi * freq / rate;
    const double c = 2.0 * std::cos(w);
    double s1 = 0.0, s2 = 0.0;
    const size_t n = x.size() - skip;
    for (size_t i = skip; i < x.size(); ++i) {
        const double s0 = x[i] + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    const double power = s1 * s1 + s2 * s2 - c * s1 * s2;
    return 2.0 * std::sqrt(std::max(0.0, power)) / static_cast<double>(n);
}

std::vector<float> tone(double freq, double rate, size_t count, double amplitude = 1.0)
{
    std::vector<float> out(count);
    for (size_t i = 0; i < count; ++i)
        out[i] = static_cast<float>(amplitude * std::sin(2.0 * kPi * freq * static_cast<double>(i) / rate));
    return out;
}

// Una radio finta: API su TCP, dati su UDP 4991.
class FakeFlex : public QObject {
public:
    QMutex mutex;   // commands, txPackets, txArrivalMs, clientUdpPort: letti dal thread del test
    // Figli di this: con moveToThread si spostano insieme.
    QTcpServer server {this};
    QTcpSocket* client {nullptr};
    QUdpSocket data {this};
    QStringList commands;
    quint16 clientUdpPort {0};
    QList<QByteArray> txPackets;
    QList<qint64> txArrivalMs;
    QElapsedTimer clock;
    static constexpr quint32 kRxStream = 0x04000008;
    static constexpr quint32 kTxStream = 0x84000000;
    // Un altro programma DAX sulla stessa stazione (SmartSDR DAX), come sulla
    // FLEX-8600 della prima prova: ascolta il canale 1 e ha la trasmissione DAX.
    static constexpr quint32 kForeignRx = 0x04000007;
    static constexpr quint32 kForeignTx = 0x84000001;
    bool foreignDax {false};
    // ...e toglie il canale DAX alla slice 80 ms dopo ogni volta che lo si rimette.
    bool fightSliceDax {false};
    // Come la radio vera (FLEX-8600, cambio da 20 a 80 m): una frequenza fuori dal
    // panadapter, senza autopan, stacca la slice e la frequenza non viene piu'
    // riportata. Con autopan il panadapter segue e la frequenza viene riportata.
    double panCenterMhz {14.074};
    double panHalfWidthMhz {0.1};
    // ...oppure la radio non riporta mai la frequenza dopo una sintonia.
    bool silentTune {false};
    // Quanti "xmit 0" la radio non esegue, e chi dice che trasmette dopo.
    int ignoreXmitOff {0};
    QString afterIgnored;

    bool start()
    {
        clock.start();
        if (!server.listen(QHostAddress::LocalHost, 0))
            return false;
        if (!data.bind(QHostAddress::LocalHost, FlexVitaStream::kVitaDataPort))
            return false;
        connect(&server, &QTcpServer::newConnection, this, [this] {
            client = server.nextPendingConnection();
            connect(client, &QTcpSocket::readyRead, this, [this] { onCommands(); });
            send(QStringLiteral("V1.4.0.0"));
            send(QStringLiteral("H1234ABCD"));
        });
        connect(&data, &QUdpSocket::readyRead, this, [this] {
            while (data.hasPendingDatagrams()) {
                const QByteArray d = data.receiveDatagram().data();
                QMutexLocker lock(&mutex);
                txPackets.append(d);
                txArrivalMs.append(clock.elapsed());
            }
        });
        return true;
    }

    void send(const QString& line)
    {
        if (client)
            client->write((line + QLatin1Char('\n')).toUtf8());
    }

    void onCommands()
    {
        while (client->canReadLine()) {
            const QString line = QString::fromUtf8(client->readLine()).trimmed();
            const int bar = line.indexOf(QLatin1Char('|'));
            if (!line.startsWith(QLatin1Char('C')) || bar < 0)
                continue;
            const QString seq = line.mid(1, bar - 1);
            const QString cmd = line.mid(bar + 1);
            if (cmd != QLatin1String("ping")) {
                QMutexLocker lock(&mutex);
                commands.append(cmd);
            }
            QString body;
            if (cmd.startsWith(QLatin1String("client udpport "))) {
                QMutexLocker lock(&mutex);
                clientUdpPort = static_cast<quint16>(cmd.mid(15).toUInt());
            } else if (cmd == QLatin1String("sub client all")) {
                // Una stazione GUI gia' collegata: Decodium deve legarsi a lei.
                send(QStringLiteral("S0|client 0x11112222 connected local_ptt=1 client_id=AAAA-BBBB program=SmartSDR-Win station=Shack"));
            } else if (cmd == QLatin1String("sub slice all")) {
                send(QStringLiteral("S11112222|slice 0 in_use=1 RF_frequency=14.074000 mode=DIGU index_letter=A dax=1 tx=1 active=1"));
            } else if (cmd == QLatin1String("sub tx all")) {
                // Con SmartSDR DAX aperto la sorgente di trasmissione e' gia' DAX.
                send(QStringLiteral("S0|transmit freq=14.074000 dax=%1 mox=0").arg(foreignDax ? 1 : 0));
            } else if (cmd == QLatin1String("sub audio_stream all") && foreignDax) {
                send(QStringLiteral("S0|stream 0x%1 type=dax_rx dax_channel=1 slice=A client_handle=0x693FFEBF gain=43")
                         .arg(kForeignRx, 8, 16, QLatin1Char('0')));
                send(QStringLiteral("S0|stream 0x%1 type=dax_tx client_handle=0x693FFEBF tx=1")
                         .arg(kForeignTx, 8, 16, QLatin1Char('0')));
            } else if (cmd == QLatin1String("sub meter all")) {
                send(QStringLiteral("S0|meter 7.src=SLC#7.num=0#7.nam=LEVEL#7.low=-150.0#7.hi=20.0#7.desc=Signal strength#7.unit=dBm#"));
            } else if (cmd.startsWith(QLatin1String("stream create type=dax_rx"))) {
                // La radio vera risponde in esadecimale senza "0x" ne' zeri
                // davanti: "R14|0|4000009".
                body = QString::number(kRxStream, 16);
                send(QStringLiteral("S1234ABCD|stream 0x%1 type=dax_rx dax_channel=1 client_handle=0x1234ABCD")
                         .arg(kRxStream, 8, 16, QLatin1Char('0')));
                if (fightSliceDax)
                    takeSliceDaxAway();
            } else if (cmd == QLatin1String("stream create type=dax_tx")) {
                // Lo stato del flusso arriva prima della risposta, con tx=0.
                send(QStringLiteral("S1234ABCD|stream 0x%1 type=dax_tx client_handle=0x1234ABCD tx=0")
                         .arg(kTxStream, 8, 16, QLatin1Char('0')));
                body = QString::number(kTxStream, 16);
            } else if (cmd.startsWith(QLatin1String("stream set 0x")) && cmd.endsWith(QLatin1String(" tx=1"))) {
                // Un flusso solo trasmette: chi lo prende lo toglie agli altri.
                const quint32 id = cmd.section(QLatin1Char(' '), 2, 2).mid(2).toUInt(nullptr, 16);
                const bool ours = id == kTxStream;
                send(QStringLiteral("S0|stream 0x%1 type=dax_tx client_handle=%2 tx=1")
                         .arg(id, 8, 16, QLatin1Char('0'))
                         .arg(ours ? QStringLiteral("0x1234ABCD") : QStringLiteral("0x693FFEBF")));
                if (foreignDax)
                    send(QStringLiteral("S0|stream 0x%1 type=dax_tx client_handle=%2 tx=0")
                             .arg(ours ? kForeignTx : kTxStream, 8, 16, QLatin1Char('0'))
                             .arg(ours ? QStringLiteral("0x693FFEBF") : QStringLiteral("0x1234ABCD")));
            } else if (cmd == QLatin1String("slice set 0 dax=1")) {
                send(QStringLiteral("S0|slice 0 dax=1 dax_clients=2"));
                if (fightSliceDax)
                    takeSliceDaxAway();
            } else if (cmd.startsWith(QLatin1String("slice tune 0 "))) {
                const double mhz = cmd.section(QLatin1Char(' '), 3, 3).toDouble();
                const bool autopan = cmd.endsWith(QLatin1String("autopan=1"));
                if (silentTune || (std::abs(mhz - panCenterMhz) > panHalfWidthMhz && !autopan)) {
                    send(QStringLiteral("S1234ABCD|slice 0 detached=1"));
                } else {
                    if (autopan)
                        panCenterMhz = mhz;
                    send(QStringLiteral("S1234ABCD|slice 0 RF_frequency=%1").arg(cmd.section(QLatin1Char(' '), 3, 3)));
                }
            } else if (cmd == QLatin1String("xmit 1")) {
                send(QStringLiteral("S0|interlock tx_client_handle=0x1234ABCD state=TRANSMITTING source=SW"));
            } else if (cmd == QLatin1String("xmit 0")) {
                if (ignoreXmitOff > 0) {
                    --ignoreXmitOff;
                    if (!afterIgnored.isEmpty()) send(afterIgnored);
                } else {
                    send(QStringLiteral("S0|interlock state=READY"));
                }
            }
            send(QStringLiteral("R%1|0|%2").arg(seq, body));
        }
    }

    void takeSliceDaxAway()
    {
        QTimer::singleShot(80, this, [this] { send(QStringLiteral("S0|slice 0 dax=0 dax_clients=0")); });
    }

    // Pacchetti DAX di ricezione verso il client, come li manda la radio.
    void sendRxAudio(double freq, int packets)
    {
        quint8 count = 0;
        size_t sample = 0;
        for (int p = 0; p < packets; ++p) {
            QByteArray payload(128 * 8, '\0');
            auto* out = reinterpret_cast<uchar*>(payload.data());
            for (int i = 0; i < 128; ++i, ++sample) {
                const float v = static_cast<float>(0.25 * std::sin(2.0 * kPi * freq * static_cast<double>(sample) / 24000.0));
                quint32 bits;
                std::memcpy(&bits, &v, sizeof bits);
                qToBigEndian<quint32>(bits, out + i * 8);
                qToBigEndian<quint32>(bits, out + i * 8 + 4);
            }
            const QByteArray packet = buildFlexDataPacket(VitaPacketType::IfDataWithStream, kRxStream,
                                                          FlexClass::DaxAudio, payload.constData(),
                                                          payload.size(), count, sample - 128);
            count = static_cast<quint8>((count + 1) & 0x0F);
            data.writeDatagram(packet, QHostAddress::LocalHost, clientUdpPort);
        }
    }
};

// La radio finta nel suo thread: la radio vera risponde mentre Decodium aspetta
// bloccato (all'uscita), e nello stesso thread del test non potrebbe.
class FakeFlexHost {
public:
    FakeFlexHost() { m_thread.start(); m_fake = new FakeFlex; m_fake->moveToThread(&m_thread); }
    ~FakeFlexHost()
    {
        QMetaObject::invokeMethod(m_fake, [f = m_fake] { delete f; }, Qt::BlockingQueuedConnection);
        m_thread.quit();
        m_thread.wait();
    }
    bool start()
    {
        bool ok = false;
        QMetaObject::invokeMethod(m_fake, [this, &ok] { ok = m_fake->start(); m_port = m_fake->server.serverPort(); },
                                  Qt::BlockingQueuedConnection);
        return ok;
    }
    quint16 apiPort() const { return m_port; }
    void imitateSmartSdrDax(bool fightOverTheSlice)
    {
        QMetaObject::invokeMethod(m_fake, [this, fightOverTheSlice] {
            m_fake->foreignDax = true;
            m_fake->fightSliceDax = fightOverTheSlice;
        }, Qt::BlockingQueuedConnection);
    }
    void sendStatus(const QString& line)
    {
        QMetaObject::invokeMethod(m_fake, [this, line] { m_fake->send(line); }, Qt::BlockingQueuedConnection);
    }
    void ignoreReleases(int count, const QString& status)
    {
        QMetaObject::invokeMethod(m_fake, [this, count, status] {
            m_fake->ignoreXmitOff = count;
            m_fake->afterIgnored = status;
        }, Qt::BlockingQueuedConnection);
    }
    void setSilentTune(bool on)
    {
        QMetaObject::invokeMethod(m_fake, [this, on] { m_fake->silentTune = on; }, Qt::BlockingQueuedConnection);
    }
    QStringList commands() const { QMutexLocker lock(&m_fake->mutex); return m_fake->commands; }
    quint16 clientUdpPort() const { QMutexLocker lock(&m_fake->mutex); return m_fake->clientUdpPort; }
    QList<QByteArray> txPackets() const { QMutexLocker lock(&m_fake->mutex); return m_fake->txPackets; }
    QList<qint64> txArrivalMs() const { QMutexLocker lock(&m_fake->mutex); return m_fake->txArrivalMs; }
    void sendRxAudio(double freq, int packets)
    {
        QMetaObject::invokeMethod(m_fake, [this, freq, packets] { m_fake->sendRxAudio(freq, packets); },
                                  Qt::BlockingQueuedConnection);
    }

private:
    QThread m_thread;
    FakeFlex* m_fake {nullptr};
    quint16 m_port {0};
};

} // namespace

class TestFlexRadio : public QObject {
    Q_OBJECT

    QTemporaryDir m_settingsDir;

private slots:
    void initTestCase()
    {
        // What a previous run has saved (the DAX level, the last radio) must not count.
        QVERIFY(m_settingsDir.isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("DecodiumTest"));
        QCoreApplication::setApplicationName(QStringLiteral("FlexRadioTest"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
    }

    void init()
    {
        QSettings().clear();
    }

    void transmitPacketHasTheShapeNdaxSends()
    {
        // nDAX (kc2g-flex-tools): 0x18, 0xD0|contatore, dimensione in parole =
        // carico/4 + 7, flusso, class ID 0x00001C2D534C03E3, tre parole a zero.
        std::vector<float> mono(128);
        for (int i = 0; i < 128; ++i)
            mono[static_cast<size_t>(i)] = static_cast<float>(i) / 256.0f;
        const QByteArray p = FlexTxPacer::buildPacket(0x84000001u, mono.data(), 5, 256);
        QCOMPARE(p.size(), 28 + 1024);
        const auto* b = reinterpret_cast<const uchar*>(p.constData());
        QCOMPARE(int(b[0]), 0x18);
        QCOMPARE(int(b[1]), 0xD5);
        QCOMPARE(qFromBigEndian<quint16>(b + 2), quint16(1024 / 4 + 7));
        QCOMPARE(qFromBigEndian<quint32>(b + 4), 0x84000001u);
        QCOMPARE(qFromBigEndian<quint32>(b + 8), 0x00001C2Du);
        QCOMPARE(qFromBigEndian<quint32>(b + 12), 0x534C03E3u);

        VitaPacket parsed;
        QVERIFY(parseVitaPacket(p, parsed));
        QCOMPARE(int(parsed.type), int(VitaPacketType::IfDataWithStream));
        QCOMPARE(int(parsed.classId.flexClass()), int(FlexClass::DaxAudio));
        QCOMPARE(parsed.payloadBytes, 1024);
        QCOMPARE(parsed.fractionalTimestamp, quint64(256));
        std::vector<float> back;
        QVERIFY(FlexVitaStream::decodeAudio(parsed, back));
        QCOMPARE(back.size(), size_t(128));
        for (int i = 0; i < 128; ++i)
            QCOMPARE(back[static_cast<size_t>(i)], mono[static_cast<size_t>(i)]);
    }

    void reducedBandwidthAudioIsInt16Mono()
    {
        QByteArray payload(4, '\0');
        qToBigEndian<qint16>(16384, reinterpret_cast<uchar*>(payload.data()));
        qToBigEndian<qint16>(-32768, reinterpret_cast<uchar*>(payload.data()) + 2);
        const QByteArray p = buildFlexDataPacket(VitaPacketType::IfDataWithStream, 1, FlexClass::DaxAudioReducedBw,
                                                 payload.constData(), payload.size(), 0);
        VitaPacket parsed;
        QVERIFY(parseVitaPacket(p, parsed));
        std::vector<float> mono;
        QVERIFY(FlexVitaStream::decodeAudio(parsed, mono));
        QCOMPARE(mono.size(), size_t(2));
        QCOMPARE(mono[0], 0.5f);
        QCOMPARE(mono[1], -1.0f);
    }

    void discoveryAnnouncement()
    {
        QByteArray text("discovery_protocol_version=3.0.0.2 model=FLEX-6600 serial=1234-5678-9ABC-DEF0 "
                        "version=3.4.23.13361 nickname=Shack callsign=IU8LMC ip=192.168.1.50 port=4992 "
                        "status=Available inuse_ip= inuse_host= gui_client_stations=Shack-PC,Laptop");
        text.append(QByteArray(3, '\0'));
        const RadioInfo r = FlexDiscovery::parsePayload(text);
        QCOMPARE(r.model, QStringLiteral("FLEX-6600"));
        QCOMPARE(r.serial, QStringLiteral("1234-5678-9ABC-DEF0"));
        QCOMPARE(r.address, QHostAddress(QStringLiteral("192.168.1.50")));
        QCOMPARE(r.port, quint16(4992));
        QCOMPARE(r.guiClients, (QStringList {QStringLiteral("Shack-PC"), QStringLiteral("Laptop")}));
        QCOMPARE(r.displayName(), QStringLiteral("Shack - IU8LMC"));
    }

    void statusLines()
    {
        QString object;
        QMap<QString, QString> kvs;
        QVERIFY(FlexApiClient::parseStatusLine(
            QStringLiteral("1A2B3C4D|slice 0 in_use=1 RF_frequency=14.074000 mode=DIGU index_letter=A dax=1"),
            &object, &kvs));
        QCOMPARE(object, QStringLiteral("slice 0"));
        QCOMPARE(kvs.value(QStringLiteral("RF_frequency")), QStringLiteral("14.074000"));
        QCOMPARE(kvs.value(QStringLiteral("index_letter")), QStringLiteral("A"));

        QVERIFY(FlexApiClient::parseStatusLine(QStringLiteral("0|transmit freq=14.074 dax=0 mox=0"), &object, &kvs));
        QCOMPARE(object, QStringLiteral("transmit"));
        QCOMPARE(kvs.value(QStringLiteral("dax")), QStringLiteral("0"));

        // I meter sono separati da '#' e le descrizioni hanno spazi.
        QVERIFY(FlexApiClient::parseStatusLine(
            QStringLiteral("0|meter 7.src=SLC#7.num=0#7.nam=LEVEL#7.desc=Signal strength#7.unit=dBm#"),
            &object, &kvs));
        QCOMPARE(object, QStringLiteral("meter"));
        QCOMPARE(kvs.value(QStringLiteral("7.nam")), QStringLiteral("LEVEL"));
        QCOMPARE(kvs.value(QStringLiteral("7.desc")), QStringLiteral("Signal strength"));
    }

    void decimatorKeepsTheBandAndRejectsAliases()
    {
        Decimator2 dec;
        dec.reset();
        std::vector<float> out;
        const auto in = tone(1500.0, 24000.0, 24000);
        // A blocchi irregolari, come arrivano dalla rete.
        size_t pos = 0;
        const size_t blocks[] = {128, 1, 77, 500, 128};
        for (size_t k = 0; pos < in.size(); ++k) {
            const size_t n = std::min(blocks[k % 5], in.size() - pos);
            dec.process(in.data() + pos, n, out);
            pos += n;
        }
        QCOMPARE(out.size(), size_t(12000));
        QVERIFY(std::abs(toneAmplitude(out, 1500.0, 12000.0, 200) - 1.0) < 0.01);

        // 8 kHz a 24 kHz ricadrebbe a 4 kHz: deve sparire.
        Decimator2 dec2;
        dec2.reset();
        std::vector<float> out2;
        const auto high = tone(8000.0, 24000.0, 24000);
        dec2.process(high.data(), high.size(), out2);
        QVERIFY2(toneAmplitude(out2, 4000.0, 12000.0, 200) < 1.0e-3,
                 qPrintable(QString::number(toneAmplitude(out2, 4000.0, 12000.0, 200))));
    }

    void interpolatorKeepsTheBandAndRejectsImages()
    {
        Interpolator2 interp;
        interp.reset();
        std::vector<float> out;
        const auto in = tone(1500.0, 12000.0, 12000);
        for (size_t pos = 0; pos < in.size(); pos += 480)
            interp.process(in.data() + pos, std::min<size_t>(480, in.size() - pos), out);
        QCOMPARE(out.size(), size_t(24000));
        QVERIFY(std::abs(toneAmplitude(out, 1500.0, 24000.0, 400) - 1.0) < 0.01);
        // L'immagine a 12 kHz - 1,5 kHz.
        QVERIFY2(toneAmplitude(out, 10500.0, 24000.0, 400) < 1.0e-3,
                 qPrintable(QString::number(toneAmplitude(out, 10500.0, 24000.0, 400))));
    }

    void wholeDialogueWithAFakeRadio()
    {
        FakeFlexHost fake;
        if (!fake.start())
            QSKIP("UDP 4991 o una porta TCP non disponibili su questa macchina");

        FlexRadioLink link;
        link.setPreferredSlice(QString());
        link.setDaxChannel(1);
        std::vector<float> received;
        connect(&link, &RemoteRadioLink::rxAudio, &link, [&received](const QVector<short>& s, quint64) {
            for (short v : s)
                received.push_back(static_cast<float>(v) / 32768.0f);
        });

        link.connectToAddress(QStringLiteral("127.0.0.1:%1").arg(fake.apiPort()));
        QTRY_VERIFY_WITH_TIMEOUT(link.isLinked(), 5000);
        QCOMPARE(link.boundStation(), QStringLiteral("Shack"));
        QCOMPARE(link.sliceLetter(), QStringLiteral("A"));
        QCOMPARE(link.frequencyHz(), 14.074e6);
        QVERIFY(fake.commands().contains(QStringLiteral("client program Decodium")));
        QVERIFY(fake.commands().contains(QStringLiteral("client bind client_id=AAAA-BBBB")));
        QTRY_VERIFY_WITH_TIMEOUT(link.canTransmit(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("transmit set dax=1")), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("dax audio set 1 slice=0 tx=1")), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("stream set 0x84000000 tx=1")), 2000);
        QCOMPARE(link.diagnostics().value(QStringLiteral("txStream")).toString(), QStringLiteral("0x84000000"));
        QCOMPARE(link.diagnostics().value(QStringLiteral("rxStream")).toString(), QStringLiteral("0x04000008"));
        QVERIFY(link.warning().isEmpty());
        QVERIFY(fake.clientUdpPort() != 0);

        // Ricezione: 1 kHz a 24 kHz deve arrivare come 1 kHz a 12 kHz.
        fake.sendRxAudio(1000.0, 60);
        QTRY_VERIFY_WITH_TIMEOUT(received.size() >= 3600, 3000);
        QVERIFY(link.audioFlowing());
        const double at1k = toneAmplitude(received, 1000.0, 12000.0, 200);
        QVERIFY2(std::abs(at1k - 0.25) < 0.01, qPrintable(QString::number(at1k)));
        QVERIFY(toneAmplitude(received, 2000.0, 12000.0, 200) < 0.005);

        // Frequenza.
        link.tune(7074000.0);
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("slice tune 0 7.074000 autopan=1")), 2000);
        QTRY_COMPARE_WITH_TIMEOUT(link.frequencyHz(), 7.074e6, 2000);

        // Trasmissione: mezzo secondo di tono, consegnato al ritmo della radio.
        // (A fondo scala: qui si guarda la forma dei pacchetti, non il livello.)
        link.setDaxTxGain(100);
        link.setPtt(true, 0);
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("xmit 1")), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(link.ptt(), 2000);
        const auto txTone = tone(1200.0, 12000.0, 6000, 0.5);
        const quint64 startNs = static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()) * 1000000ull + 150000000ull;
        for (int off = 0; off < 6000; off += 480) {
            QVector<short> frame;
            for (int i = off; i < std::min(off + 480, 6000); ++i)
                frame.append(static_cast<short>(txTone[static_cast<size_t>(i)] * 32767.0f));
            link.sendTxAudio(frame, startNs + static_cast<quint64>(off) * 1000000000ull / 12000ull);
        }
        QTRY_VERIFY_WITH_TIMEOUT(fake.txPackets().size() >= 12000 / 128, 3000);
        link.setPtt(false, 0);
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("xmit 0")), 3000);

        std::vector<float> txAudio;
        for (const QByteArray& pkt : fake.txPackets()) {
            VitaPacket parsed;
            QVERIFY(parseVitaPacket(pkt, parsed));
            QCOMPARE(int(parsed.type), int(VitaPacketType::IfDataWithStream));
            QCOMPARE(parsed.streamId, FakeFlex::kTxStream);
            QCOMPARE(int(parsed.classId.flexClass()), int(FlexClass::DaxAudio));
            std::vector<float> mono;
            QVERIFY(FlexVitaStream::decodeAudio(parsed, mono));
            txAudio.insert(txAudio.end(), mono.begin(), mono.end());
        }
        QVERIFY2(std::abs(static_cast<int>(txAudio.size()) - 12000) <= 128, qPrintable(QString::number(txAudio.size())));
        const double at1200 = toneAmplitude(txAudio, 1200.0, 24000.0, 200);
        QVERIFY2(std::abs(at1200 - 0.5) < 0.02, qPrintable(QString::number(at1200)));
        // Al ritmo della radio, non a raffica: mezzo secondo di audio arriva in
        // circa mezzo secondo.
        const qint64 spreadMs = fake.txArrivalMs().last() - fake.txArrivalMs().first();
        QVERIFY2(spreadMs >= 380 && spreadMs <= 700, qPrintable(QString::number(spreadMs)));
        // ...e regolare: un pacchetto dura 5,33 ms. Su Windows l'attesa di 2 ms del
        // thread durava 15,6 ms: un intervallo su cinque era oltre i 15 ms e gli
        // altri partivano in raffica, e il FlexRadio ne faceva una trasmissione
        // "nervosa". L'ultimo pacchetto (la coda corta) puo' partire in ritardo.
        {
            const QList<qint64> arrivals = fake.txArrivalMs();
            int longGaps = 0;
            for (int i = 1; i + 1 < arrivals.size(); ++i) {
                if (arrivals[i] - arrivals[i - 1] > 15)
                    ++longGaps;
            }
            QVERIFY2(longGaps * 20 <= arrivals.size(),
                     qPrintable(QStringLiteral("%1 intervalli oltre 15 ms su %2 pacchetti").arg(longGaps).arg(arrivals.size())));
        }

        // Il programma che esce in trasmissione deve rilasciare il PTT.
        link.setPtt(true, 0);
        QTRY_VERIFY_WITH_TIMEOUT(link.ptt(), 2000);
        const int xmitOffBefore = static_cast<int>(fake.commands().count(QStringLiteral("xmit 0")));
        link.shutdownNow();
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().count(QStringLiteral("xmit 0")) > xmitOffBefore, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("transmit set dax=0")), 2000);
        QVERIFY(fake.commands().contains(QStringLiteral("stream remove 0x04000008")));
        QVERIFY(fake.commands().contains(QStringLiteral("stream remove 0x84000000")));
    }

    // Le risposte della radio sono esadecimali senza "0x": in base 10 il flusso
    // 84000002 diventava 0x0501BD02 (prima prova su una FLEX-8600).
    void streamIdsInRepliesAreHex()
    {
        FakeFlexHost fake;
        if (!fake.start())
            QSKIP("UDP 4991 o una porta TCP non disponibili su questa macchina");
        FlexRadioLink link;
        link.connectToAddress(QStringLiteral("127.0.0.1:%1").arg(fake.apiPort()));
        QTRY_VERIFY_WITH_TIMEOUT(link.canTransmit(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(link.diagnostics().value(QStringLiteral("txStream")).toString(),
                                  QStringLiteral("0x84000000"), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("audio stream 0x04000008 slice 0 gain 50")), 2000);
        link.disconnectFromRadio();
    }

    // SmartSDR DAX aperto sulla stessa radio: la trasmissione DAX si prende e si
    // rende, il canale della slice non si contende all'infinito, e l'operatore
    // viene avvisato.
    void anotherDaxProgramOnTheRadio()
    {
        FakeFlexHost fake;
        if (!fake.start())
            QSKIP("UDP 4991 o una porta TCP non disponibili su questa macchina");
        fake.imitateSmartSdrDax(true);
        FlexRadioLink link;
        link.setDaxChannel(1);
        link.connectToAddress(QStringLiteral("127.0.0.1:%1").arg(fake.apiPort()));
        QTRY_VERIFY_WITH_TIMEOUT(link.canTransmit(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("stream set 0x84000000 tx=1")), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!link.warning().isEmpty(), 3000);

        // La gara sul canale della slice finisce in pochi secondi, non dura.
        QTRY_VERIFY_WITH_TIMEOUT(link.diagnostics().value(QStringLiteral("daxContested")).toBool(), 10000);
        const int asserts = static_cast<int>(fake.commands().count(QStringLiteral("slice set 0 dax=1")));
        QVERIFY2(asserts <= 3, qPrintable(QString::number(asserts)));
        QTest::qWait(2500);
        QCOMPARE(static_cast<int>(fake.commands().count(QStringLiteral("slice set 0 dax=1"))), asserts);
        QVERIFY(link.warning().contains(QStringLiteral("0x693ffebf"), Qt::CaseInsensitive));

        // Scollegandosi la trasmissione DAX torna a SmartSDR DAX, e la sorgente
        // di trasmissione (gia' DAX prima di noi) resta com'era.
        link.disconnectFromRadio();
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("stream set 0x84000001 tx=1")), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("stream remove 0x84000000")), 2000);
        QVERIFY(!fake.commands().contains(QStringLiteral("transmit set dax=0")));
    }

    // Cambio banda fuori dal panadapter (collaudo su una FLEX-8600: da 20 a 80 m la
    // radio staccava la slice e non riportava piu' la frequenza, e Decodium
    // riportava sul quadrante quella vecchia): il comando chiede il panadapter
    // che segue, e la frequenza chiesta vale subito anche se la radio tace.
    void tuneOutsideThePanadapterFollows()
    {
        FakeFlexHost fake;
        if (!fake.start())
            QSKIP("UDP 4991 o una porta TCP non disponibili su questa macchina");
        FlexRadioLink link;
        link.connectToAddress(QStringLiteral("127.0.0.1:%1").arg(fake.apiPort()));
        QTRY_VERIFY_WITH_TIMEOUT(link.isLinked(), 5000);
        QCOMPARE(link.frequencyHz(), 14.074e6);

        link.tune(3.573e6);
        QCOMPARE(link.frequencyHz(), 3.573e6);   // subito, senza aspettare la radio
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("slice tune 0 3.573000 autopan=1")), 2000);
        QTest::qWait(600);
        QCOMPARE(link.frequencyHz(), 3.573e6);   // e la risposta della radio non la smentisce

        // Una radio che non riporta mai la frequenza non fa tornare indietro quella chiesta.
        fake.setSilentTune(true);
        link.tune(7.074e6);
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("slice tune 0 7.074000 autopan=1")), 2000);
        QTest::qWait(600);
        QCOMPARE(link.frequencyHz(), 7.074e6);
        link.disconnectFromRadio();
    }

    // Il livello dell'audio di trasmissione e' quello del cursore DAX TX (di
    // partenza meta'), e non esce mai dal fondo scala: l'audio a fondo scala
    // mandava in compressione l'ALC del FlexRadio e sporcava la trasmissione.
    void txAudioLevelFollowsTheDaxTxGain()
    {
        const auto sendAndMeasure = [](FakeFlexHost& fake, FlexRadioLink& link, double& peak, double& at1500) {
            const size_t before = static_cast<size_t>(fake.txPackets().size());
            link.setPtt(true, 0);
            QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("xmit 1")), 2000);
            const auto txTone = tone(1500.0, 12000.0, 6000, 1.0);
            const quint64 startNs = static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()) * 1000000ull + 150000000ull;
            for (int off = 0; off < 6000; off += 480) {
                QVector<short> frame;
                for (int i = off; i < std::min(off + 480, 6000); ++i)
                    frame.append(static_cast<short>(std::lround(txTone[static_cast<size_t>(i)] * 32767.0)));
                link.sendTxAudio(frame, startNs + static_cast<quint64>(off) * 1000000000ull / 12000ull);
            }
            QTRY_VERIFY_WITH_TIMEOUT(static_cast<size_t>(fake.txPackets().size()) >= before + 12000 / 128, 3000);
            link.setPtt(false, 0);
            std::vector<float> audio;
            const auto packets = fake.txPackets();
            for (int k = static_cast<int>(before); k < packets.size(); ++k) {
                VitaPacket parsed;
                QVERIFY(parseVitaPacket(packets[k], parsed));
                std::vector<float> mono;
                QVERIFY(FlexVitaStream::decodeAudio(parsed, mono));
                audio.insert(audio.end(), mono.begin(), mono.end());
            }
            peak = 0.0;
            for (float v : audio)
                peak = std::max(peak, static_cast<double>(std::abs(v)));
            at1500 = toneAmplitude(audio, 1500.0, 24000.0, 200);
        };

        FakeFlexHost fake;
        if (!fake.start())
            QSKIP("UDP 4991 o una porta TCP non disponibili su questa macchina");
        FlexRadioLink link;
        link.connectToAddress(QStringLiteral("127.0.0.1:%1").arg(fake.apiPort()));
        QTRY_VERIFY_WITH_TIMEOUT(link.canTransmit(), 5000);

        QCOMPARE(link.daxTxGain(), 50);   // di partenza: meta'
        double peak = 0.0, level = 0.0;
        sendAndMeasure(fake, link, peak, level);
        QVERIFY2(std::abs(level - 0.5) < 0.02, qPrintable(QString::number(level)));
        QVERIFY2(peak <= 1.0, qPrintable(QString::number(peak)));

        QTRY_VERIFY_WITH_TIMEOUT(!link.ptt(), 3000);
        link.setDaxTxGain(100);
        sendAndMeasure(fake, link, peak, level);
        QVERIFY2(std::abs(level - 1.0) < 0.03, qPrintable(QString::number(level)));
        QVERIFY2(peak <= 1.0, qPrintable(QString::number(peak)));   // mai oltre il fondo scala
        link.disconnectFromRadio();
    }

    // Il tasto DAX di SmartSDR spento mentre Decodium e' collegato: il PTT
    // successivo aprirebbe il microfono. Il DAX di trasmissione si rimette prima
    // dell'"xmit 1".
    void txDaxSwitchedOffFromOutsideIsRestoredAtPtt()
    {
        FakeFlexHost fake;
        if (!fake.start())
            QSKIP("UDP 4991 o una porta TCP non disponibili su questa macchina");
        FlexRadioLink link;
        link.connectToAddress(QStringLiteral("127.0.0.1:%1").arg(fake.apiPort()));
        QTRY_VERIFY_WITH_TIMEOUT(link.canTransmit(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("transmit set dax=1")), 2000);
        const int before = static_cast<int>(fake.commands().count(QStringLiteral("transmit set dax=1")));

        fake.sendStatus(QStringLiteral("S0|transmit dax=0"));
        QTest::qWait(300);
        // Spento da fuori: finche' non si trasmette non lo si tocca.
        QCOMPARE(static_cast<int>(fake.commands().count(QStringLiteral("transmit set dax=1"))), before);

        link.setPtt(true, 0);
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("xmit 1")), 2000);
        const QStringList cmds = fake.commands();
        QCOMPARE(static_cast<int>(cmds.count(QStringLiteral("transmit set dax=1"))), before + 1);
        QVERIFY(cmds.lastIndexOf(QStringLiteral("transmit set dax=1")) < cmds.lastIndexOf(QStringLiteral("xmit 1")));
        link.setPtt(false, 0);
        link.disconnectFromRadio();
    }

    // Un secondo clic sulla stessa radio non chiude e riapre il collegamento.
    void connectingTwiceToTheSameRadioKeepsTheLink()
    {
        FakeFlexHost fake;
        if (!fake.start())
            QSKIP("UDP 4991 o una porta TCP non disponibili su questa macchina");
        FlexRadioLink link;
        const QString target = QStringLiteral("127.0.0.1:%1").arg(fake.apiPort());
        link.connectToAddress(target);
        QTRY_VERIFY_WITH_TIMEOUT(link.isLinked(), 5000);
        link.connectToAddress(target);
        link.connectToAddress(target);
        QTest::qWait(800);
        QVERIFY(link.isLinked());
        QCOMPARE(static_cast<int>(fake.commands().count(QStringLiteral("client program Decodium"))), 1);
        link.disconnectFromRadio();
    }

    // Il PTT non resta su: chiesto due volte parte una volta, senza audio si
    // rilascia da solo, con l'audio che torna si rimette su.
    void pttGuardReleasesAStuckTransmitter()
    {
        FakeFlexHost fake;
        if (!fake.start())
            QSKIP("UDP 4991 o una porta TCP non disponibili su questa macchina");
        FlexRadioLink link;
        link.setPttGuardTimes(300, 600);
        link.connectToAddress(QStringLiteral("127.0.0.1:%1").arg(fake.apiPort()));
        QTRY_VERIFY_WITH_TIMEOUT(link.canTransmit(), 5000);

        link.setPtt(true, 0);
        link.setPtt(true, 0);
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("xmit 1")), 2000);
        QTest::qWait(100);
        QCOMPARE(static_cast<int>(fake.commands().count(QStringLiteral("xmit 1"))), 1);

        // Nessun audio: dopo 600 ms la guardia lo rilascia.
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("xmit 0")), 2000);

        // Arriva audio con il PTT ancora chiesto: di nuovo su, e di nuovo giu'
        // 300 ms dopo la fine.
        QVector<short> frame(480, 1000);
        const quint64 at = static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()) * 1000000ull + 100000000ull;
        link.sendTxAudio(frame, at);
        QTRY_COMPARE_WITH_TIMEOUT(static_cast<int>(fake.commands().count(QStringLiteral("xmit 1"))), 2, 2000);
        QTRY_COMPARE_WITH_TIMEOUT(static_cast<int>(fake.commands().count(QStringLiteral("xmit 0"))), 2, 3000);

        // Un "su" rimandato non scatta piu' se nel frattempo e' arrivato un "giu'".
        link.setPtt(false, 0);
        const int onBefore = static_cast<int>(fake.commands().count(QStringLiteral("xmit 1")));
        const quint64 later = static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()) * 1000000ull + 300000000ull;
        link.setPtt(true, later);
        link.setPtt(false, 0);
        QTest::qWait(600);
        QCOMPARE(static_cast<int>(fake.commands().count(QStringLiteral("xmit 1"))), onBefore);
        link.disconnectFromRadio();
    }

    // Un rilascio che la radio non esegue si ripete; se non basta lo si dice, e
    // chi trasmette per conto suo non viene interrotto.
    void releaseIsRepeatedUntilTheRadioReceives_data()
    {
        QTest::addColumn<int>("ignored");
        QTest::addColumn<QString>("status");
        QTest::addColumn<int>("releases");
        QTest::addColumn<bool>("warned");
        QTest::newRow("obeyed") << 0 << QString() << 1 << false;
        QTest::newRow("second time") << 1 << QString() << 2 << false;
        QTest::newRow("held by something else") << 99 << QString() << 4 << true;
        QTest::newRow("TUNE on") << 99 << QStringLiteral("S0|transmit tune=1") << 1 << true;
        QTest::newRow("another client") << 99
            << QStringLiteral("S0|interlock tx_client_handle=0x11112222 state=TRANSMITTING source=SW") << 1 << false;
    }

    void releaseIsRepeatedUntilTheRadioReceives()
    {
        QFETCH(int, ignored);
        QFETCH(QString, status);
        QFETCH(int, releases);
        QFETCH(bool, warned);
        FakeFlexHost fake;
        fake.ignoreReleases(ignored, status);
        if (!fake.start())
            QSKIP("UDP 4991 o una porta TCP non disponibili su questa macchina");
        FlexRadioLink link;
        link.setReleaseCheckTime(200);
        link.connectToAddress(QStringLiteral("127.0.0.1:%1").arg(fake.apiPort()));
        QTRY_VERIFY_WITH_TIMEOUT(link.canTransmit(), 5000);
        link.setPtt(true, 0);
        QTRY_VERIFY_WITH_TIMEOUT(link.ptt(), 2000);
        link.setPtt(false, 0);
        QTRY_COMPARE_WITH_TIMEOUT(static_cast<int>(fake.commands().count(QStringLiteral("xmit 0"))), releases, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(!link.warning().isEmpty(), warned, 2000);
        QTest::qWait(500);
        QCOMPARE(static_cast<int>(fake.commands().count(QStringLiteral("xmit 0"))), releases);
        QCOMPARE(!link.warning().isEmpty(), warned);
        QCOMPARE(link.ptt(), ignored > 1);
        link.disconnectFromRadio();
    }

    void disconnectRestoresTheRadio()
    {
        FakeFlexHost fake;
        if (!fake.start())
            QSKIP("UDP 4991 o una porta TCP non disponibili su questa macchina");
        FlexRadioLink link;
        link.connectToAddress(QStringLiteral("127.0.0.1:%1").arg(fake.apiPort()));
        QTRY_VERIFY_WITH_TIMEOUT(link.isLinked(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(link.canTransmit(), 3000);
        // Uscendo si rimette la sorgente di trasmissione e si chiudono i flussi.
        link.disconnectFromRadio();
        QTRY_VERIFY_WITH_TIMEOUT(fake.commands().contains(QStringLiteral("transmit set dax=0")), 2000);
        QVERIFY(fake.commands().contains(QStringLiteral("stream remove 0x04000008")));
        QVERIFY(fake.commands().contains(QStringLiteral("stream remove 0x84000000")));
    }

    // Il registro pieno non si ferma piu': tiene l'inizio e prosegue nel file
    // delle righe recenti (la prima prova vera si era fermata dopo 9 minuti).
    void traceKeepsTheStartAndTheEnd()
    {
        const QString line(200, QLatin1Char('x'));
        for (int i = 0; i < 4 * 1024 * 1024 / 200 + 500; ++i)
            decodium::flex::traceNote(line);
        decodium::flex::traceNote(QStringLiteral("ultima riga della prova"));
        const QString dir = decodium::flex::FlexTrace::instance().folder();
        QFile start(dir + QStringLiteral("/decodium-flex.log"));
        QVERIFY(start.open(QIODevice::ReadOnly));
        const QByteArray head = start.read(400);
        QVERIFY(head.contains("modulo Flex rev."));
        start.seek(start.size() - 80);
        QVERIFY(start.readAll().contains("continua in decodium-flex-recent.log"));
        QFile recent(dir + QStringLiteral("/decodium-flex-recent.log"));
        QVERIFY(recent.open(QIODevice::ReadOnly));
        QVERIFY(recent.readAll().contains("ultima riga della prova"));
    }
};

QTEST_GUILESS_MAIN(TestFlexRadio)
#include "test_flex_radio.moc"
