// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "MultiCwDecoder.h"
#include <QObject>
#include <QElapsedTimer>
#include <QTimer>
#include <QVariantList>
#include <QVector>
#include <memory>

namespace decodium::cw {
class MultiCwController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(QVariantList channels READ channels NOTIFY channelsChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
public:
    explicit MultiCwController(QObject* parent = nullptr);
    bool active() const { return bool(m_decoder); }
    void setActive(bool active);
    QVariantList channels() const { return m_channels; }
    QString error() const { return m_error; }
    void feed(const QVector<short>& samples, int sampleRate);
    Q_INVOKABLE void clear();
signals:
    void activeChanged();
    void channelsChanged();
    void errorChanged();
private:
    void publish();
    std::unique_ptr<MultiCwDecoder> m_decoder;
    QVariantList m_channels;
    QString m_error;
    QElapsedTimer m_uiClock;
    QTimer m_publishTimer;
};
}
