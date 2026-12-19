// SPDX-License-Identifier: GPL-3.0-or-later
#include "SotaSpotTracker.h"
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <algorithm>
#include <utility>

namespace {
constexpr qint64 kSpotLifeMs = 15 * 60 * 1000;
constexpr qint64 kRetryMs = 5 * 60 * 1000;
constexpr int kMaxSpots = 200;
constexpr int kMaxSummits = 256;
const QRegularExpression kReference(QStringLiteral("^[A-Z0-9]{1,4}/[A-Z0-9]{2}-[0-9]{3}$"));
const QRegularExpression kQrt(QStringLiteral("\\bQRT\\b"), QRegularExpression::CaseInsensitiveOption);
}
SotaSpotTracker::SotaSpotTracker(QObject* parent, QUrl endpoint)
    : QObject(parent), m_endpoint(std::move(endpoint)), m_network(new QNetworkAccessManager(this))
{
    m_timer.setInterval(30000);
    connect(&m_timer, &QTimer::timeout, this, &SotaSpotTracker::refresh);
    m_requestTimer.setSingleShot(true);
    connect(&m_requestTimer, &QTimer::timeout, this, &SotaSpotTracker::requestNext);
}
void SotaSpotTracker::setStatus(const QString& text)
{
    if (m_status == text) return;
    m_status = text; emit statusChanged();
}
void SotaSpotTracker::setEnabled(bool value)
{
    if (m_enabled == value) return;
    m_enabled = value;
    if (value) { m_timer.start(); refresh(); }
    else {
        ++m_generation;
        m_timer.stop(); m_requestTimer.stop(); m_queue.clear(); m_queued.clear();
        if (m_reply) m_reply->abort();
        if (!m_markers.isEmpty()) { m_markers.clear(); emit markersChanged(); }
        setStatus(QString());
    }
    emit enabledChanged();
}
void SotaSpotTracker::setOffline(bool value)
{
    if (m_offline == value) return;
    m_offline = value;
    if (value) { ++m_generation; m_requestTimer.stop(); m_queue.clear(); m_queued.clear(); if (m_reply) m_reply->abort(); }
    else { refresh(); }
    emit offlineChanged();
}
void SotaSpotTracker::setSpots(const QVariantList& spots)
{
    m_inputSpots = spots.mid(qMax(0, int(spots.size()) - kMaxSpots));
    if (m_enabled) refresh();
}
void SotaSpotTracker::refresh()
{
    if (!m_enabled) return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QHash<QString, QVariantMap> active;
    for (const auto& value : std::as_const(m_inputSpots)) {
        const QVariantMap spot = value.toMap();
        const QString ref = spot.value(QStringLiteral("sotaRef")).toString().trimmed().toUpper();
        const QString call = spot.value(QStringLiteral("dxCall")).toString().trimmed().toUpper();
        if (!kReference.match(ref).hasMatch() || call.isEmpty()) continue;
        const auto time = QDateTime::fromString(spot.value(QStringLiteral("timestamp")).toString(), Qt::ISODate);
        if (!time.isValid() || time.toMSecsSinceEpoch() > now + 60000 || now - time.toMSecsSinceEpoch() > kSpotLifeMs) continue;
        const QString key = ref + QLatin1Char('|') + call;
        if (kQrt.match(spot.value(QStringLiteral("comment")).toString()).hasMatch()) active.remove(key);
        else active.insert(key, spot);
    }
    QVariantList next;
    m_activeReferences.clear();
    QStringList keys = active.keys();
    std::sort(keys.begin(), keys.end());
    for (const QString& key : keys) {
        const QVariantMap spot = active.value(key);
        const QString ref = spot.value(QStringLiteral("sotaRef")).toString().trimmed().toUpper();
        m_activeReferences.insert(ref);
        if (m_summits.contains(ref)) {
            QVariantMap marker = m_summits.value(ref);
            marker.insert(QStringLiteral("id"), QStringLiteral("sota:") + key);
            marker.insert(QStringLiteral("type"), QStringLiteral("SOTA"));
            marker.insert(QStringLiteral("reference"), ref);
            marker.insert(QStringLiteral("label"), ref);
            marker.insert(QStringLiteral("call"), spot.value(QStringLiteral("dxCall")));
            marker.insert(QStringLiteral("frequency"), spot.value(QStringLiteral("frequency")));
            marker.insert(QStringLiteral("mode"), spot.value(QStringLiteral("mode")));
            marker.insert(QStringLiteral("comment"), spot.value(QStringLiteral("comment")));
            next.append(marker);
        } else if (!m_offline && !m_queued.contains(ref) && now >= m_retryAfter.value(ref, 0)) {
            m_queue.enqueue(ref); m_queued.insert(ref);
        }
    }
    if (next != m_markers) { m_markers = next; emit markersChanged(); }
    if (!m_offline && !m_reply && !m_queue.isEmpty() && !m_requestTimer.isActive())
        m_requestTimer.start(int(qMax(qint64(0), m_nextRequestMs - now)));
}
void SotaSpotTracker::requestNext()
{
    if (!m_enabled || m_offline || m_reply || m_queue.isEmpty()) return;
    const qint64 wait = m_nextRequestMs - QDateTime::currentMSecsSinceEpoch();
    if (wait > 0) { m_requestTimer.start(int(wait)); return; }
    const QString ref = m_queue.dequeue();
    if (!m_activeReferences.contains(ref)) {
        m_queued.remove(ref);
        if (!m_queue.isEmpty()) m_requestTimer.start(0);
        return;
    }
    QUrl url = m_endpoint;
    QString path = url.path(); if (!path.endsWith(QLatin1Char('/'))) path += QLatin1Char('/');
    url.setPath(path + ref);
    QNetworkRequest request(url);
    request.setTransferTimeout(10000);
    request.setRawHeader("User-Agent", "Decodium SOTA lookup");
    m_nextRequestMs = QDateTime::currentMSecsSinceEpoch() + 1500;
    m_reply = m_network->get(request);
    connect(m_reply, &QIODevice::readyRead, this, [reply=m_reply] {
        if (reply->bytesAvailable() > 65536) reply->abort();
    });
    connect(m_reply, &QNetworkReply::finished, this,
            [this, reply=m_reply, ref, generation=m_generation] { finishReply(reply, ref, generation); });
}
void SotaSpotTracker::finishReply(QNetworkReply* reply, const QString& reference, quint64 generation)
{
    if (m_reply == reply) m_reply = nullptr;
    const QByteArray payload = reply->readAll();
    const bool success = reply->error() == QNetworkReply::NoError && payload.size() <= 65536;
    reply->deleteLater();
    if (generation != m_generation) { if (m_enabled && !m_offline) refresh(); return; }
    m_queued.remove(reference);
    if (!m_enabled || m_offline) return;
    const QJsonDocument doc = QJsonDocument::fromJson(payload);
    const QJsonObject data = doc.object();
    const double lat = data.value(QStringLiteral("latitude")).toDouble(999);
    const double lon = data.value(QStringLiteral("longitude")).toDouble(999);
    if (success && data.value(QStringLiteral("summitCode")).toString().toUpper() == reference
        && data.value(QStringLiteral("valid")).toBool() && lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180) {
        if (m_summits.size() >= kMaxSummits) m_summits.erase(m_summits.begin());
        m_summits.insert(reference, {{QStringLiteral("latitude"), lat}, {QStringLiteral("longitude"), lon},
            {QStringLiteral("name"), data.value(QStringLiteral("name")).toString()},
            {QStringLiteral("altitude"), data.value(QStringLiteral("altM")).toInt()},
            {QStringLiteral("points"), data.value(QStringLiteral("points")).toInt()},
            {QStringLiteral("grid"), data.value(QStringLiteral("locator")).toString()}});
        setStatus(QString());
    } else {
        if (m_retryAfter.size() >= kMaxSummits) m_retryAfter.erase(m_retryAfter.begin());
        m_retryAfter.insert(reference, QDateTime::currentMSecsSinceEpoch() + kRetryMs);
        setStatus(tr("SOTA summit lookup failed for %1").arg(reference));
    }
    refresh();
}
