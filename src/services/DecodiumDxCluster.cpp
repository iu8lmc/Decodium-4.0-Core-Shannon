#include "DecodiumDxCluster.h"
#include <QAbstractSocket>
#include <QCoreApplication>
#include <QRegularExpression>
#include <QDateTime>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <QUrl>
#include <QPointer>

namespace
{
QString const kPrimaryClusterHost {QStringLiteral("dx.iz7auh.net")};
int const kPrimaryClusterPort = 8000;
QString const kSecondaryClusterHost {QStringLiteral("iq8do.aricaserta.it")};
int const kSecondaryClusterPort = 7300;
int const kConnectTimeoutMs = 8000;
int const kReconnectDelayMs = 10000;
qsizetype const kMaxRxBufferChars = 65536;
qsizetype const kMaxVerifiedSpotBufferBytes = 65536;
qsizetype const kMaxVerifiedSpotPendingBytes = 1024;
qint64 const kVerifiedSpotReadChunkBytes = 4096;

QVariantMap withSotaReference(QVariantMap spot)
{
    // A reference in a spot comment is a reported summit, not proof that
    // the activator or the summit has been independently verified.
    static const QRegularExpression reference(
        QStringLiteral("(?<![A-Z0-9/])([A-Z0-9]{1,4}/[A-Z0-9]{2}-[0-9]{3})(?![A-Z0-9])"),
        QRegularExpression::CaseInsensitiveOption);
    const auto match = reference.match(spot.value(QStringLiteral("comment")).toString());
    if (match.hasMatch())
        spot.insert(QStringLiteral("sotaRef"), match.captured(1).toUpper());
    return spot;
}

void beginConfiguredSettingsGroup(QSettings& settings)
{
    auto const* app = QCoreApplication::instance();
    if (!app) {
        return;
    }
    QString const configName = app->property("decodiumConfigName").toString().trimmed();
    if (configName.isEmpty()) {
        return;
    }
    settings.beginGroup(QStringLiteral("MultiSettings"));
    settings.beginGroup(configName);
}

QString socketErrorMessage(QAbstractSocket::SocketError error, const QString& fallback)
{
    switch (error) {
    case QAbstractSocket::ConnectionRefusedError:
        return QObject::tr("Connection refused");
    case QAbstractSocket::HostNotFoundError:
        return QObject::tr("Host not found");
    case QAbstractSocket::NetworkError:
        return QObject::tr("Network error");
    case QAbstractSocket::SocketTimeoutError:
        return QObject::tr("Connection timeout");
    default:
        return fallback;
    }
}

void appendDxClusterTrace(QString const& text)
{
    QString dirPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dirPath.isEmpty()) {
        dirPath = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    }
    if (dirPath.isEmpty()) {
        return;
    }
    QDir().mkpath(dirPath);
    QFile f(QDir(dirPath).absoluteFilePath(QStringLiteral("autospot.log")));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Append)) {
        return;
    }
    QTextStream out(&f);
    out << QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyMMdd_hhmmss "))
        << text
        << Qt::endl;
}

QString normalizeClusterHost(QString host, int* portFromHost = nullptr)
{
    if (portFromHost) {
        *portFromHost = 0;
    }

    host = host.trimmed();
    if (host.isEmpty()) {
        return {};
    }

    QString probe = host;
    probe.remove(QRegularExpression(QStringLiteral("\\s+")));
    if (!probe.contains(QStringLiteral("://"))) {
        probe.prepend(QStringLiteral("telnet://"));
    }

    QUrl const url = QUrl::fromUserInput(probe);
    if (url.isValid() && !url.host().isEmpty()) {
        if (portFromHost && url.port() > 0) {
            *portFromHost = url.port();
        }
        host = url.host().trimmed();
    } else {
        int slashPos = host.indexOf(QLatin1Char('/'));
        if (slashPos >= 0) {
            host = host.left(slashPos);
        }

        int const colonPos = host.lastIndexOf(QLatin1Char(':'));
        if (colonPos > 0 && host.indexOf(QLatin1Char(':')) == colonPos) {
            bool ok = false;
            int const parsedPort = host.mid(colonPos + 1).toInt(&ok);
            if (ok && portFromHost) {
                *portFromHost = parsedPort;
            }
            if (ok) {
                host = host.left(colonPos);
            }
        }
    }

    host = host.trimmed();
    if (host.startsWith(QLatin1Char('[')) && host.endsWith(QLatin1Char(']')) && host.size() > 2) {
        host = host.mid(1, host.size() - 2);
    }
    while (host.endsWith(QLatin1Char('.'))) {
        host.chop(1);
    }
    return host;
}

bool isDeprecatedClusterEndpoint(const QString& host, int port)
{
    return (host.compare(QStringLiteral("www.hamqth.com"), Qt::CaseInsensitive) == 0 && port == 443)
        || (host.compare(QStringLiteral("ik5pwj-6.dyndns.org"), Qt::CaseInsensitive) == 0 && port == 8000)
        || (host.compare(QStringLiteral("dxc.sv5fri.eu"), Qt::CaseInsensitive) == 0 && port == 7300);
}

bool bufferContainsClusterPrompt(const QString& buffer)
{
    QString const text = buffer.simplified();
    QString const lower = text.toLower();
    return lower.contains(QStringLiteral("login:"))
        || lower.contains(QStringLiteral("call:"))
        || lower.contains(QStringLiteral("callsign"))
        || lower.contains(QStringLiteral("enter your"))
        || lower.contains(QStringLiteral("please enter"))
        || text.endsWith(QLatin1Char(':'))
        || text.endsWith(QLatin1Char('>'))
        || (lower.contains(QStringLiteral(" de ")) && text.endsWith(QLatin1Char('>')));
}

bool payloadContainsClusterLoginPrompt(QByteArray const& payload)
{
    auto const text = QString::fromLatin1(payload).simplified();
    auto const lower = text.toLower();
    return lower.contains(QStringLiteral("login:"))
        || lower.contains(QStringLiteral("call:"))
        || lower.contains(QStringLiteral("callsign"))
        || lower.contains(QStringLiteral("enter your"))
        || lower.contains(QStringLiteral("please enter"))
        || text.endsWith(QLatin1Char(':'));
}

bool payloadContainsClusterPrompt(QByteArray const& payload)
{
    auto const text = QString::fromLatin1(payload).simplified();
    auto const lower = text.toLower();
    return payloadContainsClusterLoginPrompt(payload)
        || text.endsWith(QLatin1Char('>'))
        || (lower.contains(QStringLiteral(" de ")) && text.endsWith(QLatin1Char('>')));
}

QString clusterPayloadSummary(QByteArray const& payload)
{
    auto text = QString::fromLatin1(payload);
    text.replace(QRegularExpression(QStringLiteral("[\\x00-\\x1F ]+")), QStringLiteral(" "));
    return text.simplified().left(240);
}

QString clusterPayloadTrace(QByteArray const& payload)
{
    auto text = QString::fromLatin1(payload);
    text.replace(QStringLiteral("\r\n"), QStringLiteral(" | "));
    text.replace(QChar {'\r'}, QChar {' '});
    text.replace(QChar {'\n'}, QStringLiteral(" | "));
    text.replace(QRegularExpression(QStringLiteral("[\\x00-\\x08\\x0B\\x0C\\x0E-\\x1F]+")),
                 QStringLiteral(" "));
    return text.simplified().left(900);
}

bool clusterPayloadHasRejection(QByteArray const& payload, QString* detail = nullptr)
{
    auto const summary = clusterPayloadSummary(payload);
    auto const lower = summary.toLower();
    bool const rejected = lower.contains(QStringLiteral("need a callsign"))
        || lower.contains(QStringLiteral("usage:"))
        || lower.contains(QStringLiteral("invalid callsign"))
        || lower.contains(QStringLiteral("invalid frequency"))
        || lower.contains(QStringLiteral("bad spot"))
        || lower.contains(QStringLiteral("unknown command"))
        || lower.contains(QStringLiteral("not allowed"))
        || lower.contains(QStringLiteral("not permitted"))
        || lower.contains(QStringLiteral("cannot spot"))
        || lower.contains(QStringLiteral("self spot"))
        || lower.contains(QStringLiteral("too many spots"))
        || lower.contains(QStringLiteral("sorry"))
        || lower.contains(QStringLiteral("reconnected as"))
        || lower.contains(QStringLiteral("instance is disconnected"));
    if (detail) {
        *detail = summary;
    }
    return rejected;
}

QString baseCallForClusterCheck(QString call)
{
    call = call.trimmed().toUpper();
    auto const parts = call.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (parts.size() > 1) {
        QString best;
        for (auto const& part : parts) {
            bool hasDigit = false;
            for (auto const ch : part) {
                if (ch.isDigit()) {
                    hasDigit = true;
                    break;
                }
            }
            if (hasDigit && part.size() > best.size()) {
                best = part;
            }
        }
        if (!best.isEmpty()) {
            return best;
        }
        return parts.first();
    }
    return call;
}

QString loginCallForCluster(QString call)
{
    call = baseCallForClusterCheck(call);
    call.remove(QRegularExpression(QStringLiteral("[^A-Z0-9]")));
    return call.trimmed().toUpper();
}

bool clusterPayloadShowsSubmittedSpot(QString const& myCall, QString const& dxCall, QByteArray const& payload)
{
    QString const fullMyCall = myCall.trimmed().toUpper();
    QString const baseMyCall = baseCallForClusterCheck(fullMyCall);
    QString const expectedDx = dxCall.trimmed().toUpper();
    auto const lines = QString::fromLatin1(payload)
                           .split(QRegularExpression(QStringLiteral("[\\r\\n]+")),
                                  Qt::SkipEmptyParts);
    for (auto const& line : lines) {
        auto const text = line.toUpper();
        if (!text.contains(expectedDx)) {
            continue;
        }
        if (text.contains(QStringLiteral("<%1>").arg(fullMyCall))
            || (!baseMyCall.isEmpty() && text.contains(QStringLiteral("<%1>").arg(baseMyCall)))
            || text.contains(QStringLiteral("DX DE %1").arg(fullMyCall))
            || (!baseMyCall.isEmpty() && text.contains(QStringLiteral("DX DE %1").arg(baseMyCall)))) {
            return true;
        }
    }
    return false;
}

bool consumeTelnetClusterPayload(QTcpSocket* socket,
                                 QByteArray* pending,
                                 QByteArray* buffer,
                                 QByteArray raw)
{
    if (!socket || !buffer) {
        return false;
    }
    auto appendPayload = [buffer](char value) {
        if (buffer->size() >= kMaxVerifiedSpotBufferBytes) {
            return false;
        }
        buffer->append(value);
        return true;
    };
    auto storePending = [pending, &raw](int start) {
        if (!pending) {
            return true;
        }
        QByteArray const remainder = raw.mid(start);
        if (remainder.size() > kMaxVerifiedSpotPendingBytes) {
            return false;
        }
        *pending = remainder;
        return true;
    };
    if (pending && !pending->isEmpty()) {
        raw.prepend(*pending);
        pending->clear();
    }

    for (int i = 0; i < raw.size();) {
        auto const byte = static_cast<unsigned char>(raw.at(i));
        if (byte != 0xFF) {
            if (!appendPayload(raw.at(i))) {
                return false;
            }
            ++i;
            continue;
        }

        if (i + 1 >= raw.size()) {
            if (!storePending(i)) {
                return false;
            }
            break;
        }

        auto const cmd = static_cast<unsigned char>(raw.at(i + 1));
        if (cmd == 0xFF) {
            if (!appendPayload(char(0xFF))) {
                return false;
            }
            i += 2;
            continue;
        }

        if (cmd == 0xFA) {
            int end = -1;
            for (int j = i + 2; j + 1 < raw.size(); ++j) {
                if (static_cast<unsigned char>(raw.at(j)) == 0xFF
                    && static_cast<unsigned char>(raw.at(j + 1)) == 0xF0) {
                    end = j + 2;
                    break;
                }
            }
            if (end < 0) {
                if (!storePending(i)) {
                    return false;
                }
                break;
            }
            i = end;
            continue;
        }

        if (cmd >= 0xFB && cmd <= 0xFE) {
            if (i + 2 >= raw.size()) {
                if (!storePending(i)) {
                    return false;
                }
                break;
            }

            auto const opt = static_cast<unsigned char>(raw.at(i + 2));
            char reply[3] = {char(0xFF), 0, char(opt)};
            bool const accepted = opt == 1 || opt == 3;
            if (cmd == 0xFB) {
                reply[1] = accepted ? char(0xFD) : char(0xFE);
            } else if (cmd == 0xFD) {
                reply[1] = accepted ? char(0xFB) : char(0xFC);
            } else {
                i += 3;
                continue;
            }

            socket->write(reply, 3);
            socket->flush();
            i += 3;
            continue;
        }

        i += 2;
    }
    return true;
}

void appendUniqueEndpoint(QList<QPair<QString, int>>& endpoints, const QString& host, int port)
{
    QString const normalizedHost = normalizeClusterHost(host);
    int const normalizedPort = qBound(1, port, 65535);
    if (normalizedHost.isEmpty()) {
        return;
    }

    QPair<QString, int> const endpoint {normalizedHost, normalizedPort};
    if (!endpoints.contains(endpoint)) {
        endpoints.append(endpoint);
    }
}
}

// ---------------------------------------------------------------------------
// Constructor / Destructor
// ---------------------------------------------------------------------------

DecodiumDxCluster::DecodiumDxCluster(QObject* parent)
    : QObject(parent)
{
    m_refreshTimer = new QTimer(this);
    m_refreshTimer->setInterval(120000);
    connect(m_refreshTimer, &QTimer::timeout, this, [this]() {
        if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState) {
            m_socket->write("SHOW/DX 30\n");
            m_socket->flush();
        } else if (m_refreshTimer) {
            m_refreshTimer->stop();
        }
    });

    m_reconnectTimer = new QTimer(this);
    m_reconnectTimer->setSingleShot(true);
    m_reconnectTimer->setInterval(kReconnectDelayMs);
    connect(m_reconnectTimer, &QTimer::timeout, this, [this]() {
        if (m_manualDisconnect || m_connected || m_connectSequenceActive) {
            return;
        }
        if (m_socket && m_socket->state() != QAbstractSocket::UnconnectedState) {
            return;
        }
        if (m_callsign.trimmed().isEmpty()) {
            setLastStatus(tr("Disconnected: callsign missing, auto-reconnect skipped."));
            emit statusUpdate(tr("DX Cluster auto-reconnect skipped: callsign missing."));
            return;
        }
        emit statusUpdate(tr("DX Cluster auto-reconnect starting."));
        connectCluster();
    });

    m_spotModel = new DxClusterSpotModel(this);

    m_spotsChangedTimer = new QTimer(this);
    m_spotsChangedTimer->setSingleShot(true);
    connect(m_spotsChangedTimer, &QTimer::timeout, this, [this]() {
        m_pendingSpotsChangedCount = 0;
        emit spotsChanged();
    });

    loadSettings();
}

DecodiumDxCluster::~DecodiumDxCluster()
{
    if (m_refreshTimer) {
        m_refreshTimer->stop();
    }
    if (m_connectTimeoutTimer) {
        m_connectTimeoutTimer->stop();
    }
    if (m_reconnectTimer) {
        m_reconnectTimer->stop();
    }
    if (m_spotsChangedTimer) {
        m_spotsChangedTimer->stop();
    }

    // Disconnect cleanly without emitting Qt signals during destruction.
    if (m_socket) {
        m_socket->disconnect();  // disconnect all Qt signal-slot connections
        if (m_socket->state() != QAbstractSocket::UnconnectedState) {
            m_socket->abort();
        }
        delete m_socket;
        m_socket = nullptr;
    }
}

void DecodiumDxCluster::setOfflineMode(bool offline)
{
    if (m_offlineMode == offline) {
        return;
    }
    m_offlineMode = offline;
    if (offline) {
        m_manualDisconnect = true;
        m_connectSequenceActive = false;
        if (m_connectTimeoutTimer) m_connectTimeoutTimer->stop();
        if (m_refreshTimer) m_refreshTimer->stop();
        if (m_reconnectTimer) m_reconnectTimer->stop();
        for (QTcpSocket* socket : findChildren<QTcpSocket*>()) {
            if (socket) socket->abort();
        }
        if (m_connected) {
            m_connected = false;
            emit connectedChanged();
        }
        setLastStatus(tr("DX Cluster paused by Decodium Offline mode (local setting)"));
    } else {
        m_manualDisconnect = false;
        setLastStatus(tr("DX Cluster ready; connect when requested"));
    }
    emit offlineModeChanged();
}

void DecodiumDxCluster::ensureSocket()
{
    if (!m_socket) {
        m_socket = new QTcpSocket(this);
        connect(m_socket, &QTcpSocket::connected,
                this,     &DecodiumDxCluster::onConnected);
        connect(m_socket, &QTcpSocket::disconnected,
                this,     &DecodiumDxCluster::onDisconnected);
        connect(m_socket, &QTcpSocket::readyRead,
                this,     &DecodiumDxCluster::onReadyRead);
        connect(m_socket, &QAbstractSocket::errorOccurred,
                this,     &DecodiumDxCluster::onError);
    }

    if (!m_connectTimeoutTimer) {
        m_connectTimeoutTimer = new QTimer(this);
        m_connectTimeoutTimer->setSingleShot(true);
        connect(m_connectTimeoutTimer, &QTimer::timeout, this, [this]() {
            if (!m_connectSequenceActive || !m_socket
                || m_socket->state() != QAbstractSocket::ConnectingState) {
                return;
            }

            m_ignoreNextSocketError = true;
            QString const reason = tr("Connection timeout");
            m_socket->abort();
            if (!tryNextConnectionCandidate(reason)) {
                setLastStatus(tr("Error: %1").arg(reason));
                emit errorOccurred(tr("DX Cluster not reachable: %1").arg(reason));
            }
        });
    }
}

void DecodiumDxCluster::sendLogin()
{
    if (m_offlineMode || !m_socket || m_loginSent || m_callsign.trimmed().isEmpty()) {
        return;
    }

    QString const fullCall = m_callsign.trimmed().toUpper();
    QString const login = loginCallForCluster(fullCall);
    if (login.isEmpty()) {
        setLastStatus(tr("Callsign not usable for cluster login: %1").arg(fullCall));
        emit errorOccurred(tr("Callsign not usable for cluster login: %1").arg(fullCall));
        return;
    }
    m_socket->write((login + QStringLiteral("\r\n")).toUtf8());
    m_loginSent = true;
    setLastStatus(fullCall == login
                      ? tr("Login sent as %1").arg(login)
                      : tr("Login sent as %1 (station %2)").arg(login, fullCall));
    emit statusUpdate(fullCall == login
                          ? tr("Login sent (%1).").arg(login)
                          : tr("Login sent (%1, station %2).").arg(login, fullCall));

    // Dopo login, richiedi dump storico via SHOW/DX.
    // dxspider la documentazione ufficiale usa il nome esteso.
    // Delay 8s per dare al server tempo di processare login + banner.
    QTimer::singleShot(8000, this, [this]() {
        if (!m_offlineMode && m_socket
            && m_socket->state() == QAbstractSocket::ConnectedState) {
            QByteArray cmd = "SHOW/DX 30\n";
            qint64 written = m_socket->write(cmd);
            m_socket->flush();
            emit statusUpdate(QStringLiteral("Sent SHOW/DX 30 (bytes=%1)").arg(written));
        }
    });
    // Refresh periodico ogni 2 min: un solo timer per istanza, riusato tra reconnect.
    if (m_refreshTimer && !m_refreshTimer->isActive()) {
        m_refreshTimer->start();
    }
}

void DecodiumDxCluster::scheduleReconnect(const QString& reason)
{
    if (m_offlineMode || m_manualDisconnect || m_callsign.trimmed().isEmpty()) {
        return;
    }
    if (!m_reconnectTimer || m_reconnectTimer->isActive()) {
        return;
    }

    QString const detail = reason.trimmed().isEmpty() ? tr("connection closed") : reason.trimmed();
    setLastStatus(tr("Disconnected: %1. Reconnecting in %2 s...")
                      .arg(detail, QString::number(kReconnectDelayMs / 1000)));
    emit statusUpdate(tr("DX Cluster disconnected: %1. Reconnecting in %2 s...")
                          .arg(detail, QString::number(kReconnectDelayMs / 1000)));
    m_reconnectTimer->start();
}

QString DecodiumDxCluster::endpointLabel(const QString& host, int port) const
{
    return QStringLiteral("%1:%2").arg(host, QString::number(port));
}

QList<QPair<QString, int>> DecodiumDxCluster::buildConnectionCandidates(const QString& host, int port) const
{
    QList<QPair<QString, int>> endpoints;

    QString const normalizedHost = normalizeClusterHost(host);
    int const normalizedPort = qBound(1, port, 65535);

    auto appendCommonPorts = [&endpoints](const QString& endpointHost, int preferredPort) {
        appendUniqueEndpoint(endpoints, endpointHost, preferredPort);
        if (preferredPort != 8000) {
            appendUniqueEndpoint(endpoints, endpointHost, 8000);
        }
        if (preferredPort != 7300) {
            appendUniqueEndpoint(endpoints, endpointHost, 7300);
        }
    };

    if (!normalizedHost.isEmpty() && !isDeprecatedClusterEndpoint(normalizedHost, normalizedPort)) {
        bool const knownNode = normalizedHost.compare(kPrimaryClusterHost, Qt::CaseInsensitive) == 0
            || normalizedHost.compare(kSecondaryClusterHost, Qt::CaseInsensitive) == 0;
        if (knownNode) {
            appendCommonPorts(normalizedHost, normalizedPort);
        } else {
            appendUniqueEndpoint(endpoints, normalizedHost, normalizedPort);
        }
    }

    appendCommonPorts(kPrimaryClusterHost, kPrimaryClusterPort);
    appendCommonPorts(kSecondaryClusterHost, kSecondaryClusterPort);

    return endpoints;
}

bool DecodiumDxCluster::tryNextConnectionCandidate(const QString& failureReason)
{
    if (m_connectTimeoutTimer) {
        m_connectTimeoutTimer->stop();
    }

    if (!m_connectSequenceActive) {
        return false;
    }

    if (m_connectionCandidateIndex >= 0
        && m_connectionCandidateIndex < m_connectionCandidates.size()) {
        emit statusUpdate(tr("Connection to %1 failed: %2")
                              .arg(endpointLabel(m_activeHost, m_activePort), failureReason));
    }

    ++m_connectionCandidateIndex;
    if (m_connectionCandidateIndex >= m_connectionCandidates.size()) {
        m_connectSequenceActive = false;
        m_activeHost.clear();
        m_activePort = 0;
        return false;
    }

    ensureSocket();

    auto const& endpoint = m_connectionCandidates.at(m_connectionCandidateIndex);
    m_activeHost = endpoint.first;
    m_activePort = endpoint.second;
    m_loginSent = false;
    m_rxBuf.clear();
    m_ignoreNextSocketError = false;

    if (m_socket->state() != QAbstractSocket::UnconnectedState) {
        m_socket->abort();
    }

    setLastStatus(tr("Connecting to %1...").arg(endpointLabel(m_activeHost, m_activePort)));
    emit statusUpdate(tr("Connecting to %1 …").arg(endpointLabel(m_activeHost, m_activePort)));
    m_socket->connectToHost(m_activeHost, static_cast<quint16>(m_activePort));
    if (m_connectTimeoutTimer) {
        m_connectTimeoutTimer->start(kConnectTimeoutMs);
    }
    return true;
}

// ---------------------------------------------------------------------------
// Public slots
// ---------------------------------------------------------------------------

void DecodiumDxCluster::connectCluster()
{
    if (m_offlineMode) {
        setLastStatus(tr("DX Cluster paused by Decodium Offline mode. Resume online services to connect."));
        emit statusUpdate(tr("DX Cluster paused by Decodium Offline mode. Resume online services to connect."));
        return;
    }
    if (m_reconnectTimer) {
        m_reconnectTimer->stop();
    }

    if (m_socket && m_socket->state() != QAbstractSocket::UnconnectedState) {
        setLastStatus(tr("Already connected or connecting."));
        emit statusUpdate(tr("Already connected or connecting."));
        return;
    }

    if (m_callsign.trimmed().isEmpty()) {
        setLastStatus(tr("Callsign not set. Please set your callsign in Station."));
        emit errorOccurred(tr("Callsign not set. Please set your callsign before connecting."));
        return;
    }

    ensureSocket();

    int portFromHost = 0;
    QString normalizedHost = normalizeClusterHost(m_host, &portFromHost);
    int normalizedPort = portFromHost > 0 ? portFromHost : m_port;
    normalizedPort = qBound(1, normalizedPort > 0 ? normalizedPort : kPrimaryClusterPort, 65535);

    if (isDeprecatedClusterEndpoint(normalizedHost, normalizedPort)) {
        normalizedHost = kPrimaryClusterHost;
        normalizedPort = kPrimaryClusterPort;
        emit statusUpdate(tr("Configured cluster endpoint is legacy/read-only. Using %1 instead.")
                              .arg(endpointLabel(normalizedHost, normalizedPort)));
    }

    if (normalizedHost.isEmpty()) {
        normalizedHost = kPrimaryClusterHost;
    }

    bool settingsChanged = false;
    if (m_host.compare(normalizedHost, Qt::CaseInsensitive) != 0) {
        m_host = normalizedHost;
        emit hostChanged();
        settingsChanged = true;
    }
    if (m_port != normalizedPort) {
        m_port = normalizedPort;
        emit portChanged();
        settingsChanged = true;
    }
    if (settingsChanged) {
        saveSettings();
    }

    m_manualDisconnect = false;
    m_connected = false;
    emit connectedChanged();
    m_connectionCandidates = buildConnectionCandidates(m_host, m_port);
    m_connectionCandidateIndex = -1;
    m_connectSequenceActive = true;
    if (!tryNextConnectionCandidate(tr("No specific reason"))) {
        m_connectSequenceActive = false;
        setLastStatus(tr("Error: no valid DX Cluster endpoint"));
        emit errorOccurred(tr("DX Cluster configuration is invalid."));
    }
}

void DecodiumDxCluster::disconnectCluster()
{
    if (!m_socket || m_socket->state() == QAbstractSocket::UnconnectedState) {
        return;
    }

    m_manualDisconnect = true;
    m_connectSequenceActive = false;
    if (m_connectTimeoutTimer) {
        m_connectTimeoutTimer->stop();
    }
    if (m_refreshTimer) {
        m_refreshTimer->stop();
    }
    if (m_reconnectTimer) {
        m_reconnectTimer->stop();
    }

    // Politely say goodbye first (best-effort, non-blocking).
    if (!m_offlineMode && m_socket->state() == QAbstractSocket::ConnectedState) {
        m_socket->write(QByteArray("BYE\r\n"));
        m_socket->flush();
    }

    m_socket->disconnectFromHost();
    // onDisconnected() will reset m_connected.
}

void DecodiumDxCluster::sendCommand(const QString& cmd)
{
    if (m_offlineMode) {
        emit errorOccurred(tr("Cannot send command in Offline mode."));
        return;
    }
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState) {
        emit errorOccurred(tr("Cannot send command: not connected."));
        return;
    }
    QString line = cmd.trimmed() + "\r\n";
    m_socket->write(line.toUtf8());
}

bool DecodiumDxCluster::sendSpot(const QString& dxCall, double freqKhz, const QString& comment)
{
    if (m_offlineMode) {
        emit errorOccurred(tr("Cannot send spot in Offline mode."));
        return false;
    }
    QString call = dxCall.trimmed().toUpper();
    if (call.isEmpty() || freqKhz <= 0.0) {
        emit errorOccurred(tr("Cannot send spot: invalid call or frequency."));
        return false;
    }

    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState || !m_connected) {
        emit errorOccurred(tr("Cannot send spot: not connected."));
        return false;
    }

    QString spotComment = comment.simplified();
    spotComment.replace(QRegularExpression(QStringLiteral("[\\r\\n]+")), QStringLiteral(" "));
    if (spotComment.isEmpty()) {
        spotComment = QStringLiteral("Decodium");
    }
    if (spotComment.size() > 80) {
        spotComment = spotComment.left(80).trimmed();
    }

    QString const freq = QString::number(freqKhz, 'f', 1);
    QString const line = QStringLiteral("DX %1 %2 %3\r\n").arg(freq, call, spotComment);
    qint64 const written = m_socket->write(line.toUtf8());
    if (written < 0) {
        QString const msg = tr("Cannot send spot: %1").arg(m_socket->errorString());
        emit errorOccurred(msg);
        return false;
    }
    m_socket->flush();
    setLastStatus(tr("Spot sent: %1 %2 kHz").arg(call, freq));
    emit statusUpdate(tr("Spot sent: %1 %2 kHz").arg(call, freq));
    return true;
}

bool DecodiumDxCluster::submitSpotVerified(const QString& dxCall, double freqKhz, const QString& comment)
{
    if (m_offlineMode) {
        emit errorOccurred(tr("Cannot send spot in Offline mode."));
        return false;
    }
    QString call = baseCallForClusterCheck(dxCall);
    if (call.isEmpty() || freqKhz <= 0.0) {
        emit errorOccurred(tr("Cannot send spot: invalid call or frequency."));
        return false;
    }

    QString myCall = loginCallForCluster(m_callsign);
    if (myCall.isEmpty()) {
        emit errorOccurred(tr("Cannot send spot: callsign not set."));
        return false;
    }

    int portFromHost = 0;
    QString host = m_activeHost.isEmpty() ? normalizeClusterHost(m_host, &portFromHost) : m_activeHost;
    int port = m_activePort > 0 ? m_activePort : (portFromHost > 0 ? portFromHost : m_port);
    port = qBound(1, port > 0 ? port : kPrimaryClusterPort, 65535);
    if (host.isEmpty()) {
        host = kPrimaryClusterHost;
    }

    if (isDeprecatedClusterEndpoint(host, port)) {
        QString const msg = tr("AutoSpot skipped: %1:%2 is read-only. Configure a writable DX cluster endpoint.")
                                .arg(host, QString::number(port));
        setLastStatus(msg);
        emit errorOccurred(msg);
        return false;
    }

    QString spotComment = comment.simplified();
    spotComment.replace(QRegularExpression(QStringLiteral("[\\r\\n]+")), QStringLiteral(" "));
    if (spotComment.isEmpty()) {
        spotComment = QStringLiteral("Decodium");
    }
    if (spotComment.size() > 80) {
        spotComment = spotComment.left(80).trimmed();
    }

    QString const freq = QString::number(freqKhz, 'f', 1);
    QString const spotLine = QStringLiteral("DX %1 %2 %3\r\n").arg(freq, call, spotComment);
    QString const verifyCommand = QStringLiteral("show/dx 200 by %1\r\n").arg(myCall);

    auto* socket = new QTcpSocket(this);
    auto* timeout = new QTimer(socket);
    timeout->setSingleShot(true);
    timeout->setInterval(22000);

    socket->setProperty("decodium_verified_spot", true);
    socket->setProperty("spot_done", false);
    socket->setProperty("login_sent", false);
    socket->setProperty("login_prompt_seen", false);
    socket->setProperty("spot_sent", false);
    socket->setProperty("spot_response_logged", false);
    socket->setProperty("verify_pending", false);
    socket->setProperty("verify_sent", false);
    socket->setProperty("verify_response_logged", false);
    socket->setProperty("cluster_buffer", QByteArray {});
    socket->setProperty("cluster_telnet_pending", QByteArray {});
    socket->setProperty("spot_call", call);
    socket->setProperty("spot_host", host);
    socket->setProperty("spot_port", port);

    QPointer<DecodiumDxCluster> guard {this};
    auto finishSpot = [guard, socket, timeout](bool success, QString const& detail, QString const& traceTag) {
        if (!socket || socket->property("spot_done").toBool()) {
            return;
        }

        socket->setProperty("spot_done", true);
        timeout->stop();

        QString const callText = socket->property("spot_call").toString();
        QString const hostText = socket->property("spot_host").toString();
        int const portValue = socket->property("spot_port").toInt();
        QString message;
        if (success && traceTag == QStringLiteral("UNCONFIRMED")) {
            message = QObject::tr("AutoSpot submitted for %1 on %2:%3")
                          .arg(callText, hostText, QString::number(portValue));
        } else if (success) {
            message = QObject::tr("AutoSpot verified for %1 on %2:%3")
                          .arg(callText, hostText, QString::number(portValue));
        } else {
            message = QObject::tr("AutoSpot rejected for %1 on %2:%3")
                          .arg(callText, hostText, QString::number(portValue));
        }
        if (!detail.isEmpty()) {
            message += QStringLiteral(" (%1)").arg(detail);
        }

        appendDxClusterTrace(QStringLiteral("%1 %2").arg(traceTag, message));
        qInfo().noquote() << "[DxCluster]" << traceTag << message;
        if (guard) {
            guard->setLastStatus(message);
            if (success) {
                emit guard->statusUpdate(message);
            } else {
                emit guard->errorOccurred(message);
            }
        }

        if (socket->state() == QAbstractSocket::ConnectedState) {
            socket->write(QByteArrayLiteral("bye\r\n"));
            socket->flush();
            socket->disconnectFromHost();
        } else {
            socket->deleteLater();
        }
    };

    connect(timeout, &QTimer::timeout, socket, [socket, finishSpot] {
        QString const detail = clusterPayloadSummary(socket->property("cluster_buffer").toByteArray());
        finishSpot(false,
                   detail.isEmpty()
                       ? QObject::tr("timeout waiting for cluster response")
                       : QObject::tr("timeout waiting for cluster response: %1").arg(detail),
                   QStringLiteral("TIMEOUT"));
    });

    connect(socket, &QAbstractSocket::errorOccurred, socket,
            [socket, finishSpot](QAbstractSocket::SocketError) {
        if (socket->property("spot_done").toBool()) {
            return;
        }
        finishSpot(false, socket->errorString(), QStringLiteral("ERROR"));
    });

    connect(socket, &QTcpSocket::connected, socket, [timeout, host, port, call, freq, spotLine] {
        appendDxClusterTrace(QStringLiteral("SUBMIT %1:%2 | %3")
                                 .arg(host, QString::number(port), spotLine.trimmed()));
        qInfo().noquote() << "[DxCluster] AutoSpot submit"
                          << QStringLiteral("%1:%2").arg(host, QString::number(port))
                          << call << freq;
        timeout->start();
    });

    connect(socket, &QTcpSocket::readyRead, socket,
            [socket, timeout, myCall, call, spotLine, verifyCommand, finishSpot] {
        QByteArray buffer = socket->property("cluster_buffer").toByteArray();
        QByteArray pending = socket->property("cluster_telnet_pending").toByteArray();
        while (socket->bytesAvailable() > 0) {
            qint64 const chunkSize = qMin(socket->bytesAvailable(), kVerifiedSpotReadChunkBytes);
            QByteArray const raw = socket->read(chunkSize);
            if (raw.isEmpty()) {
                break;
            }
            if (!consumeTelnetClusterPayload(socket, &pending, &buffer, raw)) {
                socket->setProperty("cluster_telnet_pending", QByteArray {});
                socket->setProperty("cluster_buffer", QByteArray {});
                finishSpot(false,
                           QObject::tr("cluster verification response exceeded the safety limit"),
                           QStringLiteral("OVERFLOW"));
                return;
            }
        }
        socket->setProperty("cluster_telnet_pending", pending);
        socket->setProperty("cluster_buffer", buffer);

        QString rejectionDetail;
        if (clusterPayloadHasRejection(buffer, &rejectionDetail)) {
            finishSpot(false, rejectionDetail, QStringLiteral("REJECT"));
            return;
        }

        if (!socket->property("login_sent").toBool()) {
            if (!payloadContainsClusterLoginPrompt(buffer) && !payloadContainsClusterPrompt(buffer)) {
                return;
            }
            QString const trace = clusterPayloadTrace(buffer);
            appendDxClusterTrace(QStringLiteral("LOGIN-PROMPT %1").arg(trace));
            qInfo().noquote() << "[DxCluster] LOGIN-PROMPT" << trace;
            socket->write((myCall + QStringLiteral("\r\n")).toUtf8());
            socket->flush();
            socket->setProperty("login_sent", true);
            socket->setProperty("cluster_buffer", QByteArray {});
            timeout->start();
            return;
        }

        if (!socket->property("login_prompt_seen").toBool()) {
            if (!payloadContainsClusterPrompt(buffer)) {
                return;
            }
            QString const trace = clusterPayloadTrace(buffer);
            appendDxClusterTrace(QStringLiteral("LOGIN-OK %1").arg(trace));
            qInfo().noquote() << "[DxCluster] LOGIN-OK" << trace;
            socket->write(spotLine.toUtf8());
            socket->flush();
            appendDxClusterTrace(QStringLiteral("SPOT-TX %1").arg(spotLine.trimmed()));
            qInfo().noquote() << "[DxCluster] SPOT-TX" << spotLine.trimmed();
            socket->setProperty("login_prompt_seen", true);
            socket->setProperty("spot_sent", true);
            socket->setProperty("cluster_buffer", QByteArray {});
            timeout->start();
            return;
        }

        if (!socket->property("spot_sent").toBool()) {
            return;
        }

        if (!socket->property("verify_sent").toBool()) {
            if (socket->property("verify_pending").toBool()) {
                return;
            }
            if (!socket->property("spot_response_logged").toBool()) {
                QString const trace = clusterPayloadTrace(buffer);
                if (!trace.isEmpty()) {
                    appendDxClusterTrace(QStringLiteral("SPOT-RX %1").arg(trace));
                    qInfo().noquote() << "[DxCluster] SPOT-RX" << trace;
                    socket->setProperty("spot_response_logged", true);
                }
            }
            if (!payloadContainsClusterPrompt(buffer)) {
                return;
            }

            timeout->start();
            socket->setProperty("verify_pending", true);

            QTimer::singleShot(5000, socket, [socket, timeout, verifyCommand, myCall, call, finishSpot] {
                if (socket->property("spot_done").toBool()) {
                    return;
                }
                socket->write(verifyCommand.toUtf8());
                socket->flush();
                appendDxClusterTrace(QStringLiteral("VERIFY-TX %1").arg(verifyCommand.trimmed()));
                qInfo().noquote() << "[DxCluster] VERIFY-TX" << verifyCommand.trimmed();
                socket->setProperty("verify_pending", false);
                socket->setProperty("verify_sent", true);
                socket->setProperty("verify_response_logged", false);
                socket->setProperty("cluster_buffer", QByteArray {});
                timeout->start();

                QTimer::singleShot(6000, socket, [socket, myCall, call, finishSpot] {
                    if (socket->property("spot_done").toBool()) {
                        return;
                    }
                    QByteArray const verifyBuffer = socket->property("cluster_buffer").toByteArray();
                    if (!socket->property("verify_response_logged").toBool()) {
                        QString const trace = clusterPayloadTrace(verifyBuffer);
                        if (!trace.isEmpty()) {
                            appendDxClusterTrace(QStringLiteral("VERIFY-RX %1").arg(trace));
                            qInfo().noquote() << "[DxCluster] VERIFY-RX" << trace;
                        }
                        socket->setProperty("verify_response_logged", true);
                    }
                    if (clusterPayloadShowsSubmittedSpot(myCall, call, verifyBuffer)) {
                        finishSpot(true, QObject::tr("published in show/dx"), QStringLiteral("VERIFIED"));
                    } else {
                        finishSpot(true,
                                   QObject::tr("node accepted the command; show/dx did not echo it yet"),
                                   QStringLiteral("UNCONFIRMED"));
                    }
                });
            });
            return;
        }

        if (!socket->property("verify_response_logged").toBool()) {
            QString const trace = clusterPayloadTrace(buffer);
            if (!trace.isEmpty()) {
                appendDxClusterTrace(QStringLiteral("VERIFY-RX %1").arg(trace));
                qInfo().noquote() << "[DxCluster] VERIFY-RX" << trace;
                socket->setProperty("verify_response_logged", true);
            }
        }
        if (clusterPayloadShowsSubmittedSpot(myCall, call, buffer)) {
            finishSpot(true, QObject::tr("published in show/dx"), QStringLiteral("VERIFIED"));
        }
    });

    connect(socket, &QTcpSocket::disconnected, socket, [socket, finishSpot] {
        if (!socket->property("spot_done").toBool()) {
            QString const detail = clusterPayloadSummary(socket->property("cluster_buffer").toByteArray());
            finishSpot(false,
                       detail.isEmpty()
                           ? QObject::tr("connection closed before cluster confirmation")
                           : QObject::tr("connection closed before cluster confirmation: %1").arg(detail),
                       QStringLiteral("DROP"));
            return;
        }
        socket->deleteLater();
    });

    setLastStatus(tr("AutoSpot verification started for %1 on %2:%3")
                      .arg(call, host, QString::number(port)));
    socket->connectToHost(host, static_cast<quint16>(port));
    return true;
}

void DecodiumDxCluster::clearSpots()
{
    m_spots.clear();
    if (m_spotModel)
        m_spotModel->clear();
    scheduleSpotsChanged(0);
}

void DecodiumDxCluster::appendSpot(const QVariantMap& spot)
{
    // Elenco a capienza fissa: i piu' vecchi escono dalla testa.
    while (m_spots.size() >= k_maxSpots)
        removeSpotAt(0);
    m_spots.append(spot);
    if (m_spotModel)
        m_spotModel->append(spot);
}

void DecodiumDxCluster::removeSpotAt(int index)
{
    if (index < 0 || index >= m_spots.size())
        return;
    m_spots.removeAt(index);
    if (m_spotModel)
        m_spotModel->removeAt(index);
}

void DecodiumDxCluster::injectSpot(const QVariantMap& spot)
{
    const QString call = spot.value(QStringLiteral("dxCall")).toString();
    const QString band = spot.value(QStringLiteral("band")).toString();
    const QString mode = spot.value(QStringLiteral("mode")).toString();
    if (call.isEmpty())
        return;
    for (int i = m_spots.size() - 1; i >= 0; --i) {
        const QVariantMap old = m_spots.at(i).toMap();
        if (old.value(QStringLiteral("dxCall")).toString() == call
            && old.value(QStringLiteral("band")).toString() == band
            && old.value(QStringLiteral("mode")).toString() == mode) {
            removeSpotAt(i);
        }
    }
    appendSpot(withSotaReference(spot));
    // Niente newSpot: quello e' per gli spot del nodo di Decodium (e per chi li
    // ritrasmette in rete locale), questi hanno gia' una loro strada.
    scheduleSpotsChanged();
}

// ---------------------------------------------------------------------------
// Private slots — socket events
// ---------------------------------------------------------------------------

void DecodiumDxCluster::onConnected()
{
    if (m_offlineMode) {
        if (m_socket) m_socket->abort();
        return;
    }
    if (m_connectTimeoutTimer) {
        m_connectTimeoutTimer->stop();
    }
    if (m_reconnectTimer) {
        m_reconnectTimer->stop();
    }
    m_connectSequenceActive = false;
    m_connected = true;
    emit connectedChanged();
    setLastStatus(tr("Connected to %1, waiting for login prompt...")
                      .arg(endpointLabel(m_activeHost, m_activePort)));
    emit statusUpdate(tr("Connected to %1. Waiting for login prompt...")
                          .arg(endpointLabel(m_activeHost, m_activePort)));
}

void DecodiumDxCluster::onDisconnected()
{
    if (m_connectTimeoutTimer) {
        m_connectTimeoutTimer->stop();
    }
    if (m_refreshTimer) {
        m_refreshTimer->stop();
    }

    bool const wasConnected = m_connected;
    m_connected = false;
    m_loginSent = false;
    m_rxBuf.clear();
    if (wasConnected) {
        emit connectedChanged();
    }

    if (m_connectSequenceActive) {
        return;
    }

    bool const willReconnect = !m_manualDisconnect && wasConnected;
    if (m_manualDisconnect) {
        m_manualDisconnect = false;
    } else if (willReconnect) {
        scheduleReconnect(tr("remote host closed the connection"));
    }

    if (!willReconnect) {
        setLastStatus(tr("Disconnected"));
        emit statusUpdate(tr("Disconnected from DX cluster."));
    }
}

void DecodiumDxCluster::onReadyRead()
{
    if (m_offlineMode) {
        if (m_socket) m_socket->abort();
        return;
    }
    if (!m_socket) return;

    // Append all available bytes to the receive buffer.
    m_rxBuf += QString::fromUtf8(m_socket->readAll());
    if (m_rxBuf.size() > kMaxRxBufferChars) {
        m_rxBuf = m_rxBuf.right(kMaxRxBufferChars);
        emit statusUpdate(tr("DX Cluster receive buffer was trimmed after an unterminated server response."));
    }

    if (!m_loginSent && bufferContainsClusterPrompt(m_rxBuf)) {
        sendLogin();
    }

    // Process every complete line (terminated by \n).
    // We handle both \r\n and bare \n.
    int pos = 0;
    while (true) {
        int lf = m_rxBuf.indexOf('\n', pos);
        if (lf < 0) break;

        // Extract the line, stripping trailing \r if present.
        QString line = m_rxBuf.mid(pos, lf - pos);
        if (line.endsWith('\r'))
            line.chop(1);

        pos = lf + 1;

        if (!line.isEmpty())
            processLine(line);
    }

    // Keep only the unprocessed tail in the buffer.
    m_rxBuf = m_rxBuf.mid(pos);
}

void DecodiumDxCluster::onError(QAbstractSocket::SocketError socketError)
{
    if (m_ignoreNextSocketError) {
        m_ignoreNextSocketError = false;
        return;
    }

    if (m_connectTimeoutTimer) {
        m_connectTimeoutTimer->stop();
    }

    const QString fallback = m_socket ? m_socket->errorString() : tr("Unknown socket error");
    const QString msg = socketErrorMessage(socketError, fallback);

    if (m_connectSequenceActive && !m_connected && tryNextConnectionCandidate(msg)) {
        return;
    }

    bool const wasConnected = m_connected;
    m_connectSequenceActive = false;
    m_connected = false;
    m_loginSent = false;
    if (wasConnected) {
        emit connectedChanged();
    }
    bool const willReconnect = wasConnected && !m_manualDisconnect;
    if (willReconnect) {
        // 1.0.470 iu8lmc — niente popup modale se c'e' auto-reconnect in corso.
        // Prima onError emetteva SEMPRE errorOccurred() (popup "DX Cluster /
        // Errore socket: The remote host closed the connection") anche quando il
        // server chiudeva la connessione e l'app si stava gia' riconnettendo da
        // sola (10s) → interrompeva l'utente in mezzo a un QSO. Ora la
        // disconnessione temporanea usa solo lo statusUpdate non-invasivo emesso
        // da scheduleReconnect(); il popup resta SOLO per errori fatali senza
        // reconnect (ramo else), coerente con onDisconnected().
        scheduleReconnect(msg);
    } else {
        setLastStatus(tr("Error: %1").arg(msg));
        emit errorOccurred(tr("Socket error: %1").arg(msg));
    }
}

// ---------------------------------------------------------------------------
// Private helpers
// ---------------------------------------------------------------------------

void DecodiumDxCluster::scheduleSpotsChanged(int delayMs)
{
    ++m_pendingSpotsChangedCount;
    if (!m_spotsChangedTimer || delayMs <= 0) {
        if (m_spotsChangedTimer) {
            m_spotsChangedTimer->stop();
        }
        m_pendingSpotsChangedCount = 0;
        emit spotsChanged();
        return;
    }

    if (!m_spotsChangedTimer->isActive()) {
        m_spotsChangedTimer->start(delayMs);
    }
}

void DecodiumDxCluster::processLine(const QString& line)
{
    // ---- Login prompt detection ----
    // Cluster servers typically send something like:
    //   "login: ", "Please enter your call: ", "your callsign: ", etc.
    if (!m_loginSent) {
        const QString lower = line.toLower();
        if (lower.contains("login")   ||
            lower.contains("call")    ||
            lower.contains("please")) {
            sendLogin();
            return;
        }
    }

    // ---- DX spot line ----
    if (line.startsWith("DX de ", Qt::CaseInsensitive)) {
        QVariantMap spot = parseSpotLine(line);
        if (!spot.isEmpty()) {
            // Maintain a capped ring-buffer: remove oldest entries from front.
            spot = withSotaReference(spot);
            appendSpot(spot);
            emit newSpot(spot);
            scheduleSpotsChanged();
        }
        return;
    }

    // ---- SH/DX historical dump format ----
    // dxspider invia all'avvio l'output di "SH/DX 30":
    //   "  14182.0 AJ2I         8-May-2026 2131Z CQ USB             <EA5JMN>"
    // La riga non comincia con "DX de" ma contiene comunque uno spot
    // valido. Riconosciuta euristicamente: parte con freq numerica,
    // contiene <SPOTTER> in chiusura.
    static const QRegularExpression dumpRe(
        R"(^\s*(\d+\.?\d*)\s+(\S+)\s+\d{1,2}-[A-Za-z]{3}-\d{2,4}\s+(\d{4}Z)\s+(.*?)\s*<(\S+)>\s*$)"
    );
    QRegularExpressionMatch dumpM = dumpRe.match(line);
    if (dumpM.hasMatch()) {
        double const freqKhz = dumpM.captured(1).toDouble();
        if (freqKhz > 0.0) {
            QString const dxCall = dumpM.captured(2).toUpper();
            QString const time   = dumpM.captured(3);
            QString const comment= dumpM.captured(4).trimmed();
            QString const spotter= dumpM.captured(5).toUpper();

            QString mode;
            QString const cu = comment.toUpper();
            if      (cu.contains("FT8"))  mode = "FT8";
            else if (cu.contains("FT4"))  mode = "FT4";
            else if (cu.contains("FT2"))  mode = "FT2";
            else if (cu.contains("JS8"))  mode = "JS8";
            else if (cu.contains("JT65")) mode = "JT65";
            else if (cu.contains("JT9"))  mode = "JT9";
            else if (cu.contains("Q65"))  mode = "Q65";
            else if (cu.contains("CW"))   mode = "CW";
            else if (cu.contains("SSB"))  mode = "SSB";
            else if (cu.contains("USB") || cu.contains("LSB")) mode = "SSB";
            else                          mode = "DATA";

            QVariantMap spot;
            spot["spotter"]   = spotter;
            spot["dxCall"]    = dxCall;
            spot["frequency"] = freqKhz;
            spot["comment"]   = comment;
            spot["time"]      = time;
            spot["band"]      = bandFromFreq(freqKhz);
            spot["mode"]      = mode;
            spot["timestamp"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);

            spot = withSotaReference(spot);
            appendSpot(spot);
            emit newSpot(spot);
            scheduleSpotsChanged();
            return;
        }
    }

    // ---- Everything else → plain status update ----
    emit statusUpdate(line);
}

QVariantMap DecodiumDxCluster::parseSpotLine(const QString& line) const
{
    // Canonical DX-cluster spot format:
    //   DX de IK1XXX:    14074.0  JA1YYY        FT8 -12 dB  1234 Hz        1234Z JN12
    //          ^^^^^^    ^^^^^^^  ^^^^^^         ^^^^^^^^^^^^^^^^^^^^^^^^    ^^^^^
    //          spotter   freq     dxCall         comment                     time
    //
    // The regex is intentionally tolerant of variable whitespace.
    static const QRegularExpression re(
        R"(^DX de\s+(\S+?):\s+(\d+\.?\d*)\s+(\S+)\s+(.*?)\s+(\d{4}Z)\s*(.*)$)",
        QRegularExpression::CaseInsensitiveOption
    );

    const QRegularExpressionMatch m = re.match(line);
    if (!m.hasMatch()) {
        qDebug() << "[DxCluster] Could not parse spot line:" << line;
        return {};
    }

    const QString spotter   = m.captured(1).toUpper();
    const double  freqKhz   = m.captured(2).toDouble();
    if (freqKhz <= 0.0) return {};   // reject malformed frequency
    const QString dxCall    = m.captured(3).toUpper();
    const QString comment   = m.captured(4).trimmed();
    const QString time      = m.captured(5);          // e.g. "1234Z"
    // m.captured(6) → extra trailing info (locator, etc.) — kept in comment

    // Detect digital mode from the comment field.
    QString mode;
    const QString commentUpper = comment.toUpper();
    if      (commentUpper.contains("FT8"))  mode = "FT8";
    else if (commentUpper.contains("FT4"))  mode = "FT4";
    else if (commentUpper.contains("FT2"))  mode = "FT2";
    else if (commentUpper.contains("JS8"))  mode = "JS8";
    else if (commentUpper.contains("JT65")) mode = "JT65";
    else if (commentUpper.contains("JT9"))  mode = "JT9";
    else if (commentUpper.contains("Q65"))  mode = "Q65";
    else if (commentUpper.contains("CW"))   mode = "CW";
    else if (commentUpper.contains("SSB"))  mode = "SSB";
    else                                    mode = "DATA";

    QVariantMap spot;
    spot["spotter"]   = spotter;
    spot["dxCall"]    = dxCall;
    spot["frequency"] = freqKhz;
    spot["comment"]   = comment;
    spot["time"]      = time;
    spot["band"]      = bandFromFreq(freqKhz);
    spot["mode"]      = mode;
    // Use current UTC wall-clock time for sorting / display in the UI.
    spot["timestamp"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);

    return spot;
}

QString DecodiumDxCluster::bandFromFreq(double freqKhz) const
{
    return bandLabelFromFrequencyKhz(freqKhz);
}

QString DecodiumDxCluster::bandLabelFromFrequencyKhz(double freqKhz)
{
    // Boundaries chosen so that any frequency that falls within a standard
    // amateur allocation maps to the correct band name.
    struct BandRange
    {
        double lowerKhz;
        double upperKhz;
        char const* label;
    };

    static constexpr BandRange kRanges[] = {
        {  1800.0,   2000.0, "160M"},
        {  3500.0,   4000.0, "80M"},
        {  5060.0,   5450.0, "60M"},
        {  7000.0,   7300.0, "40M"},
        { 10100.0,  10150.0, "30M"},
        { 14000.0,  14350.0, "20M"},
        { 18068.0,  18168.0, "17M"},
        { 21000.0,  21450.0, "15M"},
        { 24890.0,  24990.0, "12M"},
        { 28000.0,  29700.0, "10M"},
        { 40000.0,  45000.0, "8M"},
        { 50000.0,  54000.0, "6M"},
        { 54000.0,  69900.0, "5M"},
        { 70000.0,  71000.0, "4M"},
        {144000.0, 148000.0, "2M"},
        {222000.0, 225000.0, "1.25M"},
        {420000.0, 450000.0, "70CM"},
    };

    for (auto const& range : kRanges) {
        if (freqKhz >= range.lowerKhz && freqKhz <= range.upperKhz) {
            return QString::fromLatin1(range.label);
        }
    }
    return QStringLiteral("UNK");
}

// ---------------------------------------------------------------------------
// Settings persistence
// ---------------------------------------------------------------------------

void DecodiumDxCluster::saveSettings()
{
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "Decodium", "Decodium3");
    beginConfiguredSettingsGroup(s);
    s.beginGroup("DXCluster");
    s.setValue("host",     m_host);
    s.setValue("port",     m_port);
    s.setValue("callsign", m_callsign);
    s.endGroup();
    s.setValue("DXClusterHost", m_host);
    s.setValue("DXClusterPort", m_port);
    if (!m_callsign.trimmed().isEmpty()) {
        s.setValue("DXClusterViewLogin", loginCallForCluster(m_callsign));
    }
}

void DecodiumDxCluster::loadSettings()
{
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "Decodium", "Decodium3");
    beginConfiguredSettingsGroup(s);
    QString loadedHost;
    int loadedPort = 0;
    QString loadedCallsign;

    s.beginGroup("DXCluster");
    if (s.contains("host")) {
        loadedHost = s.value("host").toString().trimmed();
    }
    if (s.contains("port")) {
        loadedPort = s.value("port").toInt();
    }
    if (s.contains("callsign")) {
        loadedCallsign = s.value("callsign").toString().trimmed();
    }
    s.endGroup();

    if (loadedHost.isEmpty()) {
        loadedHost = s.value("DXClusterHost").toString().trimmed();
    }
    if (loadedPort <= 0) {
        loadedPort = s.value("DXClusterPort", kPrimaryClusterPort).toInt();
    }
    if (loadedCallsign.isEmpty()) {
        loadedCallsign = s.value("DXClusterViewLogin").toString().trimmed();
    }
    if (loadedCallsign.isEmpty()) {
        loadedCallsign = s.value("MyCall").toString().trimmed();
    }

    int portFromHost = 0;
    loadedHost = normalizeClusterHost(loadedHost, &portFromHost);
    if (portFromHost > 0) {
        loadedPort = portFromHost;
    }
    if (loadedHost.isEmpty()) {
        loadedHost = kPrimaryClusterHost;
    }
    loadedPort = qBound(1, loadedPort > 0 ? loadedPort : kPrimaryClusterPort, 65535);

    if (isDeprecatedClusterEndpoint(loadedHost, loadedPort)) {
        loadedHost = kPrimaryClusterHost;
        loadedPort = kPrimaryClusterPort;
    }

    setHost(loadedHost);
    setPort(loadedPort);
    if (!loadedCallsign.isEmpty()) {
        setCallsign(loadedCallsign.trimmed().toUpper());
    }
}

void DecodiumDxCluster::setLastStatus(const QString& msg)
{
    if (m_lastStatus == msg) {
        return;
    }
    m_lastStatus = msg;
    emit lastStatusChanged();
}
