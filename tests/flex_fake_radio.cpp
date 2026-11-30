// Un FlexRadio simulato, per provare Decodium senza la radio.
//
// Parla l'API SmartSDR su TCP come una FLEX-6000 (stazione GUI "Shack" gia'
// collegata, slice A su 14.074 in DIGU, canale DAX 1), riceve l'audio di
// trasmissione DAX su UDP 4991 e manda audio DAX di ricezione: le fette da 15 s
// a 12 kHz di una cartella, ognuna dal confine di slot UTC successivo, portate
// a 24 kHz stereo float come le manda la radio.
//
// Alla fine scrive l'audio trasmesso da Decodium in un WAV a 12 kHz per ogni
// trasmissione, allineato al suo slot: decodificandolo col decoder vero si sa
// se quello che e' uscito dalla "radio" era il messaggio giusto.
//
//   flex_fake_radio --port 4993 --wavs <cartella> --tx-dir <cartella> --seconds 120 --log file.txt
//
// Non prova che una radio vera si comporti cosi'. Prova la catena intera di
// Decodium con una radio che si comporta cosi'.
#include "src/net/flex/FlexAudio.h"
#include "src/net/flex/FlexVita.h"

#include <QCommandLineParser>
#include <memory>
#include "tunergenius_fake.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QNetworkDatagram>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>
#include <QtEndian>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace decodium::flex;

namespace {

constexpr quint32 kRxStream = 0x04000008;
constexpr quint32 kTxStream = 0x84000000;
constexpr int kSlotMs = 15000;

qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

std::vector<short> readWav12k(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray data = f.readAll();
    // RIFF semplice: si cerca il blocco "data".
    const int at = data.indexOf("data");
    if (at < 0 || at + 8 > data.size())
        return {};
    const int bytes = qMin(static_cast<int>(qFromLittleEndian<quint32>(data.constData() + at + 4)),
                           static_cast<int>(data.size()) - at - 8);
    std::vector<short> out(static_cast<size_t>(bytes / 2));
    std::memcpy(out.data(), data.constData() + at + 8, out.size() * 2);
    return out;
}

void writeWav12k(const QString& path, const std::vector<short>& samples)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return;
    const quint32 dataBytes = static_cast<quint32>(samples.size() * 2);
    QByteArray h(44, '\0');
    auto* p = reinterpret_cast<uchar*>(h.data());
    std::memcpy(p, "RIFF", 4);
    qToLittleEndian<quint32>(36 + dataBytes, p + 4);
    std::memcpy(p + 8, "WAVEfmt ", 8);
    qToLittleEndian<quint32>(16, p + 16);
    qToLittleEndian<quint16>(1, p + 20);
    qToLittleEndian<quint16>(1, p + 22);
    qToLittleEndian<quint32>(12000, p + 24);
    qToLittleEndian<quint32>(24000, p + 28);
    qToLittleEndian<quint16>(2, p + 32);
    qToLittleEndian<quint16>(16, p + 34);
    std::memcpy(p + 36, "data", 4);
    qToLittleEndian<quint32>(dataBytes, p + 40);
    f.write(h);
    f.write(reinterpret_cast<const char*>(samples.data()), static_cast<qint64>(dataBytes));
}

class FakeRadio : public QObject {
public:
    QTcpServer server;
    QTcpSocket* client {nullptr};
    QUdpSocket data;
    QFile log;
    quint16 clientPort {0};
    QHostAddress clientAddress;
    bool rxStreaming {false};
    bool transmitting {false};

    // Ricezione: le fette e il loro programma.
    QStringList wavs;
    std::vector<float> rx24k;      // tutto il programma, a 24 kHz
    qint64 rxStartMs {0};          // istante del campione 0 di rx24k
    quint64 rxSent {0};
    quint8 rxCount {0};
    QTimer rxTimer;

    // Trasmissione: ogni volta che arriva audio dopo una pausa e' una
    // trasmissione nuova.
    struct Tx { qint64 firstMs {0}; std::vector<float> audio; };
    QList<Tx> txs;
    qint64 lastTxPacketMs {0};
    QString txDir;
    quint64 txPackets {0};

    // Controlli: lo stato che la radio racconta, come la FLEX-8600 vera (campi e
    // valori presi dal suo registro), cambiato dai comandi del pannello.
    QMap<QString, QString> sliceFields;
    QMap<QString, QString> txFields;
    QMap<QString, QString> radioFields;
    QString txProfile {QStringLiteral("Default")};
    QString ampState {QStringLiteral("STANDBY")};
    QTimer meterTimer;
    QTimer atuTimer;
    quint8 meterCount {0};
    int meterTick {0};

    void initControls()
    {
        const auto put = [](QMap<QString, QString>& m, const char* k, const char* v) {
            m.insert(QLatin1String(k), QLatin1String(v));
        };
        put(sliceFields, "in_use", "1"); put(sliceFields, "RF_frequency", "14.074000");
        put(sliceFields, "mode", "DIGU"); put(sliceFields, "index_letter", "A");
        put(sliceFields, "dax", "1"); put(sliceFields, "tx", "1"); put(sliceFields, "active", "1");
        put(sliceFields, "filter_lo", "100"); put(sliceFields, "filter_hi", "2800");
        put(sliceFields, "step", "100"); put(sliceFields, "step_list", "1,10,50,100,500,1000,2000,3000");
        put(sliceFields, "agc_mode", "med"); put(sliceFields, "agc_threshold", "65"); put(sliceFields, "agc_off_level", "10");
        put(sliceFields, "rxant", "ANT1"); put(sliceFields, "txant", "ANT1");
        put(sliceFields, "ant_list", "ANT1,ANT2,XVTR"); put(sliceFields, "tx_ant_list", "ANT1,ANT2,XVTR");
        put(sliceFields, "mode_list", "LSB,USB,AM,CW,DIGL,DIGU,SAM,FM,NFM,DFM,RTTY");
        put(sliceFields, "rit_on", "0"); put(sliceFields, "rit_freq", "0"); put(sliceFields, "xit_on", "0"); put(sliceFields, "xit_freq", "0");
        put(sliceFields, "audio_level", "50"); put(sliceFields, "audio_mute", "0");
        put(sliceFields, "nb", "0"); put(sliceFields, "nb_level", "50"); put(sliceFields, "wnb", "0"); put(sliceFields, "wnb_level", "90");
        put(sliceFields, "nr", "0"); put(sliceFields, "nr_level", "50"); put(sliceFields, "anf", "0"); put(sliceFields, "anf_level", "50");
        put(sliceFields, "apf", "0"); put(sliceFields, "apf_level", "30"); put(sliceFields, "squelch", "0"); put(sliceFields, "squelch_level", "20");
        put(txFields, "rfpower", "20"); put(txFields, "tunepower", "10"); put(txFields, "max_power_level", "100");
        put(txFields, "compander", "1"); put(txFields, "compander_level", "70");
        put(txFields, "speech_processor_enable", "1"); put(txFields, "speech_processor_level", "0");
        put(txFields, "dax", "0"); put(txFields, "mox", "0"); put(txFields, "freq", "14.074000");
        put(radioFields, "lineout_gain", "60"); put(radioFields, "lineout_mute", "0");
        put(radioFields, "headphone_gain", "50"); put(radioFields, "headphone_mute", "0");
        put(radioFields, "nickname", "Shack"); put(radioFields, "callsign", "IU8LMC");
    }

    static QString join(const QMap<QString, QString>& m)
    {
        QStringList parts;
        for (auto it = m.constBegin(); it != m.constEnd(); ++it)
            parts << it.key() + QLatin1Char('=') + it.value();
        return parts.join(QLatin1Char(' '));
    }

    // Un valore di meter come lo manda la radio: coppie (id, valore a 16 bit).
    void sendMeters()
    {
        if (clientPort == 0)
            return;
        ++meterTick;
        const double fwdDbm = transmitting ? 43.0 + 0.4 * std::sin(meterTick * 0.7) : 0.0;   // ~20 W
        const double refDbm = transmitting ? 23.0 : 0.0;
        const double swr = transmitting ? 1.25 : 1.0;
        const double alc = transmitting ? -9.0 + std::sin(meterTick * 0.5) : -60.0;
        const double temp = 38.0 + (transmitting ? 2.0 : 0.0);
        const double level = -96.0 + 6.0 * std::sin(meterTick * 0.3);
        QByteArray payload;
        const auto pair = [&payload](quint16 id, qint16 value) {
            char buf[4];
            qToBigEndian<quint16>(id, buf);
            qToBigEndian<qint16>(value, buf + 2);
            payload.append(buf, 4);
        };
        pair(6, static_cast<qint16>(std::lround(fwdDbm * 128)));
        pair(7, static_cast<qint16>(std::lround(refDbm * 128)));
        pair(8, static_cast<qint16>(std::lround(swr * 128)));
        pair(9, static_cast<qint16>(std::lround(temp * 64)));
        pair(4, static_cast<qint16>(std::lround(13.8 * 256)));
        pair(19, static_cast<qint16>(std::lround(alc * 128)));
        pair(13, static_cast<qint16>(std::lround(level * 128)));
        const QByteArray packet = buildFlexDataPacket(VitaPacketType::IfDataWithStream, 0x700, FlexClass::Meter,
                                                      payload.constData(), payload.size(), meterCount, 0);
        meterCount = static_cast<quint8>((meterCount + 1) & 0x0F);
        data.writeDatagram(packet, QHostAddress::LocalHost, clientPort);
    }

    void sendMeterList()
    {
        const auto def = [](int id, const char* src, int num, const char* name, const char* low, const char* hi,
                            const char* unit) {
            return QStringLiteral("%1.src=%2#%1.num=%3#%1.nam=%4#%1.low=%5#%1.hi=%6#%1.desc=%4#%1.unit=%7#%1.fps=20#")
                .arg(id).arg(QLatin1String(src)).arg(num).arg(QLatin1String(name)).arg(QLatin1String(low))
                .arg(QLatin1String(hi)).arg(QLatin1String(unit));
        };
        send(QStringLiteral("S0|meter ") + def(6, "TX-", 1, "FWDPWR", "0.0", "53.0", "dBm")
             + def(7, "TX-", 2, "REFPWR", "0.0", "53.0", "dBm") + def(8, "TX-", 3, "SWR", "1.0", "999.0", "SWR")
             + def(9, "TX-", 4, "PATEMP", "0.0", "120.0", "degC") + def(4, "RAD", 208, "+13.8A", "10.5", "15.0", "Volts")
             + def(19, "TX-", 8, "ALC", "-150.0", "20.0", "dBFS") + def(13, "SLC", 0, "LEVEL", "-150.0", "20.0", "dBm"));
    }

    void sendTuneStatus(const char* status) { send(QStringLiteral("S0|atu status=%1").arg(QLatin1String(status))); }

    // Un Power Genius XL come lo riferisce la radio (solo questi campi).
    void sendAmplifierStatus()
    {
        send(QStringLiteral("S0|amplifier 0x7BFE73CC ip=192.168.0.14 model=PowerGeniusXL serial_num=2-50/18-0005 "
                            "ant=ANT1:PORTA,ANT2:PORTB state=%1").arg(ampState));
    }

    void note(const QString& text)
    {
        const QByteArray line = (QDateTime::currentDateTimeUtc().toString(QStringLiteral("HH:mm:ss.zzz"))
                                 + QLatin1Char(' ') + text + QLatin1Char('\n')).toUtf8();
        log.write(line);
        log.flush();
        std::fputs(line.constData(), stdout);
        std::fflush(stdout);
    }

    void send(const QString& line)
    {
        if (!client)
            return;
        client->write((line + QLatin1Char('\n')).toUtf8());
        note(QStringLiteral("< ") + line);
    }

    bool start(quint16 port)
    {
        if (!server.listen(QHostAddress::LocalHost, port)) {
            note(QStringLiteral("porta TCP %1 occupata").arg(port));
            return false;
        }
        if (!data.bind(QHostAddress::LocalHost, 4991)) {
            note(QStringLiteral("porta UDP 4991 occupata"));
            return false;
        }
        connect(&server, &QTcpServer::newConnection, this, [this] {
            client = server.nextPendingConnection();
            clientAddress = client->peerAddress();
            note(QStringLiteral("client collegato da %1").arg(clientAddress.toString()));
            connect(client, &QTcpSocket::readyRead, this, [this] { onCommands(); });
            connect(client, &QTcpSocket::disconnected, this, [this] {
                note(QStringLiteral("client scollegato"));
                rxStreaming = false;
                client = nullptr;
            });
            send(QStringLiteral("V1.4.0.0"));
            send(QStringLiteral("H1234ABCD"));
        });
        connect(&data, &QUdpSocket::readyRead, this, [this] { onTxAudio(); });
        rxTimer.setTimerType(Qt::PreciseTimer);
        rxTimer.setInterval(5);
        connect(&rxTimer, &QTimer::timeout, this, [this] { pumpRx(); });
        initControls();
        meterTimer.setInterval(100);
        connect(&meterTimer, &QTimer::timeout, this, [this] { sendMeters(); });
        atuTimer.setSingleShot(true);
        connect(&atuTimer, &QTimer::timeout, this, [this] { sendTuneStatus("TUNE_SUCCESSFUL"); });
        note(QStringLiteral("radio simulata in ascolto: API 127.0.0.1:%1, dati UDP 4991").arg(port));
        return true;
    }

    void prepareRx()
    {
        // Dal secondo confine di slot da adesso: il tempo di collegarsi.
        const qint64 now = nowMs();
        rxStartMs = (now / kSlotMs + 2) * kSlotMs;
        Interpolator2 up;
        up.reset();
        for (const QString& w : wavs) {
            std::vector<short> s = readWav12k(w);
            s.resize(180000, 0);
            std::vector<float> f(s.size());
            for (size_t i = 0; i < s.size(); ++i)
                f[i] = static_cast<float>(s[i]) / 32768.0f;
            up.process(f.data(), f.size(), rx24k);
        }
        note(QStringLiteral("programma di ricezione: %1 fette, dal %2 UTC")
                 .arg(wavs.size())
                 .arg(QDateTime::fromMSecsSinceEpoch(rxStartMs, QTimeZone::UTC).toString(QStringLiteral("HH:mm:ss"))));
    }

    void pumpRx()
    {
        if (!rxStreaming || clientPort == 0)
            return;
        const qint64 now = nowMs();
        // Prima del programma, e dopo, silenzio: la radio manda sempre.
        const qint64 elapsedMs = now - (rxStartMs - 4000);
        const quint64 due = elapsedMs > 0 ? static_cast<quint64>(elapsedMs) * 24 : 0;
        QByteArray payload(128 * 8, '\0');
        while (rxSent + 128 <= due) {
            auto* out = reinterpret_cast<uchar*>(payload.data());
            for (int i = 0; i < 128; ++i) {
                const qint64 index = static_cast<qint64>(rxSent) + i - 4000 * 24;   // campione nel programma
                const float v = (index >= 0 && index < static_cast<qint64>(rx24k.size()))
                                    ? rx24k[static_cast<size_t>(index)] : 0.0f;
                quint32 bits;
                std::memcpy(&bits, &v, sizeof bits);
                qToBigEndian<quint32>(bits, out + i * 8);
                qToBigEndian<quint32>(bits, out + i * 8 + 4);
            }
            const QByteArray packet = buildFlexDataPacket(VitaPacketType::IfDataWithStream, kRxStream,
                                                          FlexClass::DaxAudio, payload.constData(),
                                                          payload.size(), rxCount, rxSent);
            rxCount = static_cast<quint8>((rxCount + 1) & 0x0F);
            data.writeDatagram(packet, QHostAddress::LocalHost, clientPort);
            rxSent += 128;
        }
    }

    void onCommands()
    {
        while (client && client->canReadLine()) {
            const QString line = QString::fromUtf8(client->readLine()).trimmed();
            const int bar = line.indexOf(QLatin1Char('|'));
            if (!line.startsWith(QLatin1Char('C')) || bar < 0)
                continue;
            const QString seq = line.mid(1, bar - 1);
            const QString cmd = line.mid(bar + 1);
            if (cmd != QLatin1String("ping"))
                note(QStringLiteral("> ") + cmd);
            QString body;
            if (cmd.startsWith(QLatin1String("client udpport "))) {
                clientPort = static_cast<quint16>(cmd.mid(15).toUInt());
            } else if (cmd == QLatin1String("sub client all")) {
                send(QStringLiteral("S0|client 0x11112222 connected local_ptt=1 client_id=AAAA-BBBB program=SmartSDR-Win station=Shack"));
            } else if (cmd == QLatin1String("sub slice all")) {
                send(QStringLiteral("S11112222|slice 0 ") + join(sliceFields));
            } else if (cmd == QLatin1String("sub tx all")) {
                send(QStringLiteral("S0|transmit ") + join(txFields));
                send(QStringLiteral("S0|profile tx list=Default^Digitale FT8^SO2R_TX1^SO2R_TX2^"));
                send(QStringLiteral("S0|profile tx current=%1").arg(txProfile));
            } else if (cmd == QLatin1String("sub radio all")) {
                send(QStringLiteral("S0|radio ") + join(radioFields));
            } else if (cmd == QLatin1String("sub atu all")) {
                sendTuneStatus("TUNE_NOT_STARTED");
            } else if (cmd == QLatin1String("sub amplifier all")) {
                sendAmplifierStatus();
            } else if (cmd.startsWith(QLatin1String("amplifier set 0x7BFE73CC operate="))) {
                // L'amplificatore risponde dopo un giro radio -> amplificatore -> radio.
                const bool on = cmd.endsWith(QLatin1Char('1'));
                QTimer::singleShot(600, this, [this, on] {
                    ampState = on ? QStringLiteral("IDLE") : QStringLiteral("STANDBY");
                    sendAmplifierStatus();
                });
            } else if (cmd == QLatin1String("sub meter all")) {
                sendMeterList();
                meterTimer.start();
            } else if (cmd.startsWith(QLatin1String("slice set 0 ")) && cmd.contains(QLatin1Char('='))
                       && !cmd.startsWith(QLatin1String("slice set 0 mode="))
                       && !cmd.startsWith(QLatin1String("slice set 0 dax="))) {
                // Un parametro per comando, come li manda il pannello.
                const QString kv = cmd.mid(12);
                const int eq = kv.indexOf(QLatin1Char('='));
                sliceFields.insert(kv.left(eq), kv.mid(eq + 1));
                send(QStringLiteral("S11112222|slice 0 %1").arg(kv));
            } else if (cmd.startsWith(QLatin1String("filt 0 "))) {
                const QStringList f = cmd.split(QLatin1Char(' '));
                if (f.size() >= 4) {
                    sliceFields.insert(QStringLiteral("filter_lo"), f.at(2));
                    sliceFields.insert(QStringLiteral("filter_hi"), f.at(3));
                    send(QStringLiteral("S11112222|slice 0 filter_lo=%1 filter_hi=%2").arg(f.at(2), f.at(3)));
                }
            } else if (cmd.startsWith(QLatin1String("transmit set ")) && !cmd.startsWith(QLatin1String("transmit set dax="))) {
                const QString kv = cmd.mid(13);
                const int eq = kv.indexOf(QLatin1Char('='));
                if (eq > 0) {
                    txFields.insert(kv.left(eq), kv.mid(eq + 1));
                    send(QStringLiteral("S0|transmit %1").arg(kv));
                }
            } else if (cmd.startsWith(QLatin1String("mixer "))) {
                // "mixer lineout gain 60" / "mixer headphone mute on"
                const QStringList f = cmd.split(QLatin1Char(' '));
                if (f.size() >= 4) {
                    const QString value = f.at(2) == QLatin1String("mute")
                        ? (f.at(3) == QLatin1String("on") ? QStringLiteral("1") : QStringLiteral("0")) : f.at(3);
                    radioFields.insert(f.at(1) + QLatin1Char('_') + f.at(2), value);
                    send(QStringLiteral("S0|radio %1_%2=%3").arg(f.at(1), f.at(2), value));
                }
            } else if (cmd == QLatin1String("atu start")) {
                sendTuneStatus("TUNE_IN_PROGRESS");
                atuTimer.start(1500);
            } else if (cmd == QLatin1String("atu bypass")) {
                sendTuneStatus("TUNE_BYPASS");
            } else if (cmd.startsWith(QLatin1String("profile transmit load "))) {
                txProfile = cmd.mid(22).remove(QLatin1Char('"'));
                send(QStringLiteral("S0|profile tx current=%1").arg(txProfile));
            } else if (cmd.startsWith(QLatin1String("stream create type=dax_rx"))) {
                // Come la radio vera: esadecimale senza "0x" e senza zeri davanti.
                body = QString::number(kRxStream, 16);
                rxStreaming = true;
                rxTimer.start();
            } else if (cmd == QLatin1String("stream create type=dax_tx")) {
                send(QStringLiteral("S0|stream 0x%1 type=dax_tx client_handle=0x1234ABCD tx=0")
                         .arg(kTxStream, 8, 16, QLatin1Char('0')));
                body = QString::number(kTxStream, 16);
            } else if (cmd.startsWith(QLatin1String("stream set 0x")) && cmd.endsWith(QLatin1String(" tx=1"))) {
                send(QStringLiteral("S0|stream %1 type=dax_tx client_handle=0x1234ABCD tx=1")
                         .arg(cmd.section(QLatin1Char(' '), 2, 2)));
            } else if (cmd.startsWith(QLatin1String("slice tune 0 "))) {
                send(QStringLiteral("S1234ABCD|slice 0 RF_frequency=%1").arg(cmd.section(QLatin1Char(' '), 3, 3)));
            } else if (cmd.startsWith(QLatin1String("slice set 0 mode="))) {
                send(QStringLiteral("S1234ABCD|slice 0 mode=%1").arg(cmd.section(QLatin1Char('='), 1)));
            } else if (cmd == QLatin1String("xmit 1")) {
                transmitting = true;
                send(QStringLiteral("S0|interlock state=TRANSMITTING source=SW"));
            } else if (cmd == QLatin1String("xmit 0")) {
                transmitting = false;
                send(QStringLiteral("S0|interlock state=READY"));
            } else if (cmd.startsWith(QLatin1String("stream remove 0x04000008"))) {
                rxStreaming = false;
            }
            send(QStringLiteral("R%1|0|%2").arg(seq, body));
        }
    }

    void onTxAudio()
    {
        while (data.hasPendingDatagrams()) {
            const QNetworkDatagram d = data.receiveDatagram();
            const QByteArray bytes = d.data();
            VitaPacket p;
            if (!parseVitaPacket(bytes, p)) {
                note(QStringLiteral("pacchetto UDP illeggibile, %1 byte").arg(bytes.size()));
                continue;
            }
            if (p.type != VitaPacketType::IfDataWithStream || p.streamId != kTxStream
                || p.classId.flexClass() != FlexClass::DaxAudio) {
                note(QStringLiteral("pacchetto inatteso: tipo %1 flusso 0x%2 classe 0x%3")
                         .arg(int(p.type)).arg(p.streamId, 8, 16, QLatin1Char('0'))
                         .arg(p.classId.packetClass, 4, 16, QLatin1Char('0')));
                continue;
            }
            const qint64 now = nowMs();
            if (txs.isEmpty() || now - lastTxPacketMs > 1000) {
                txs.append(Tx{now, {}});
                note(QStringLiteral("inizio trasmissione DAX (PTT %1)").arg(transmitting ? "su" : "GIU'"));
            }
            lastTxPacketMs = now;
            ++txPackets;
            const int frames = p.payloadBytes / 8;
            for (int i = 0; i < frames; ++i) {
                float l;
                const quint32 bits = qFromBigEndian<quint32>(p.payload + i * 8);
                std::memcpy(&l, &bits, sizeof l);
                txs.last().audio.push_back(l);
            }
        }
    }

    void finish()
    {
        note(QStringLiteral("fine: %1 pacchetti DAX di trasmissione, %2 trasmissioni")
                 .arg(txPackets).arg(txs.size()));
        for (int k = 0; k < txs.size(); ++k) {
            const Tx& tx = txs.at(k);
            // Il primo pacchetto parte ~30 ms prima di suonare; la radio vera
            // lo suonerebbe all'arrivo. Lo slot e' quello in cui cade.
            const qint64 slotStart = (tx.firstMs / kSlotMs) * kSlotMs;
            const qint64 offsetMs = tx.firstMs - slotStart;
            Decimator2 down;
            down.reset();
            std::vector<float> at12k;
            down.process(tx.audio.data(), tx.audio.size(), at12k);
            std::vector<short> slot(180000, 0);
            const size_t start = static_cast<size_t>(offsetMs * 12);
            for (size_t i = 0; i < at12k.size() && start + i < slot.size(); ++i)
                slot[start + i] = static_cast<short>(std::clamp(at12k[i] * 32767.0f, -32768.0f, 32767.0f));
            const QString name = QDateTime::fromMSecsSinceEpoch(slotStart, QTimeZone::UTC)
                                     .toString(QStringLiteral("yyMMdd_HHmmss")) + QStringLiteral(".wav");
            writeWav12k(QDir(txDir).filePath(name), slot);
            note(QStringLiteral("trasmissione %1: %2 s di audio, inizio a %3 ms nello slot -> %4")
                     .arg(k + 1).arg(static_cast<double>(tx.audio.size()) / 24000.0, 0, 'f', 2)
                     .arg(offsetMs).arg(name));
        }
    }
};

} // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QCommandLineParser parser;
    QCommandLineOption portOpt(QStringLiteral("port"), QStringLiteral("TCP API port"), QStringLiteral("port"), QStringLiteral("4993"));
    QCommandLineOption wavsOpt(QStringLiteral("wavs"), QStringLiteral("folder of 15 s 12 kHz slot WAVs"), QStringLiteral("dir"));
    QCommandLineOption txOpt(QStringLiteral("tx-dir"), QStringLiteral("where to write the transmitted audio"), QStringLiteral("dir"), QStringLiteral("."));
    QCommandLineOption secondsOpt(QStringLiteral("seconds"), QStringLiteral("run time"), QStringLiteral("s"), QStringLiteral("120"));
    QCommandLineOption logOpt(QStringLiteral("log"), QStringLiteral("log file"), QStringLiteral("file"), QStringLiteral("flex_fake_radio.log"));
    QCommandLineOption tgxlOpt(QStringLiteral("tgxl"), QStringLiteral("also simulate a Tuner Genius XL (TCP and UDP 9010 on localhost)"));
    QCommandLineOption tgxlOnlyOpt(QStringLiteral("tgxl-only"), QStringLiteral("only the Tuner Genius XL, no radio (when a radio is already running)"));
    parser.addOptions({portOpt, wavsOpt, txOpt, secondsOpt, logOpt, tgxlOpt, tgxlOnlyOpt});
    parser.process(app);

    FakeRadio radio;
    radio.log.setFileName(parser.value(logOpt));
    if (!radio.log.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        std::fprintf(stderr, "cannot write the log %s\n", qPrintable(parser.value(logOpt)));
    radio.txDir = parser.value(txOpt);
    QDir().mkpath(radio.txDir);
    if (parser.isSet(wavsOpt)) {
        const QDir dir(parser.value(wavsOpt));
        for (const QString& n : dir.entryList({QStringLiteral("*.wav")}, QDir::Files, QDir::Name))
            radio.wavs << dir.filePath(n);
    }
    const bool tgxlOnly = parser.isSet(tgxlOnlyOpt);
    if (!tgxlOnly) {
        if (!radio.start(static_cast<quint16>(parser.value(portOpt).toUInt())))
            return 2;
        radio.prepareRx();
    }
    std::unique_ptr<FakeTunerGenius> tuner;
    QTimer tunerAnnounce;
    if (parser.isSet(tgxlOpt) || tgxlOnly) {
        tuner = std::make_unique<FakeTunerGenius>();
        if (tuner->start(9010)) {
            tuner->operate = false;
            tuner->fwdDbm = -100.0;
            QObject::connect(&tunerAnnounce, &QTimer::timeout, [&] { tuner->announceTo(9010); });
            tunerAnnounce.start(1000);
            // Un po' di vita: ogni tanto passa potenza, cosi' si vedono potenza e SWR.
            static QTimer pulse;
            QObject::connect(&pulse, &QTimer::timeout, [&] {
                static int n = 0;
                const bool on = (n++ % 6) < 2;
                tuner->fwdDbm = on ? 41.0 : -100.0;
                tuner->returnLossDb = on ? -17.0 : -60.0;
            });
            pulse.start(2500);
        } else {
            std::fprintf(stderr, "cannot listen on TCP 9010 for the Tuner Genius\n");
        }
    }
    QTimer::singleShot(parser.value(secondsOpt).toInt() * 1000, &app, [&] {
        if (!tgxlOnly)
            radio.finish();
        app.quit();
    });
    return app.exec();
}
