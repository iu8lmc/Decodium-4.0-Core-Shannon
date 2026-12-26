#include "DecodiumTray.hpp"

#include <QAction>
#include <QApplication>
#include <QIcon>
#include <QMenu>
#include <QPoint>
#include <QSettings>
#include <QStandardPaths>
#include <QSystemTrayIcon>
#include <QTimer>

namespace {
constexpr auto kKeyCloseToTray = "Tray/CloseToTray";

QSettings settingsStore()
{
    return QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("Decodium"),
                     QStringLiteral("Decodium3"));
}
}

DecodiumTray::DecodiumTray(QObject* parent)
    : QObject(parent)
{
    m_closeToTray = settingsStore().value(QLatin1String(kKeyCloseToTray), true).toBool();
    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return;

    m_icon = new QSystemTrayIcon(QApplication::windowIcon(), this);
    m_icon->setToolTip(QStringLiteral("Decodium 4"));

    m_menu = new QMenu();
    QAction* show = m_menu->addAction(tr("Apri Decodium"));
    QAction* upd = m_menu->addAction(tr("Controlla aggiornamenti"));
    QAction* news = m_menu->addAction(tr("Notizie DX"));
    m_menu->addSeparator();
    QAction* quit = m_menu->addAction(tr("Esci"));
    connect(show, &QAction::triggered, this, &DecodiumTray::showRequested);
    connect(upd, &QAction::triggered, this, &DecodiumTray::checkUpdatesRequested);
    connect(news, &QAction::triggered, this, &DecodiumTray::newsRequested);
    connect(quit, &QAction::triggered, this, &DecodiumTray::quitRequested);
    m_icon->setContextMenu(m_menu);

    connect(m_icon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::Trigger || r == QSystemTrayIcon::DoubleClick)
            Q_EMIT showRequested();
    });
    m_icon->show();

    // Gancio per le prove automatiche: solo con --test-mode e con la variabile
    // DECODIUM_TRAY_TEST_MENU=<millisecondi>. Apre il menu del tray senza mouse.
    // Nell'uso normale non fa nulla.
    if (QStandardPaths::isTestModeEnabled()) {
        const QString delay = qEnvironmentVariable("DECODIUM_TRAY_TEST_MENU");
        if (!delay.isEmpty()) {
            QTimer::singleShot(delay.toInt() > 0 ? delay.toInt() : 15000, this, [this]() {
                m_menu->popup(QPoint(300, 300));
            });
        }
    }
}

bool DecodiumTray::available() const
{
    return m_icon != nullptr;
}

void DecodiumTray::setCloseToTray(bool on)
{
    if (m_closeToTray == on)
        return;
    m_closeToTray = on;
    QSettings s = settingsStore();
    s.setValue(QLatin1String(kKeyCloseToTray), on);
    Q_EMIT closeToTrayChanged();
}

void DecodiumTray::notify(const QString& title, const QString& message)
{
    if (m_icon)
        m_icon->showMessage(title, message, QSystemTrayIcon::Information, 8000);
}
