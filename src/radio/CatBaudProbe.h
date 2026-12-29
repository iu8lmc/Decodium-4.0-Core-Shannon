#pragma once

#include "CatSerialDefaults.h"

#include <QCoreApplication>
#include <QSerialPort>
#include <QTimer>
#include <functional>
#include <utility>

namespace decodium::cat {

// The manager leases the selected endpoint throughout this asynchronous
// check. One open, a bounded number of read requests, no event-loop nesting.
class BaudProbe final : public QObject
{
public:
    using Completion = std::function<void(int, QString const&)>;
    BaudProbe(QObject* parent, SerialDefaults const& settings, int civ,
              QList<int> const& rates, Completion done)
        : QObject(parent), settings_(settings), civ_(civ), rates_(rates), done_(std::move(done))
    {
        timer_.setSingleShot(true);
        connect(&timer_, &QTimer::timeout, this, [this] { next(); });
        connect(&port_, &QSerialPort::readyRead, this, [this] {
            buffer_.append(port_.readAll());
            if (buffer_.size() > 1024)
                buffer_ = buffer_.right(1024);
            if (validFrequencyReply(settings_.query, civ_, buffer_)
                || (standbyCheck_ && buffer_.trimmed() == "PS0;")) {
                finish(rates_.at(index_), {});
                return;
            }
            // NewCAT in standby can explicitly reject FA. Confirm standby
            // with a status read so that Power On stays available. A bare
            // rejection, echo, or silence never establishes a baud rate.
            if (!standbyCheck_ && settings_.query == FrequencyQuery::Yaesu && buffer_.trimmed() == "?;") {
                standbyCheck_ = true;
                buffer_.clear();
                port_.write("PS;", 3);
            }
        });
    }

    void start(QString const& port, bool lowerDtr, bool lowerRts)
    {
        port_.setPortName(port);
        if (rates_.isEmpty() || frequencyRequest(settings_.query, civ_).isEmpty()) {
            finish(0, tr("No supported CAT frequency request for %1.").arg(port));
            return;
        }
        port_.setReadBufferSize(1024);
        const auto flow = settings_.handshake == "hardware" ? QSerialPort::HardwareControl
                        : settings_.handshake == "xonxoff" ? QSerialPort::SoftwareControl
                                                           : QSerialPort::NoFlowControl;
        if (!port_.setBaudRate(rates_.first())
            || !port_.setDataBits(settings_.dataBits == 7 ? QSerialPort::Data7 : QSerialPort::Data8)
            || !port_.setStopBits(settings_.stopBits == 2 ? QSerialPort::TwoStop : QSerialPort::OneStop)
            || !port_.setFlowControl(flow) || !port_.open(QIODevice::ReadWrite)) {
            finish(0, tr("Cannot open CAT port %1. %2").arg(port, port_.errorString()));
            return;
        }
        if ((lowerDtr && !port_.setDataTerminalReady(false))
            || (lowerRts && !port_.setRequestToSend(false))) {
            finish(0, tr("CAT port %1 cannot set DTR/RTS low. Check the adapter and "
                         "the handshake setting. %2").arg(port, port_.errorString()));
            return;
        }
        next();
    }

    void cancel()
    {
        timer_.stop();
        port_.disconnect(this);
        if (port_.isOpen())
            port_.close();
        deleteLater();
    }

private:
    void finish(int rate, QString const& error)
    {
        cancel();
        done_(rate, error);
    }

    void next()
    {
        // Give the radio a second chance at each rate, in particular CI-V
        // adapters that first echo a command or need to lock to the speed.
        if (attempt_++ % 2 == 0) {
            if (++index_ >= rates_.size()) {
                finish(0, QCoreApplication::translate("CatBaudProbe",
                       "CAT: Before changing any settings, check that the radio is switched on and try again. "
                       "No valid frequency reply on %1 at %2–%3 baud. If the problem persists, check the "
                       "model, port, handshake and CI-V address or set the baud rate manually.")
                       .arg(port_.portName()).arg(settings_.minimum).arg(settings_.maximum));
                return;
            }
            buffer_.clear();
            standbyCheck_ = false;
            port_.clear();
            if (index_ && !port_.setBaudRate(rates_.at(index_))) {
                finish(0, tr("Cannot set %1 baud on %2. %3")
                       .arg(rates_.at(index_)).arg(port_.portName(), port_.errorString()));
                return;
            }
        }
        const auto request = frequencyRequest(settings_.query, civ_);
        if (request.isEmpty() || port_.write(request) != request.size()) {
            finish(0, tr("Cannot read the CAT frequency on %1. %2")
                   .arg(port_.portName(), port_.errorString()));
            return;
        }
        timer_.start(300);
    }

    QTimer timer_;
    QSerialPort port_;
    SerialDefaults settings_;
    int civ_;
    QList<int> rates_;
    Completion done_;
    QByteArray buffer_;
    int index_ = -1;
    int attempt_ = 0;
    bool standbyCheck_ = false;
};

} // namespace decodium::cat
