#include "TunerGeniusLink.h"

#include <QHostAddress>
#include <QNetworkDatagram>
#include <QSettings>

#include <algorithm>
#include <cmath>

namespace decodium::flex {

namespace {
qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }
}

TunerGeniusLink::TunerGeniusLink(QObject* parent)
    : QObject(parent)
{
    connect(&m_udp, &QUdpSocket::readyRead, this, &TunerGeniusLink::onDatagrams);
    connect(&m_tcp, &QTcpSocket::connected, this, &TunerGeniusLink::onTcpConnected);
    connect(&m_tcp, &QTcpSocket::readyRead, this, &TunerGeniusLink::onTcpReadyRead);
    connect(&m_tcp, &QTcpSocket::disconnected, this, &TunerGeniusLink::onTcpDisconnected);
    connect(&m_tcp, &QAbstractSocket::errorOccurred, this, &TunerGeniusLink::onTcpError);
    m_pollTimer.setInterval(kPollMs);
    connect(&m_pollTimer, &QTimer::timeout, this, &TunerGeniusLink::onPoll);
    m_retryTimer.setInterval(kRetryMs);
    connect(&m_retryTimer, &QTimer::timeout, this, &TunerGeniusLink::onRetry);
}

TunerGeniusLink::~TunerGeniusLink()
{
    m_pollTimer.stop();
    m_retryTimer.stop();
    m_tcp.abort();
}

void TunerGeniusLink::setPorts(quint16 udpPort, quint16 tcpPort)
{
    m_udpPort = udpPort;
    m_tcpPort = tcpPort;
}

// ── avvio e arresto ─────────────────────────────────────────────────────────

void TunerGeniusLink::start()
{
    if (m_wanted)
        return;
    m_wanted = true;
    m_authBlocked = false;
    if (m_udp.state() != QAbstractSocket::BoundState) {
        // L'utility del costruttore ascolta la stessa porta: si condivide.
        m_udp.bind(QHostAddress::AnyIPv4, m_udpPort,
                   QAbstractSocket::ShareAddress | QAbstractSocket::ReuseAddressHint);
    }
    m_retryTimer.start();
    pickTargetAndConnect();
    emit changed();
}

void TunerGeniusLink::stop()
{
    if (!m_wanted && !m_ready && m_udp.state() != QAbstractSocket::BoundState)
        return;
    m_wanted = false;
    m_retryTimer.stop();
    closeSocket();
    m_udp.close();
    m_devices.clear();
    m_manualTarget.clear();
    emit changed();
}

void TunerGeniusLink::closeSocket()
{
    m_pollTimer.stop();
    m_ready = false;
    m_awaitStatus = false;
    m_buffer.clear();
    m_pending.clear();
    m_tuning = false;
    m_ptt = false;
    m_tcp.abort();
}

QString TunerGeniusLink::lastAddress() const
{
    QSettings settings;
    return settings.value(QStringLiteral("TunerGenius/lastAddress")).toString();
}

void TunerGeniusLink::rememberAddress(const QString& host) const
{
    QSettings settings;
    settings.setValue(QStringLiteral("TunerGenius/lastAddress"), host);
}

QVariantList TunerGeniusLink::devices() const
{
    QVariantList out;
    for (const TunerDevice& d : m_devices) {
        QVariantMap m;
        m.insert(QStringLiteral("address"), d.address);
        m.insert(QStringLiteral("nickname"), d.nickname);
        m.insert(QStringLiteral("version"), d.version);
        m.insert(QStringLiteral("serial"), d.serial);
        out << m;
    }
    return out;
}

// ── collegamento ────────────────────────────────────────────────────────────

void TunerGeniusLink::connectToAddress(const QString& hostAndPort)
{
    const QString target = hostAndPort.trimmed();
    if (target.isEmpty())
        return;
    m_manualTarget = target;
    m_authBlocked = false;
    clearError();
    if (!m_wanted) {
        start();
        return;
    }
    closeSocket();
    pickTargetAndConnect();
    emit changed();
}

void TunerGeniusLink::disconnectFromTuner()
{
    m_manualTarget.clear();
    m_wanted = false;
    m_retryTimer.stop();
    closeSocket();
    emit changed();
}

void TunerGeniusLink::pickTargetAndConnect()
{
    if (m_ready || m_authBlocked || m_tcp.state() != QAbstractSocket::UnconnectedState)
        return;
    QString target = m_manualTarget;
    if (target.isEmpty()) {
        const QString last = lastAddress();
        if (!last.isEmpty() && (m_devices.isEmpty() || m_devices.contains(last)))
            target = last;
        else if (!m_devices.isEmpty())
            target = m_devices.first().address;
    }
    if (target.isEmpty())
        return;
    QString host = target;
    quint16 port = m_tcpPort;
    const int colon = target.lastIndexOf(QLatin1Char(':'));
    if (colon > 0 && target.indexOf(QLatin1Char(':')) == colon) {   // host:porta, non un IPv6
        bool ok = false;
        const int p = target.mid(colon + 1).toInt(&ok);
        if (ok && p > 0 && p < 65536) {
            host = target.left(colon);
            port = static_cast<quint16>(p);
        }
    }
    connectNow(host, port);
}

void TunerGeniusLink::connectNow(const QString& host, quint16 port)
{
    m_host = host;
    m_buffer.clear();
    m_lastRxMs = nowMs();
    m_tcp.connectToHost(host, port);
}

void TunerGeniusLink::onRetry()
{
    if (!m_wanted)
        return;
    if (m_ready) {
        if (nowMs() - m_lastRxMs > kSilenceMs) {
            setError(tr("The tuner stopped answering"));
            closeSocket();
            emit changed();
        }
        return;
    }
    pickTargetAndConnect();
}

void TunerGeniusLink::onTcpConnected()
{
    // Si aspetta la riga della versione ("V1.1.8" oppure "V1.1.8 AUTH").
    m_lastRxMs = nowMs();
}

void TunerGeniusLink::onTcpDisconnected()
{
    const bool was = m_ready;
    m_pollTimer.stop();
    m_ready = false;
    m_awaitStatus = false;
    m_pending.clear();
    m_tuning = false;
    m_ptt = false;
    if (was)
        emit changed();
}

void TunerGeniusLink::onTcpError()
{
    // Il tentativo successivo e' del timer; si tiene solo il motivo, senza
    // sporcare l'interfaccia quando l'accordatore e' semplicemente spento.
    if (m_ready)
        setError(m_tcp.errorString());
}

// ── annuncio ────────────────────────────────────────────────────────────────

TunerDevice TunerGeniusLink::parseAnnouncement(const QByteArray& payload)
{
    TunerDevice d;
    const QString text = QString::fromUtf8(payload).trimmed();
    if (!text.startsWith(QStringLiteral("TunerGenius")))
        return d;
    const QMap<QString, QString> kv = parseKeyValues(text);
    d.address = kv.value(QStringLiteral("ip"));
    d.version = kv.value(QStringLiteral("v"));
    d.serial = kv.value(QStringLiteral("serial"));
    d.nickname = kv.value(QStringLiteral("nickname")).replace(QLatin1Char('_'), QLatin1Char(' '));
    return d;
}

void TunerGeniusLink::onDatagrams()
{
    bool changedList = false;
    while (m_udp.hasPendingDatagrams()) {
        const QNetworkDatagram datagram = m_udp.receiveDatagram();
        TunerDevice d = parseAnnouncement(datagram.data());
        if (!d.isValid())
            continue;
        d.lastSeen = QDateTime::currentDateTimeUtc();
        const bool isNew = !m_devices.contains(d.address);
        m_devices.insert(d.address, d);
        changedList = changedList || isNew;
    }
    if (changedList) {
        emit changed();
        if (m_wanted)
            pickTargetAndConnect();
    }
}

// ── protocollo ──────────────────────────────────────────────────────────────

QMap<QString, QString> TunerGeniusLink::parseKeyValues(const QString& body)
{
    QMap<QString, QString> out;
    const QStringList parts = body.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString& part : parts) {
        const int eq = part.indexOf(QLatin1Char('='));
        if (eq > 0)
            out.insert(part.left(eq), part.mid(eq + 1));
    }
    return out;
}

double TunerGeniusLink::wattsFromDbm(double dbm)
{
    return std::pow(10.0, dbm / 10.0) / 1000.0;
}

double TunerGeniusLink::swrFromReturnLoss(double db)
{
    if (!(db < -0.1) || db <= -55.0)
        return 0.0;
    const double gamma = std::pow(10.0, db / 20.0);
    return (1.0 + gamma) / (1.0 - gamma);
}

void TunerGeniusLink::onTcpReadyRead()
{
    m_lastRxMs = nowMs();
    m_buffer.append(m_tcp.readAll());
    int nl;
    while ((nl = m_buffer.indexOf('\n')) >= 0) {
        const QString line = QString::fromUtf8(m_buffer.left(nl)).trimmed();
        m_buffer.remove(0, nl + 1);
        if (!line.isEmpty())
            handleLine(line);
    }
}

void TunerGeniusLink::handleLine(const QString& line)
{
    const QChar kind = line.at(0);
    if (kind == QLatin1Char('V')) {
        if (line.contains(QStringLiteral("AUTH"))) {
            m_authBlocked = true;
            setError(tr("The tuner asks for an access code (connection from outside its network)"));
            closeSocket();
            emit changed();
            return;
        }
        m_version = line.mid(1).trimmed();
        m_ready = true;
        m_error.clear();
        rememberAddress(m_host);
        sendCommand(QStringLiteral("info"));
        m_pollTimer.start();
        emit changed();
        return;
    }
    if (kind == QLatin1Char('M')) {
        const int bar = line.indexOf(QLatin1Char('|'));
        m_message = bar >= 0 ? line.mid(bar + 1).trimmed() : QString();
        emit changed();
        return;
    }
    const int bar = line.indexOf(QLatin1Char('|'));
    if (bar < 0)
        return;
    if (kind == QLatin1Char('S')) {
        applyStatus(parseKeyValues(line.mid(bar + 1)));
        return;
    }
    if (kind != QLatin1Char('R'))
        return;
    const int seq = line.mid(1, bar - 1).toInt();
    const int bar2 = line.indexOf(QLatin1Char('|'), bar + 1);
    if (bar2 < 0)
        return;
    const int code = line.mid(bar + 1, bar2 - bar - 1).toInt();
    const QString text = line.mid(bar2 + 1);
    if (text.startsWith(QStringLiteral("status "))) {
        applyStatus(parseKeyValues(text));
        return;
    }
    if (text.startsWith(QStringLiteral("info "))) {
        applyInfo(parseKeyValues(text));
        return;
    }
    const auto pending = m_pending.take(seq);
    const bool refused = code != 0 || text.contains(QStringLiteral("Unauthorized"), Qt::CaseInsensitive);
    if (!refused || pending.name.isEmpty())
        return;
    if (pending.name == QLatin1String("operate"))
        m_operate = pending.previous;
    else if (pending.name == QLatin1String("bypass"))
        m_bypass = pending.previous;
    setError(tr("The tuner refused %1 (code %2)").arg(pending.name).arg(code));
    emit changed();
}

void TunerGeniusLink::applyInfo(const QMap<QString, QString>& kv)
{
    m_serial = kv.value(QStringLiteral("serial"), m_serial);
    if (kv.contains(QStringLiteral("version")))
        m_version = kv.value(QStringLiteral("version"));
    if (kv.contains(QStringLiteral("nickname")))
        m_nickname = QString(kv.value(QStringLiteral("nickname"))).replace(QLatin1Char('_'), QLatin1Char(' '));
    emit changed();
}

bool TunerGeniusLink::shielded(qint64 untilMs) const
{
    return nowMs() < untilMs;
}

void TunerGeniusLink::applyStatus(const QMap<QString, QString>& kv)
{
    m_awaitStatus = false;
    const auto num = [&kv](const char* key, double def) {
        const auto it = kv.constFind(QString::fromLatin1(key));
        if (it == kv.constEnd())
            return def;
        bool ok = false;
        const double v = it->toDouble(&ok);
        return ok ? v : def;
    };
    const auto flag = [&num](const char* key, bool def) { return num(key, def ? 1.0 : 0.0) >= 0.5; };

    if (!shielded(m_operateShieldUntil))
        m_operate = flag("state", m_operate);
    if (!shielded(m_bypassShieldUntil))
        m_bypass = flag("bypass", m_bypass);
    m_tuning = flag("tuning", false);
    m_ptt = flag("pttA", false) || flag("pttB", false);
    m_activeChannel = static_cast<int>(num("active", m_activeChannel));
    m_relayC1 = static_cast<int>(num("relayC1", m_relayC1));
    m_relayL = static_cast<int>(num("relayL", m_relayL));
    m_relayC2 = static_cast<int>(num("relayC2", m_relayC2));

    const double fwd = num("fwd", -100.0);
    const double peak = num("peak", -100.0);
    m_forwardW = fwd > -90.0 ? wattsFromDbm(fwd) : 0.0;
    m_peakW = peak > -90.0 ? wattsFromDbm(peak) : 0.0;
    // Senza potenza in ingresso la perdita di ritorno non vuol dire niente.
    m_swr = swrFromReturnLoss(num("swr", -60.0));
    m_swrValid = m_swr > 0.0 && m_forwardW >= 0.05;
    emit changed();
}

void TunerGeniusLink::sendCommand(const QString& command)
{
    sendCommand(command, Pending{});
}

void TunerGeniusLink::sendCommand(const QString& command, const Pending& pending)
{
    if (m_tcp.state() != QAbstractSocket::ConnectedState)
        return;
    const int seq = ++m_seq;
    if (!pending.name.isEmpty())
        m_pending.insert(seq, pending);
    m_tcp.write(QStringLiteral("C%1|%2\n").arg(seq).arg(command).toUtf8());
}

void TunerGeniusLink::onPoll()
{
    if (!m_ready)
        return;
    const qint64 now = nowMs();
    if (m_awaitStatus && now - m_statusSentMs < 2000)
        return;
    m_awaitStatus = true;
    m_statusSentMs = now;
    sendCommand(QStringLiteral("status"));
}

// ── comandi ─────────────────────────────────────────────────────────────────

void TunerGeniusLink::setOperate(bool on)
{
    if (!m_ready)
        return;
    Pending p{QStringLiteral("operate"), m_operate};
    m_operate = on;
    m_operateShieldUntil = nowMs() + kEchoShieldMs;
    sendCommand(QStringLiteral("operate set=%1").arg(on ? 1 : 0), p);
    emit changed();
}

void TunerGeniusLink::setBypass(bool on)
{
    if (!m_ready)
        return;
    Pending p{QStringLiteral("bypass"), m_bypass};
    m_bypass = on;
    m_bypassShieldUntil = nowMs() + kEchoShieldMs;
    sendCommand(QStringLiteral("bypass set=%1").arg(on ? 1 : 0), p);
    emit changed();
}

void TunerGeniusLink::autotune()
{
    if (!m_ready)
        return;
    sendCommand(QStringLiteral("autotune"), Pending{QStringLiteral("autotune"), false});
}

void TunerGeniusLink::setError(const QString& text)
{
    m_error = text;
}

void TunerGeniusLink::clearError()
{
    if (m_error.isEmpty())
        return;
    m_error.clear();
    emit changed();
}

} // namespace decodium::flex
