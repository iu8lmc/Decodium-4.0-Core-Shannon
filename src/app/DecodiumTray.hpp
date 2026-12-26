// Icona di Decodium nell'area di notifica (tray).
//
// Con "chiudi nel tray" attivo (predefinito) la chiusura della finestra non
// ferma Decodium: la finestra si nasconde, la decodifica e la radio continuano,
// e dal menu dell'icona si riapre, si controllano gli aggiornamenti o si esce.
// Le notifiche di sistema (per esempio una nuova versione) passano da qui.
#pragma once

#include <QObject>
#include <QString>

class QSystemTrayIcon;
class QMenu;

class DecodiumTray : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(bool closeToTray READ closeToTray WRITE setCloseToTray NOTIFY closeToTrayChanged)

public:
    explicit DecodiumTray(QObject* parent = nullptr);

    bool available() const;
    bool closeToTray() const { return m_closeToTray; }
    void setCloseToTray(bool on);

    // Notifica di sistema. Non fa nulla se il tray non e' disponibile.
    Q_INVOKABLE void notify(const QString& title, const QString& message);

signals:
    void closeToTrayChanged();
    void showRequested();
    void checkUpdatesRequested();
    void newsRequested();
    void quitRequested();

private:
    QSystemTrayIcon* m_icon {nullptr};
    QMenu*           m_menu {nullptr};
    bool             m_closeToTray {true};
};
