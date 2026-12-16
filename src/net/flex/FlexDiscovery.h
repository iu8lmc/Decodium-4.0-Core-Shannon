// FlexRadio nativo: le radio presenti in rete.
//
// Ogni radio SmartSDR annuncia se stessa una volta al secondo con un pacchetto
// VITA-49 su UDP 4992, il cui carico e' testo ASCII chiave=valore. Basta
// ascoltare: niente porta CAT, niente librerie del costruttore, niente
// configurazione. Viene da DecoRTTY.
#pragma once

#include <QDateTime>
#include <QHostAddress>
#include <QMap>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QUdpSocket>

namespace decodium::flex {

struct RadioInfo {
    QString      model;        // "FLEX-6600M"
    QString      serial;
    QString      version;      // firmware, es. "4.2.20.41343"
    QString      nickname;
    QString      callsign;
    QHostAddress address;
    quint16      port{4992};
    bool         inUse{false};
    QStringList  guiClients;   // le stazioni GUI gia' collegate (SmartSDR, Maestro)
    QDateTime    lastSeen;

    bool isValid() const { return !serial.isEmpty() && !address.isNull(); }
    QString displayName() const;
};

class FlexDiscovery : public QObject {
    Q_OBJECT

public:
    static constexpr quint16 kDiscoveryPort = 4992;
    // Cinque annunci mancati: la radio non c'e' piu'.
    static constexpr int kStaleMs = 6000;

    explicit FlexDiscovery(QObject* parent = nullptr);

    bool start();
    void stop();
    bool listening() const { return m_socket.state() == QAbstractSocket::BoundState; }

    QList<RadioInfo> radios() const { return m_radios.values(); }

    // Il testo di un annuncio. Pubblico per le prove.
    static RadioInfo parsePayload(const QByteArray& payload);

signals:
    void radiosChanged();
    void errorOccurred(const QString& message);

private slots:
    void onDatagrams();
    void onStaleCheck();

private:
    QUdpSocket               m_socket;
    QTimer                   m_staleTimer;
    QMap<QString, RadioInfo> m_radios;   // per numero di serie
};

} // namespace decodium::flex
