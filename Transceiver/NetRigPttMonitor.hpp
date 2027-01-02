#pragma once

#include <QDeadlineTimer>
#include <QHostAddress>
#include <QTcpSocket>
#include <QTimer>
#include <functional>
#include <utility>

// A local rigctl relay can wait for a hardware readback before answering
// "t". Keep that optional read off the socket that carries PTT and QSY.
// This object is created and used exclusively on the CAT worker thread.
class NetRigPttMonitor final : public QObject
{
public:
  using Report = std::function<void (bool)>;

  static bool loopbackEndpoint (QString const& endpoint, QHostAddress& address, quint16& port)
  {
    auto const colon = endpoint.lastIndexOf (':');
    if (colon <= 0) return false;
    auto host = endpoint.left (colon);
    if (host.startsWith ('[') && host.endsWith (']')) host = host.mid (1, host.size () - 2);
    if (host.compare (QStringLiteral ("localhost"), Qt::CaseInsensitive) == 0)
      host = QStringLiteral ("127.0.0.1");
    port = endpoint.mid (colon + 1).toUShort ();
    return port && address.setAddress (host) && address.isLoopback ();
  }

  NetRigPttMonitor (QHostAddress address, quint16 port, Report report)
    : address_ {address}, port_ {port}, report_ {std::move (report)}
  {
    deadline_.setSingleShot (true);
    deadline_.setTimerType (Qt::PreciseTimer);
    deadline_.setInterval (2000);
    connect (&deadline_, &QTimer::timeout, this, [this] { reset (); });
    connect (&socket_, &QTcpSocket::connected, this, [this] {
        if (deadline_.isActive ()) sendQuery ();
    });
    connect (&socket_, &QTcpSocket::readyRead, this, [this] {
        if (!deadline_.isActive () || socket_.bytesAvailable () > 64) return reset ();
        if (!socket_.canReadLine ()) return;
        auto const reply = socket_.readLine ().trimmed ();
        deadline_.stop ();
        if (socket_.bytesAvailable ()) return reset ();
        if (!current_ || expiry_.hasExpired ()) return;
        if (reply == "0") report_ (false);
        else if (reply == "1" || reply == "2" || reply == "3") report_ (true);
    });
    connect (&socket_, &QTcpSocket::disconnected, this, [this] { deadline_.stop (); });
  }

  // Drain a pending response after an edge, without letting it change the
  // new state. A delayed or unavailable read never implies RX or TX.
  void invalidate () {current_ = false;}

  void poll ()
  {
    if (deadline_.isActive ()) return;
    current_ = true;
    expiry_ = QDeadlineTimer (deadline_.interval (), Qt::PreciseTimer);
    deadline_.start ();
    if (socket_.state () == QAbstractSocket::ConnectedState)
      sendQuery ();
    else if (socket_.state () == QAbstractSocket::UnconnectedState)
      socket_.connectToHost (address_, port_);
  }

private:
  void sendQuery ()
  {
    if (!current_ || socket_.write ("t\n", 2) != 2) reset ();
  }

  void reset ()
  {
    deadline_.stop ();
    current_ = false;
    socket_.abort ();
  }

  QHostAddress address_;
  quint16 port_;
  Report report_;
  QDeadlineTimer expiry_;
  bool current_ {false};
  QTimer deadline_;
  QTcpSocket socket_;
};
