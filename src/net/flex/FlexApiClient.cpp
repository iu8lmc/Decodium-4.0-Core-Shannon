#include "FlexApiClient.h"

#include "FlexTrace.h"

#include <QElapsedTimer>
#include <QUuid>

namespace decodium::flex {

QMap<QString, QString> parseKeyValues(const QString& body)
{
    QMap<QString, QString> kvs;
    for (const QString& token : body.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        const int eq = token.indexOf(QLatin1Char('='));
        if (eq > 0)
            kvs.insert(token.left(eq), token.mid(eq + 1));
    }
    return kvs;
}

bool FlexApiClient::parseStatusLine(const QString& rest, QString* object, QMap<QString, QString>* kvs)
{
    const int bar = rest.indexOf(QLatin1Char('|'));
    if (bar < 0)
        return false;
    const QString body = rest.mid(bar + 1);
    // Le definizioni dei meter sono separate da '#', non da spazi, e le
    // descrizioni contengono spazi: "meter 7.src=SLC#7.num=0#7.nam=LEVEL#...".
    if (body.startsWith(QLatin1String("meter "))) {
        if (object)
            *object = QStringLiteral("meter");
        if (kvs) {
            kvs->clear();
            for (const QString& token : body.mid(6).split(QLatin1Char('#'), Qt::SkipEmptyParts)) {
                const int eq = token.indexOf(QLatin1Char('='));
                if (eq > 0)
                    kvs->insert(token.left(eq).trimmed(), token.mid(eq + 1).trimmed());
            }
        }
        return true;
    }
    // I nomi dei profili hanno spazi ("Default FHM-1"): "profile tx list=A^B C^D"
    // si legge come un valore solo, fino a fine riga.
    if (body.startsWith(QLatin1String("profile "))) {
        const QStringList head = body.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (head.size() >= 3) {
            const int eq = body.indexOf(QLatin1Char('='));
            const int firstSpace = body.indexOf(QLatin1Char(' '));
            const int secondSpace = body.indexOf(QLatin1Char(' '), firstSpace + 1);
            if (eq > secondSpace) {
                if (object)
                    *object = head.at(0) + QLatin1Char(' ') + head.at(1);
                if (kvs) {
                    kvs->clear();
                    kvs->insert(body.mid(secondSpace + 1, eq - secondSpace - 1), body.mid(eq + 1));
                }
                return true;
            }
        }
    }
    const QStringList parts = body.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (parts.isEmpty())
        return false;
    // L'oggetto e' di uno o due token ("transmit", "slice 0"): lo decide se il
    // secondo porta un '='.
    int nameTokens = 1;
    if (parts.size() > 1 && !parts.at(1).contains(QLatin1Char('=')))
        nameTokens = 2;
    if (object)
        *object = QStringList(parts.mid(0, nameTokens)).join(QLatin1Char(' '));
    if (kvs)
        *kvs = parseKeyValues(QStringList(parts.mid(nameTokens)).join(QLatin1Char(' ')));
    return true;
}

FlexApiClient::FlexApiClient(QObject* parent)
    : QObject(parent)
{
    connect(&m_socket, &QTcpSocket::connected,     this, &FlexApiClient::onConnected);
    connect(&m_socket, &QTcpSocket::disconnected,  this, &FlexApiClient::onDisconnected);
    connect(&m_socket, &QTcpSocket::readyRead,     this, &FlexApiClient::onReadyRead);
    connect(&m_socket, &QTcpSocket::errorOccurred, this, &FlexApiClient::onSocketError);

    // La radio lascia cadere un client che non sente: un ping ogni 5 s, come
    // fa SmartSDR.
    m_keepalive.setInterval(5000);
    connect(&m_keepalive, &QTimer::timeout, this, &FlexApiClient::onKeepalive);

    m_clientId = QUuid::createUuid().toString(QUuid::WithoutBraces);

    m_closeTimer.setSingleShot(true);
    connect(&m_closeTimer, &QTimer::timeout, this, [this] {
        if (m_closing)
            disconnectFromRadio();
    });
}

void FlexApiClient::flushBlocking(int timeoutMs)
{
    if (m_socket.state() != QAbstractSocket::ConnectedState)
        return;
    m_socket.flush();
    if (m_socket.bytesToWrite() > 0)
        m_socket.waitForBytesWritten(timeoutMs);
}

bool FlexApiClient::waitForReplies(int timeoutMs)
{
    if (m_socket.state() != QAbstractSocket::ConnectedState)
        return false;
    m_socket.flush();
    QElapsedTimer clock;
    clock.start();
    while (!m_pending.isEmpty() && clock.elapsed() < timeoutMs) {
        if (m_socket.bytesToWrite() > 0)
            m_socket.waitForBytesWritten(static_cast<int>(qMax<qint64>(1, timeoutMs - clock.elapsed())));
        if (m_socket.waitForReadyRead(static_cast<int>(qMax<qint64>(1, timeoutMs - clock.elapsed()))))
            onReadyRead();
        if (m_socket.state() != QAbstractSocket::ConnectedState)
            break;
    }
    return m_pending.isEmpty();
}

void FlexApiClient::closeAfterReplies(int timeoutMs)
{
    if (m_socket.state() != QAbstractSocket::ConnectedState || m_pending.isEmpty()) {
        disconnectFromRadio();
        return;
    }
    m_closing = true;
    m_keepalive.stop();
    m_closeTimer.start(timeoutMs);
}

FlexApiClient::~FlexApiClient()
{
    if (m_socket.state() != QAbstractSocket::UnconnectedState)
        m_socket.abort();
}

void FlexApiClient::setState(LinkState state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged();
}

void FlexApiClient::connectToHost(const QHostAddress& address, quint16 port)
{
    disconnectFromRadio();
    traceNote(QStringLiteral("mi collego a %1:%2 come \"%3\", ruolo %4")
                  .arg(address.toString())
                  .arg(port)
                  .arg(m_stationName)
                  .arg(m_role == Role::Gui     ? QStringLiteral("stazione GUI")
                     : m_role == Role::Bound   ? QStringLiteral("client secondario")
                                               : QStringLiteral("da se'")));
    setState(LinkState::Connecting);
    m_socket.connectToHost(address, port);
}

void FlexApiClient::disconnectFromRadio()
{
    m_closing = false;
    m_closeTimer.stop();
    m_keepalive.stop();
    m_roleTimer.stop();
    m_pending.clear();
    m_buffer.clear();
    m_handle = 0;
    m_registered = false;
    m_boundStation.clear();
    if (m_socket.state() != QAbstractSocket::UnconnectedState) {
        m_socket.disconnectFromHost();
        if (m_socket.state() != QAbstractSocket::UnconnectedState)
            m_socket.waitForDisconnected(500);
    }
    setState(LinkState::Disconnected);
}

quint32 FlexApiClient::send(const QString& command, Reply reply)
{
    if (m_socket.state() != QAbstractSocket::ConnectedState)
        return 0;

    const quint32 seq = ++m_sequence;
    if (reply)
        m_pending.insert(seq, std::move(reply));

    m_socket.write(QStringLiteral("C%1|%2\n").arg(seq).arg(command).toUtf8());
    // Il ping non si registra: riempirebbe il file di battiti.
    if (command != QLatin1String("ping"))
        traceSent(QStringLiteral("C%1|%2").arg(seq).arg(command));
    return seq;
}

void FlexApiClient::onConnected()
{
    // Non si manda niente: la radio parla per prima con V e H, e la stretta di
    // mano parte quando l'handle e' assegnato.
    setState(LinkState::Handshaking);
}

void FlexApiClient::onDisconnected()
{
    traceNote(QStringLiteral("la radio ha chiuso il collegamento"));
    m_keepalive.stop();
    m_roleTimer.stop();
    m_pending.clear();
    m_handle = 0;
    setState(LinkState::Disconnected);
    emit disconnected();
}

void FlexApiClient::onSocketError(QAbstractSocket::SocketError)
{
    traceNote(QStringLiteral("errore della socket: %1").arg(m_socket.errorString()));
    emit errorOccurred(m_socket.errorString());
    if (m_state == LinkState::Connecting || m_state == LinkState::Handshaking)
        setState(LinkState::Failed);
}

void FlexApiClient::onKeepalive()
{
    send(QStringLiteral("ping"));
}

void FlexApiClient::onReadyRead()
{
    m_buffer.append(m_socket.readAll());

    int newline;
    while ((newline = m_buffer.indexOf('\n')) >= 0) {
        const QString line = QString::fromUtf8(m_buffer.left(newline)).trimmed();
        m_buffer.remove(0, newline + 1);
        if (!line.isEmpty())
            processLine(line);
    }
}

void FlexApiClient::processLine(const QString& line)
{
    traceRecv(line);

    const QChar kind = line.at(0);
    const QString rest = line.mid(1);

    switch (kind.toLatin1()) {
    case 'V':
        m_version = rest;
        break;

    case 'H':
        m_handle = rest.toUInt(nullptr, 16);
        runHandshake();
        break;

    case 'R': {
        // R<seq>|<codice hex>|<corpo>
        const int bar1 = rest.indexOf(QLatin1Char('|'));
        if (bar1 < 0)
            break;
        const quint32 seq = rest.left(bar1).toUInt();
        const int bar2 = rest.indexOf(QLatin1Char('|'), bar1 + 1);
        const QString codeText = bar2 > 0 ? rest.mid(bar1 + 1, bar2 - bar1 - 1) : rest.mid(bar1 + 1);
        const QString body = bar2 > 0 ? rest.mid(bar2 + 1) : QString();
        const int code = static_cast<int>(codeText.toUInt(nullptr, 16));

        const auto handler = m_pending.take(seq);
        if (handler)
            handler(code, body);
        if (m_closing && m_pending.isEmpty()) {
            // Fuori dalla lettura della socket: qui si sta ancora consumando
            // il suo buffer.
            QTimer::singleShot(0, this, [this] {
                if (m_closing)
                    disconnectFromRadio();
            });
        }
        break;
    }

    case 'S': {
        QString object;
        QMap<QString, QString> kvs;
        if (!parseStatusLine(rest, &object, &kvs))
            break;
        noteClientStatus(object, kvs);
        emit statusReceived(object, kvs);
        break;
    }

    case 'M': {
        // M<8 cifre hex>|<testo>: i due bit alti del numero sono la gravita'.
        const int bar = rest.indexOf(QLatin1Char('|'));
        if (bar < 0)
            break;
        const quint32 code = rest.left(bar).toUInt(nullptr, 16);
        const quint32 severity = (code >> 30) & 0x03u;
        emit radioMessage(rest.mid(bar + 1), severity >= 2);
        break;
    }

    default:
        break;
    }
}

void FlexApiClient::runHandshake()
{
    // L'ordine ricalca FlexLib: prima ci si presenta, poi ci si registra, poi
    // ci si abbona.
    send(QStringLiteral("client program Decodium"));

    m_registered = false;
    m_boundStation.clear();

    if (m_role == Role::Gui) {
        registerAsGui();
        return;
    }

    // L'elenco dei client dice se una stazione GUI e' gia' collegata.
    send(QStringLiteral("sub client all"));

    // Se in due secondi non si e' fatta viva nessuna stazione GUI, la radio e'
    // libera e ci si prende il ruolo GUI.
    m_roleTimer.setSingleShot(true);
    m_roleTimer.setInterval(2000);
    disconnect(&m_roleTimer, nullptr, this, nullptr);
    connect(&m_roleTimer, &QTimer::timeout, this, [this] {
        if (m_registered)
            return;
        if (m_role == Role::Bound) {
            subscribeEverything();
            return;
        }
        registerAsGui();
    });
    m_roleTimer.start();
}

void FlexApiClient::registerAsGui()
{
    if (m_registered)
        return;
    m_registered = true;
    m_roleTimer.stop();
    traceNote(QStringLiteral("mi registro come stazione GUI (client_id %1)").arg(m_clientId));

    send(QStringLiteral("client gui %1").arg(m_clientId),
         [this](int code, const QString& body) {
             if (code != 0) {
                 emit errorOccurred(tr("The radio refused the client registration (code 0x%1)")
                                        .arg(code, 0, 16));
                 setState(LinkState::Failed);
                 return;
             }
             if (!body.trimmed().isEmpty())
                 m_clientId = body.trimmed();
             send(QStringLiteral("client station %1").arg(m_stationName));
             subscribeEverything();
         });
}

void FlexApiClient::bindTo(const QString& clientId, const QString& station)
{
    if (m_registered)
        return;
    m_registered   = true;
    m_boundStation = station;
    m_roleTimer.stop();
    traceNote(QStringLiteral("mi lego alla stazione \"%1\" (client_id %2)").arg(station, clientId));

    // Da qui le slice che la radio ci mostra sono quelle della stazione GUI:
    // quelle che l'operatore vede in SmartSDR. Non costa un posto MultiFlex.
    send(QStringLiteral("client bind client_id=%1").arg(clientId),
         [this, station](int code, const QString&) {
             if (code != 0) {
                 // Il legame non e' andato: meglio lavorare da soli che a meta'.
                 m_registered = false;
                 m_boundStation.clear();
                 registerAsGui();
                 return;
             }
             subscribeEverything();
             emit boundToStation(station);
         });
}

void FlexApiClient::subscribeEverything()
{
    send(QStringLiteral("keepalive enable"));
    send(QStringLiteral("sub slice all"));
    send(QStringLiteral("sub tx all"));
    send(QStringLiteral("sub meter all"));
    send(QStringLiteral("sub audio all"));
    // Lo stato dei flussi dice quale identificativo ha preso il canale DAX,
    // anche prima della risposta al comando.
    send(QStringLiteral("sub dax all"));
    send(QStringLiteral("sub audio_stream all"));
    send(QStringLiteral("sub radio all"));
    send(QStringLiteral("sub atu all"));
    // Gli amplificatori (Power Genius XL) che la radio conosce.
    send(QStringLiteral("sub amplifier all"));

    m_keepalive.start();
    setState(LinkState::Connected);
    emit connected();
}

void FlexApiClient::noteClientStatus(const QString& object, const QMap<QString, QString>& kvs)
{
    if (m_registered || m_role == Role::Gui)
        return;
    if (!object.startsWith(QLatin1String("client ")))
        return;

    // Una stazione GUI si riconosce dal client_id: i client secondari, e quelli
    // che se ne vanno ("disconnected"), non ne hanno.
    const QString id = kvs.value(QStringLiteral("client_id"));
    if (id.isEmpty())
        return;
    if (!m_clientId.isEmpty() && id == m_clientId)
        return;

    const QString program = kvs.value(QStringLiteral("program"));
    // Un altro Decodium non e' una stazione a cui legarsi.
    if (program.startsWith(QLatin1String("Decodium")))
        return;

    const QString station = kvs.value(QStringLiteral("station"),
                                      program.isEmpty() ? tr("another station") : program);
    bindTo(id, station);
}

} // namespace decodium::flex
