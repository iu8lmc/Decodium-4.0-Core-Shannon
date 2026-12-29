#include "WinKeyer.h"
#include "CwProsign.h"
#include "../net/DecodiumSerialPortRegistry.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QPointer>
#include <QSerialPort>

namespace decodium::cw {

namespace winkeyer {

QByteArray textBytes(const QString& text)
{
    QByteArray out;
    for (const QChar c : text.toUpper()) {
        if (c == errorProsign) {
            // K1EL buffered Merge Letters joins both Hs into one character.
            out += "\x1bHH";
            continue;
        }
        const char ch = c.toLatin1();
        // Lettere, cifre, spazio e la punteggiatura che il WinKeyer conosce.
        if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == ' '
            || QByteArrayView("/?.,=+-@:'()\"&!;$_").contains(ch))
            out += ch;
    }
    return out;
}

QByteArray hostOpen() { return QByteArray("\x00\x02", 2); }
QByteArray hostClose() { return QByteArray("\x00\x03", 2); }
QByteArray speed(int wpm) { return QByteArray(1, '\x02') + char(qBound(5, wpm, 99)); }
QByteArray clearBuffer() { return QByteArray(1, '\x0A'); }
QByteArray straightKey(bool down) { return QByteArray(1, '\x0B') + char(down ? 1 : 0); }

} // namespace winkeyer

WinKeyer::WinKeyer(QObject* parent)
    : QObject(parent)
{
}

WinKeyer::~WinKeyer()
{
    close();
}

bool WinKeyer::isOpen() const
{
    return m_port && m_port->isOpen();
}

bool WinKeyer::open(const QString& portName)
{
    close();
    QString conflictPort;
    QString conflictOwner;
    auto lease = decodium::ports::SerialPortRegistry::acquire(
        {portName}, QStringLiteral("CW WinKeyer"), &conflictPort, &conflictOwner);
    if (!lease.isValid()) {
        emit failed(QCoreApplication::translate("WinKeyer",
            "WinKeyer: %1 is already reserved inside Decodium by %2")
            .arg(portName, conflictOwner.isEmpty()
                 ? QCoreApplication::translate("WinKeyer", "another component")
                 : conflictOwner));
        return false;
    }
    m_port = new QSerialPort(this);
    m_port->setPortName(portName);
    m_port->setBaudRate(1200);
    m_port->setDataBits(QSerialPort::Data8);
    m_port->setParity(QSerialPort::NoParity);
    m_port->setStopBits(QSerialPort::TwoStop);
    m_port->setFlowControl(QSerialPort::NoFlowControl);
    if (!m_port->open(QIODevice::ReadWrite)) {
        emit failed(QCoreApplication::translate("WinKeyer", "WinKeyer: cannot open %1: %2").arg(portName, m_port->errorString()));
        delete m_port;
        m_port = nullptr;
        return false;
    }
    m_portLease = std::move(lease);
    // Il WinKeyer si alimenta dal DTR su molti modelli USB.
    m_port->setDataTerminalReady(true);
    m_port->setRequestToSend(false);
    connect(m_port, &QSerialPort::readyRead, this, &WinKeyer::onReadyRead);
    // Close outside Qt's serial callbacks. A stale event from an old device
    // must not interrupt a newly opened handle.
    connect(m_port, &QSerialPort::errorOccurred, this,
            [this, port = QPointer<QSerialPort>(m_port)](QSerialPort::SerialPortError error) {
        if (port && port == m_port && (error == QSerialPort::ResourceError
            || error == QSerialPort::WriteError || error == QSerialPort::ReadError))
            failPort();
    }, Qt::QueuedConnection);
    m_version = 0;
    m_port->write(winkeyer::hostOpen());
    if (m_wpm > 0)
        m_port->write(winkeyer::speed(m_wpm));
    return true;
}

void WinKeyer::close()
{
    if (m_port) {
        disconnect(m_port, nullptr, this, nullptr);
        if (m_port->isOpen()) {
            if (m_straightDown)
                writeImmediate(winkeyer::straightKey(false));
            writeImmediate(winkeyer::hostClose());
            m_port->close();
        }
        m_port->deleteLater();
        m_port = nullptr;
    }
    m_busy = false;
    m_textPending = false;
    m_straightDown = false;
    m_version = 0;
    m_portLease.release();
}

bool WinKeyer::writeImmediate(const QByteArray& command)
{
    if (!isOpen() || m_port->write(command) != command.size())
        return false;
    // At 1200 baud a two-byte command takes about 18 ms. Flush immediately
    // and only wait when the driver has not yet accepted the whole command.
    QDeadlineTimer deadline(60);
    m_port->flush();
    while (m_port->bytesToWrite() > 0) {
        if (deadline.hasExpired() || !m_port->waitForBytesWritten(int(deadline.remainingTime())))
            return false;
    }
    return true;
}

void WinKeyer::failPort()
{
    const auto why = m_port->errorString();
    close();
    emit failed(tr("WinKeyer: serial communication failed: %1").arg(why));
}

bool WinKeyer::setStraightKey(bool down)
{
    if (m_straightDown == down)
        return true;
    if (!isOpen() || (down && (!m_version || m_busy || m_textPending)))
        return false;
    // Keep the release armed even if only part of the command was written.
    m_straightDown = true;
    if (!writeImmediate(winkeyer::straightKey(down))) {
        failPort();
        return false;
    }
    m_straightDown = down;
    return true;
}

void WinKeyer::setSpeed(int wpm)
{
    if (wpm <= 0 || m_straightDown)
        return;
    m_wpm = wpm;
    if (isOpen())
        m_port->write(winkeyer::speed(wpm));
}

void WinKeyer::send(const QString& text, int wpm)
{
    if (!isOpen() || m_straightDown)
        return;
    if (wpm > 0 && wpm != m_wpm)
        setSpeed(wpm);
    QByteArray bytes = winkeyer::textBytes(text);
    if (bytes.isEmpty())
        return;
    // Uno spazio in fondo separa dal messaggio che viene dopo.
    if (!bytes.endsWith(' '))
        bytes += ' ';
    // The device's first busy byte can arrive after the next key press.
    m_textPending = true;
    m_port->write(bytes);
}

void WinKeyer::stop()
{
    if (isOpen() && setStraightKey(false)) {
        // Elimina prima i caratteri che Qt non ha ancora passato al dispositivo;
        // poi 0x0A arriva subito al WinKeyer e svuota anche il suo buffer.
        // Never discard an immediate key-up still in the driver's buffer.
        if (m_textPending)
            m_port->clear(QSerialPort::Output);
        m_textPending = false;
        if (!writeImmediate(winkeyer::clearBuffer()))
            failPort();
    }
}

void WinKeyer::onReadyRead()
{
    const QByteArray data = m_port->readAll();
    for (const char c : data) {
        const unsigned char b = static_cast<unsigned char>(c);
        if (m_version == 0 && b < 0x40 && b > 0) {
            // La prima risposta dopo "host open" e' la versione del firmware.
            m_version = b;
            emit versionReceived(b);
        } else if ((b & 0xC0) == 0xC0) {
            // Stato: il bit 2 dice che sta ancora trasmettendo.
            const bool busy = (b & 0x04) != 0;
            if (busy != m_busy) {
                m_busy = busy;
                if (!busy)
                    m_textPending = false;
                emit busyChanged(busy);
            }
        }
    }
}

} // namespace decodium::cw
