#include "DecodiumNews.hpp"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

namespace {
constexpr auto kNewsUrl = "https://hamhub.cloud/hh-api/articles";
// Ogni 30 minuti mentre Decodium e' aperto: le notizie DX cambiano spesso.
constexpr int kRefreshMs = 30 * 60 * 1000;
// Un elenco piu' lungo di cosi' non viene da questo servizio: lo scarto.
constexpr qsizetype kMaxBytes = 2 * 1024 * 1024;
constexpr int kMaxItems = 200;

QString asText(const QJsonValue& v, int maxLen)
{
    QString s = v.isString() ? v.toString() : (v.isDouble() ? QString::number(v.toDouble(), 'f', 0) : QString());
    s = s.trimmed();
    return s.left(maxLen);
}
}

DecodiumNews::DecodiumNews(QObject* parent, QNetworkAccessManager* network)
    : QObject(parent)
    , m_nam(network ? network : new QNetworkAccessManager(this))
    , m_timer(new QTimer(this))
{
    m_timer->setObjectName(QStringLiteral("decodiumNewsRefreshTimer"));
    m_timer->setInterval(kRefreshMs);
    connect(m_timer, &QTimer::timeout, this, &DecodiumNews::refresh);
    m_timer->start();
    loadCache();
    refresh();
}

void DecodiumNews::setOfflineMode(bool offline)
{
    if (m_offlineMode == offline)
        return;
    m_offlineMode = offline;
    emit offlineModeChanged();
    if (!offline)
        refresh();
}

void DecodiumNews::refresh()
{
    if (m_offlineMode) {
        setError(tr("Notizie in pausa: modalita' offline attiva. Mostro l'ultimo elenco salvato."));
        return;
    }
    if (m_busy)
        return;
    setBusy(true);

    QNetworkRequest req{QUrl(QString::fromLatin1(kNewsUrl))};
    // Identificativo generico: niente nominativo ne' versione dell'operatore.
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Decodium-news/1.0"));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(15000);
    QNetworkReply* reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() { onReply(reply); });
}

void DecodiumNews::onReply(QNetworkReply* reply)
{
    reply->deleteLater();
    setBusy(false);
    if (reply->error() != QNetworkReply::NoError) {
        setError(tr("Notizie non disponibili: %1. Mostro l'ultimo elenco salvato.").arg(reply->errorString()));
        return;
    }
    const QByteArray body = reply->readAll();
    if (body.size() > kMaxBytes) {
        setError(tr("Elenco notizie troppo grande: ignorato."));
        return;
    }
    if (!parseAndStore(body)) {
        setError(tr("Risposta notizie non valida. Mostro l'ultimo elenco salvato."));
        return;
    }
    saveCache(body);
    m_lastUpdated = QDateTime::currentDateTime().toString(Qt::ISODate);
    m_errorText.clear();
    emit statusChanged();
}

bool DecodiumNews::parseAndStore(const QByteArray& body)
{
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(body, &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray())
        return false;

    QVariantList out;
    for (const QJsonValue& v : doc.array()) {
        if (!v.isObject())
            continue;
        const QJsonObject o = v.toObject();
        const QString title = asText(o.value(QStringLiteral("title")), 240);
        if (title.isEmpty())
            continue;
        QString link = asText(o.value(QStringLiteral("url")), 600);
        // Solo link web: niente schemi tipo file: o javascript: dal servizio.
        if (!link.isEmpty() && !link.startsWith(QLatin1String("https://"))
            && !link.startsWith(QLatin1String("http://")))
            link.clear();
        QVariantMap item;
        item.insert(QStringLiteral("id"), asText(o.value(QStringLiteral("id")), 80));
        item.insert(QStringLiteral("title"), title);
        item.insert(QStringLiteral("summary"), asText(o.value(QStringLiteral("summary")), 600));
        item.insert(QStringLiteral("category"), asText(o.value(QStringLiteral("category")), 60));
        item.insert(QStringLiteral("source"), asText(o.value(QStringLiteral("source")), 80));
        item.insert(QStringLiteral("url"), link);
        item.insert(QStringLiteral("date"), asText(o.value(QStringLiteral("date")), 20));
        out.append(item);
        if (out.size() >= kMaxItems)
            break;
    }
    m_items = out;
    emit itemsChanged();
    return true;
}

void DecodiumNews::openLink(const QString& url)
{
    const QUrl u(url);
    if (u.scheme() != QLatin1String("https") && u.scheme() != QLatin1String("http"))
        return;
    QDesktopServices::openUrl(u);
}

QString DecodiumNews::cachePath() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(dir).filePath(QStringLiteral("news-cache.json"));
}

void DecodiumNews::loadCache()
{
    QFile f(cachePath());
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QByteArray body = f.readAll();
    if (body.size() <= kMaxBytes && parseAndStore(body)) {
        m_lastUpdated = QFileInfo(f).lastModified().toString(Qt::ISODate);
        emit statusChanged();
    }
}

void DecodiumNews::saveCache(const QByteArray& body)
{
    QDir().mkpath(QFileInfo(cachePath()).absolutePath());
    QFile f(cachePath());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(body);
}

void DecodiumNews::setBusy(bool b)
{
    if (m_busy == b)
        return;
    m_busy = b;
    emit busyChanged();
}

void DecodiumNews::setError(const QString& message)
{
    m_errorText = message;
    emit statusChanged();
}
