// SPDX-License-Identifier: GPL-3.0-or-later
#include "MultiCwController.h"

namespace decodium::cw {
MultiCwController::MultiCwController(QObject* parent) : QObject(parent)
{
    m_publishTimer.setSingleShot(true);
    connect(&m_publishTimer, &QTimer::timeout, this, &MultiCwController::publish);
}
void MultiCwController::setActive(bool requested)
{
    if (requested == active()) return;
    if (requested) {
        auto decoder = std::make_unique<MultiCwDecoder>(12000);
        if (!decoder->available()) {
            m_error = tr("Multi-signal CW decoder is already in use or unavailable");
            emit errorChanged();
            return;
        }
        m_decoder = std::move(decoder);
        if (!m_error.isEmpty()) { m_error.clear(); emit errorChanged(); }
    } else {
        m_publishTimer.stop();
        publish();
        m_decoder.reset();
    }
    emit activeChanged();
}
void MultiCwController::feed(const QVector<short>& samples, int rate)
{
    if (!m_decoder || samples.isEmpty()) return;
    if (rate != 12000) {
        m_decoder.reset();
        m_error = tr("CW input sample rate changed; restart the decoder");
        emit errorChanged(); emit activeChanged(); return;
    }
    m_decoder->feed(samples.constData(), samples.size());
    if (m_uiClock.isValid() && m_uiClock.elapsed() < 200) {
        if (!m_publishTimer.isActive()) m_publishTimer.start(qMax(1, int(200 - m_uiClock.elapsed())));
        return;
    }
    publish();
}
void MultiCwController::publish()
{
    if (!m_decoder) return;
    m_uiClock.restart();
    QVariantList rows;
    for (const auto& ch : m_decoder->channels())
        rows.append(QVariantMap{{QStringLiteral("frequency"), ch.frequency}, {QStringLiteral("text"), ch.text}});
    if (rows != m_channels) { m_channels = rows; emit channelsChanged(); }
}
void MultiCwController::clear()
{
    m_publishTimer.stop();
    m_uiClock.invalidate();
    if (m_decoder) m_decoder->reset();
    if (m_channels.isEmpty()) return;
    m_channels.clear();
    emit channelsChanged();
}
}
