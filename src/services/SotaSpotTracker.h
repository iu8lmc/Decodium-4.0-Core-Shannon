// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QObject>
#include <QHash>
#include <QQueue>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
class QNetworkAccessManager;
class QNetworkReply;

// Optional SOTA enrichment for already received DX cluster spots. No
// transmitter controls or logbook mutations are performed here.
class SotaSpotTracker final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(bool offline READ offline WRITE setOffline NOTIFY offlineChanged)
    Q_PROPERTY(QVariantList markers READ markers NOTIFY markersChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
public:
    explicit SotaSpotTracker(QObject* parent = nullptr,
                             QUrl endpoint = QUrl(QStringLiteral("https://api-db2.sota.org.uk/api/summits/")));
    bool enabled() const { return m_enabled; }
    void setEnabled(bool value);
    bool offline() const { return m_offline; }
    void setOffline(bool value);
    QVariantList markers() const { return m_markers; }
    QString status() const { return m_status; }
    void setSpots(const QVariantList& spots);
signals:
    void enabledChanged();
    void offlineChanged();
    void markersChanged();
    void statusChanged();
private:
    void refresh();
    void requestNext();
    void finishReply(QNetworkReply* reply, const QString& reference, quint64 generation);
    void setStatus(const QString& text);
    bool m_enabled {false};
    bool m_offline {false};
    QUrl m_endpoint;
    QNetworkAccessManager* m_network {nullptr};
    QNetworkReply* m_reply {nullptr};
    QTimer m_timer;
    QTimer m_requestTimer;
    QVariantList m_inputSpots;
    QVariantList m_markers;
    QHash<QString, QVariantMap> m_summits;
    QHash<QString, qint64> m_retryAfter;
    QQueue<QString> m_queue;
    QSet<QString> m_queued;
    QSet<QString> m_activeReferences;
    qint64 m_nextRequestMs {0};
    quint64 m_generation {0};
    QString m_status;
};
