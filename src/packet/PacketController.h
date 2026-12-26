// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "PacketDecoder.h"
#include <QObject>
#include <QVariantList>
#include <QVector>
#include <QTimer>
#include <memory>

namespace decodium::packet {
class PacketController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(QVariantList frames READ frames NOTIFY framesChanged)
    Q_PROPERTY(QVariantList markers READ markers NOTIFY markersChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
public:
    explicit PacketController(QObject* parent = nullptr);
    bool active() const { return bool(m_decoder); }
    void setActive(bool active);
    QVariantList frames() const { return m_frames; }
    QVariantList markers() const { return m_markers; }
    QString error() const { return m_error; }
    void feed(const QVector<short>& samples, int sampleRate);
    Q_INVOKABLE void clear();
signals:
    void activeChanged();
    void framesChanged();
    void markersChanged();
    void errorChanged();
private:
    void refreshMarkers();
    std::unique_ptr<PacketDecoder> m_decoder;
    int m_rate {0};
    QVariantList m_frames;
    QVariantList m_markers;
    QString m_error;
    QTimer m_expiryTimer;
};
}
