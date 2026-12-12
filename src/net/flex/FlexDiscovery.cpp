#include "FlexDiscovery.h"

#include "FlexVita.h"

#include <QNetworkDatagram>

namespace decodium::flex {

QString RadioInfo::displayName() const
{
    QString name = nickname.isEmpty() ? model : nickname;
    if (!callsign.isEmpty())
        name += QStringLiteral(" - ") + callsign;
    return name;
}

FlexDiscovery::FlexDiscovery(QObject* parent)
    : QObject(parent)
{
    connect(&m_socket, &QUdpSocket::readyRead, this, &FlexDiscovery::onDatagrams);
    connect(&m_staleTimer, &QTimer::timeout, this, &FlexDiscovery::onStaleCheck);
    m_staleTimer.setInterval(2000);
}

bool FlexDiscovery::start()
{
    if (listening())
        return true;

    // Condivisa: SmartSDR, sullo stesso PC, ascolta la stessa porta.
    const bool ok = m_socket.bind(QHostAddress::AnyIPv4, kDiscoveryPort,
                                  QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint);
    if (!ok) {
        emit errorOccurred(tr("Cannot listen on UDP port %1: %2")
                               .arg(kDiscoveryPort)
                               .arg(m_socket.errorString()));
        return false;
    }
    m_staleTimer.start();
    return true;
}

void FlexDiscovery::stop()
{
    m_staleTimer.stop();
    m_socket.close();
    if (!m_radios.isEmpty()) {
        m_radios.clear();
        emit radiosChanged();
    }
}

RadioInfo FlexDiscovery::parsePayload(const QByteArray& payload)
{
    RadioInfo info;

    const auto clean = [](QString v) {
        v.remove(QLatin1Char('"'));
        v.replace(QChar(0x00A0), QLatin1Char(' '));
        return v.trimmed();
    };

    // L'annuncio puo' finire con zeri di riempimento.
    QByteArray text = payload;
    const int nul = text.indexOf('\0');
    if (nul >= 0)
        text.truncate(nul);

    for (const QString& token : QString::fromUtf8(text).trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        const int eq = token.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        const QString key   = token.left(eq).toLower();
        const QString value = clean(token.mid(eq + 1));

        if (key == QLatin1String("model"))              info.model     = value;
        else if (key == QLatin1String("serial"))        info.serial    = value;
        else if (key == QLatin1String("version"))       info.version   = value;
        else if (key == QLatin1String("nickname"))      info.nickname  = value;
        else if (key == QLatin1String("callsign"))      info.callsign  = value;
        else if (key == QLatin1String("ip"))            info.address   = QHostAddress(value);
        else if (key == QLatin1String("port"))          info.port      = value.toUShort();
        else if (key == QLatin1String("inuse"))         info.inUse     = (value == QLatin1String("1"));
        else if (key == QLatin1String("gui_client_stations"))
            info.guiClients = value.split(QLatin1Char(','), Qt::SkipEmptyParts);
    }
    if (info.port == 0)
        info.port = 4992;
    return info;
}

void FlexDiscovery::onDatagrams()
{
    bool changed = false;
    while (m_socket.hasPendingDatagrams()) {
        const QNetworkDatagram dgram = m_socket.receiveDatagram();
        const QByteArray data = dgram.data();

        VitaPacket packet;
        QByteArray payload;
        if (parseVitaPacket(data, packet) && packet.payloadBytes > 0
            && packet.classId.flexClass() == FlexClass::Discovery) {
            payload = QByteArray(reinterpret_cast<const char*>(packet.payload), packet.payloadBytes);
        } else {
            continue;
        }

        RadioInfo info = parsePayload(payload);
        if (info.address.isNull() && !info.serial.isEmpty())
            info.address = dgram.senderAddress();
        if (!info.isValid())
            continue;
        info.lastSeen = QDateTime::currentDateTimeUtc();

        const auto existing = m_radios.constFind(info.serial);
        if (existing == m_radios.constEnd()) {
            changed = true;
        } else {
            // Solo i cambiamenti che si vedono: l'annuncio arriva ogni secondo.
            changed |= existing->inUse != info.inUse
                    || existing->address != info.address
                    || existing->nickname != info.nickname
                    || existing->callsign != info.callsign
                    || existing->version != info.version
                    || existing->guiClients != info.guiClients;
        }
        m_radios.insert(info.serial, info);
    }
    if (changed)
        emit radiosChanged();
}

void FlexDiscovery::onStaleCheck()
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    bool changed = false;
    for (auto it = m_radios.begin(); it != m_radios.end();) {
        if (it->lastSeen.msecsTo(now) > kStaleMs) {
            it = m_radios.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    if (changed)
        emit radiosChanged();
}

} // namespace decodium::flex
