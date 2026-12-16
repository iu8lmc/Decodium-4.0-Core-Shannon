// Notizie DX da hamhub.cloud (contest, DXpedition, ARRL, RSGB).
//
// Sola lettura: Decodium scarica l'elenco pubblico e lo mostra. Niente chiavi,
// niente dati dell'operatore nelle richieste. L'ultimo elenco ricevuto resta in
// cache sul PC, cosi' le notizie si vedono anche senza rete.
#pragma once

#include <QDateTime>
#include <QObject>
#include <QString>
#include <QVariantList>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

class DecodiumNews : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList items READ items NOTIFY itemsChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString errorText READ errorText NOTIFY statusChanged)
    Q_PROPERTY(QString lastUpdated READ lastUpdated NOTIFY statusChanged)
    Q_PROPERTY(bool offlineMode READ offlineMode WRITE setOfflineMode NOTIFY offlineModeChanged)

public:
    explicit DecodiumNews(QObject* parent = nullptr, QNetworkAccessManager* network = nullptr);

    QVariantList items() const { return m_items; }
    bool busy() const { return m_busy; }
    QString errorText() const { return m_errorText; }
    QString lastUpdated() const { return m_lastUpdated; }
    bool offlineMode() const { return m_offlineMode; }
    void setOfflineMode(bool offline);

    // Aggiorna dalla rete. Ignorato se e' gia' in corso o se la modalita' offline e' attiva.
    Q_INVOKABLE void refresh();
    // Apre il link di una notizia. Accetta solo http/https.
    Q_INVOKABLE void openLink(const QString& url);

signals:
    void itemsChanged();
    void busyChanged();
    void statusChanged();
    void offlineModeChanged();

private:
    void setBusy(bool b);
    void setError(const QString& message);
    void onReply(QNetworkReply* reply);
    bool parseAndStore(const QByteArray& body);
    void loadCache();
    void saveCache(const QByteArray& body);
    QString cachePath() const;

    QNetworkAccessManager* m_nam {nullptr};
    QTimer*                m_timer {nullptr};
    QVariantList           m_items;
    bool                   m_busy {false};
    bool                   m_offlineMode {false};
    QString                m_errorText;
    QString                m_lastUpdated;
};
