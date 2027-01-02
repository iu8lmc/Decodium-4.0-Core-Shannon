// Un Tuner Genius XL finto, per le prove e per il laboratorio: parla il
// protocollo del costruttore (TG.XL.API.Commands.pdf) su TCP e manda l'annuncio
// UDP. Stessi campi dello stato reale; l'accordatura dura un secondo.
#pragma once

#include <QByteArray>
#include <QHostAddress>
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>

#include <cmath>
#include <utility>

class FakeTunerGenius : public QObject {
    Q_OBJECT
public:
    bool operate{false};
    bool bypass{false};
    bool tuning{false};
    double fwdDbm{-100.0};
    double returnLossDb{-60.0};
    int relayC1{80}, relayL{120}, relayC2{40};
    bool refuseNext{false};          // il prossimo comando riceve un codice d'errore
    bool askAuth{false};             // la riga di benvenuto dice AUTH
    QStringList received;            // i comandi arrivati, senza il numero
    quint16 port{0};

    explicit FakeTunerGenius(QObject* parent = nullptr) : QObject(parent)
    {
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            QTcpSocket* s = m_server.nextPendingConnection();
            m_clients << s;
            s->write(askAuth ? "V1.1.8 AUTH\n" : "V1.1.8\n");
            connect(s, &QTcpSocket::readyRead, this, [this, s] { onData(s); });
            connect(s, &QTcpSocket::disconnected, this, [this, s] { m_clients.removeAll(s); s->deleteLater(); });
        });
        m_tuneTimer.setSingleShot(true);
        m_tuneTimer.setInterval(1000);
        connect(&m_tuneTimer, &QTimer::timeout, this, [this] { tuning = false; relayC1 += 7; relayL += 3; relayC2 += 5; });
    }

    // m_server closes its sockets while the members are being destroyed: their
    // "disconnected" must not reach m_clients, which is already gone by then.
    ~FakeTunerGenius() override
    {
        for (QTcpSocket* s : std::as_const(m_clients))
            s->disconnect(this);
    }

    bool start(quint16 tcpPort = 0)
    {
        if (!m_server.listen(QHostAddress::LocalHost, tcpPort))
            return false;
        port = m_server.serverPort();
        return true;
    }

    // L'annuncio che la radio vera manda in broadcast.
    void announceTo(quint16 udpPort, const QString& ip = QStringLiteral("127.0.0.1"))
    {
        const QByteArray d = QStringLiteral("TunerGenius ip=%1 v=1.1.8 serial=210387-1 nickname=Tuner_Genius_XL")
                                 .arg(ip).toUtf8();
        m_udp.writeDatagram(d, QHostAddress::LocalHost, udpPort);
    }

    void sendMessage(const QString& text)
    {
        for (QTcpSocket* s : m_clients)
            s->write(QStringLiteral("M|%1\n").arg(text).toUtf8());
    }

private:
    void onData(QTcpSocket* s)
    {
        m_buf[s].append(s->readAll());
        int nl;
        while ((nl = m_buf[s].indexOf('\n')) >= 0) {
            const QString line = QString::fromUtf8(m_buf[s].left(nl)).trimmed();
            m_buf[s].remove(0, nl + 1);
            handle(s, line);
        }
    }

    void handle(QTcpSocket* s, const QString& line)
    {
        const int bar = line.indexOf(QLatin1Char('|'));
        if (!line.startsWith(QLatin1Char('C')) || bar < 0)
            return;
        const QString seq = line.mid(1, bar - 1);
        const QString cmd = line.mid(bar + 1);
        const QString name = cmd.section(QLatin1Char(' '), 0, 0);
        const bool pollCommand = (name == QLatin1String("status"));
        if (!pollCommand)
            received << cmd;
        const auto reply = [&](int code, const QString& text) {
            s->write(QStringLiteral("R%1|%2|%3\n").arg(seq).arg(code).arg(text).toUtf8());
        };
        if (name == QLatin1String("info")) {
            reply(0, QStringLiteral("info serial=210387-1 version=1.1.8 nickname=Tuner_Genius_XL 3way=1"));
            return;
        }
        if (name == QLatin1String("status")) {
            // Come il costruttore documenta: la risposta allo stato comincia per S.
            s->write(QStringLiteral("S%1|status fwd=%2 peak=%3 max=0.00 swr=%4 pttA=%5 bandA=0 modeA=1 flexA=FLEX "
                                    "freqA=14.074 bypassA=0 bypassRxA=0 antA=0 pttB=0 bandB=0 modeB=0 flexB= freqB=0.000 "
                                    "bypassB=0 bypassRxB=0 antB=0 state=%6 active=1 tuning=%7 bypass=%8 ag=0 "
                                    "relayC1=%9 relayL=%10 relayC2=%11\n")
                         .arg(seq).arg(fwdDbm, 0, 'f', 2).arg(fwdDbm, 0, 'f', 2).arg(returnLossDb, 0, 'f', 4)
                         .arg(fwdDbm > -50 ? 1 : 0).arg(operate ? 1 : 0).arg(tuning ? 1 : 0).arg(bypass ? 1 : 0)
                         .arg(relayC1).arg(relayL).arg(relayC2).toUtf8());
            return;
        }
        if (refuseNext) {
            refuseNext = false;
            reply(5, QStringLiteral("error"));
            return;
        }
        if (name == QLatin1String("operate")) {
            operate = cmd.contains(QStringLiteral("set=1"));
            reply(0, QString());
        } else if (name == QLatin1String("bypass")) {
            bypass = cmd.contains(QStringLiteral("set=1"));
            reply(0, QString());
        } else if (name == QLatin1String("autotune")) {
            tuning = true;
            m_tuneTimer.start();
            reply(0, QString());
        } else {
            reply(1, QStringLiteral("unknown command"));
        }
    }

    QTcpServer m_server;
    QUdpSocket m_udp;
    QTimer m_tuneTimer;
    QList<QTcpSocket*> m_clients;
    QHash<QTcpSocket*, QByteArray> m_buf;
};
