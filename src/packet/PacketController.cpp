// SPDX-License-Identifier: GPL-3.0-or-later
#include "PacketController.h"
#include <QDateTime>
#include <QMap>
#include <utility>

namespace decodium::packet {
PacketController::PacketController(QObject* parent) : QObject(parent)
{
    m_expiryTimer.setInterval(30000);
    connect(&m_expiryTimer, &QTimer::timeout, this, &PacketController::refreshMarkers);
}
void PacketController::setActive(bool requested)
{
    if (requested == active()) return;
    if (requested) {
        // Decodium's shared receive tap delivers mono audio at 12 kHz.
        auto decoder = std::make_unique<PacketDecoder>(12000, PacketDecoder::Afsk | PacketDecoder::Fsk | PacketDecoder::Bpsk);
        if (!decoder->available()) {
            m_error = tr("Packet decoder is already in use or unavailable");
            emit errorChanged();
            return;
        }
        m_decoder = std::move(decoder);
        m_rate = 12000;
        m_expiryTimer.start();
        if (!m_error.isEmpty()) { m_error.clear(); emit errorChanged(); }
    } else {
        m_decoder.reset();
        m_rate = 0;
        if (m_markers.isEmpty()) m_expiryTimer.stop();
    }
    emit activeChanged();
}

void PacketController::feed(const QVector<short>& samples, int sampleRate)
{
    if (!m_decoder || samples.isEmpty()) return;
    if (sampleRate != m_rate) {
        m_decoder.reset();
        m_rate = 0;
        if (m_markers.isEmpty()) m_expiryTimer.stop();
        m_error = tr("Packet input sample rate changed; restart the decoder");
        emit errorChanged();
        emit activeChanged();
        return;
    }
    const auto decoded = m_decoder->feed(samples.constData(), samples.size());
    if (decoded.isEmpty()) return;
    for (const auto& frame : decoded) {
        QString info = QString::fromLatin1(frame.information);
        for (qsizetype i = 0; i < info.size(); ++i)
            if (info.at(i).category() == QChar::Other_Control) info[i] = QLatin1Char(' ');
        QVariantMap row{{QStringLiteral("time"), QDateTime::currentDateTimeUtc().toString(QStringLiteral("HH:mm:ss"))},
                        {QStringLiteral("timestampMs"), QDateTime::currentMSecsSinceEpoch()},
                        {QStringLiteral("source"), frame.source}, {QStringLiteral("destination"), frame.destination},
                        {QStringLiteral("path"), frame.path.join(QLatin1Char(','))},
                        {QStringLiteral("information"), info}, {QStringLiteral("modulation"), frame.modulation},
                        {QStringLiteral("baud"), frame.baud}, {QStringLiteral("hasPosition"), frame.hasPosition},
                        {QStringLiteral("latitude"), frame.latitude}, {QStringLiteral("longitude"), frame.longitude},
                        {QStringLiteral("addressee"), frame.addressee}, {QStringLiteral("message"), frame.message}};
        m_frames.append(row);
    }
    while (m_frames.size() > 200) m_frames.removeFirst();
    emit framesChanged();
    refreshMarkers();
}
void PacketController::clear()
{
    if (m_frames.isEmpty()) return;
    m_frames.clear();
    emit framesChanged();
    refreshMarkers();
}
void PacketController::refreshMarkers()
{
    QMap<QString, QVariantMap> latest;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (const QVariant& value : std::as_const(m_frames)) {
        const QVariantMap row = value.toMap();
        if (!row.value(QStringLiteral("hasPosition")).toBool()
            || now - row.value(QStringLiteral("timestampMs")).toLongLong() > 30 * 60 * 1000) continue;
        const QString call = row.value(QStringLiteral("source")).toString();
        latest.insert(call, {{QStringLiteral("id"), QStringLiteral("aprs:") + call},
            {QStringLiteral("type"), QStringLiteral("APRS")}, {QStringLiteral("reference"), call},
            {QStringLiteral("label"), call}, {QStringLiteral("call"), call},
            {QStringLiteral("latitude"), row.value(QStringLiteral("latitude"))},
            {QStringLiteral("longitude"), row.value(QStringLiteral("longitude"))},
            {QStringLiteral("comment"), row.value(QStringLiteral("information"))}});
    }
    QVariantList next;
    for (const auto& marker : std::as_const(latest)) next.append(marker);
    if (next != m_markers) { m_markers = next; emit markersChanged(); }
    if (m_markers.isEmpty() && !active()) m_expiryTimer.stop();
}
}
