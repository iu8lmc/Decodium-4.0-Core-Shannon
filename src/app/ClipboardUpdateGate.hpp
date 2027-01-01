// Keeps clipboard changes made by other programs from stopping the window.
//
// Every text field of the interface re-reads the clipboard when Qt announces a
// change, on the main thread, only to know whether there is text to paste. The
// read waits for as long as another program keeps the clipboard open, or for
// as long as the program that owns the text takes to hand it over.
//
// Only the Paste entry of the context menu uses that answer. So a change goes
// through on a right click, when it alters the answer (Windows tells without
// opening the clipboard), the clipboard is free and its owner responds.
// Pasting is not affected: it reads the clipboard directly.
#pragma once

#include <QtGlobal>

#ifdef Q_OS_WIN
#include <QAbstractNativeEventFilter>
#include <QCoreApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QObject>
#include <QTimer>

#include <windows.h>

class ClipboardUpdateGate final : public QObject, public QAbstractNativeEventFilter
{
public:
    ClipboardUpdateGate()
    {
        m_deliveredText = textAvailable();
        m_timer.setSingleShot(true);
        m_timer.setInterval(kDelayMs);
        QObject::connect(&m_timer, &QTimer::timeout, &m_timer, [this] { release(); });
        QCoreApplication::instance()->installNativeEventFilter(this);
        QCoreApplication::instance()->installEventFilter(this);
    }

    ~ClipboardUpdateGate() override
    {
        if (auto* application = QCoreApplication::instance())
            application->removeNativeEventFilter(this);
    }

    bool nativeEventFilter(const QByteArray&, void* message, qintptr*) override
    {
        auto const* msg = static_cast<MSG const*>(message);
        if (!msg || msg->message != WM_CLIPBOARDUPDATE)
            return false;
        if (msg->wParam == kReleased)
            return false;
        m_window = msg->hwnd;
        return true;
    }

    bool eventFilter(QObject*, QEvent* event) override
    {
        bool const menuRequested =
            (event->type() == QEvent::MouseButtonPress
             && static_cast<QMouseEvent*>(event)->button() == Qt::RightButton)
            || (event->type() == QEvent::KeyPress
                && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Menu);
        if (menuRequested && m_window && !m_timer.isActive())
            release();
        return false;
    }

private:
    static constexpr int kDelayMs = 200;
    static constexpr UINT kOwnerWaitMs = 20;
    static constexpr WPARAM kReleased = 0x4445434f;

    static bool textAvailable()
    {
        // Files count: Qt offers their paths as text.
        return IsClipboardFormatAvailable(CF_UNICODETEXT)
            || IsClipboardFormatAvailable(CF_TEXT)
            || IsClipboardFormatAvailable(CF_HDROP);
    }

    static bool ownerResponds()
    {
        HWND const owner = GetClipboardOwner();
        DWORD_PTR result = 0;
        return !owner
            || SendMessageTimeoutW(owner, WM_NULL, 0, 0, SMTO_ABORTIFHUNG,
                                   kOwnerWaitMs, &result) != 0;
    }

    void release()
    {
        bool const available = textAvailable();
        if (available == m_deliveredText)
            return;
        if (!ownerResponds()) {
            m_timer.start();
            return;
        }
        // OpenClipboard does not wait: it fails when somebody else has it.
        if (!OpenClipboard(nullptr)) {
            m_timer.start();
            return;
        }
        CloseClipboard();
        m_deliveredText = available;
        PostMessageW(m_window, WM_CLIPBOARDUPDATE, kReleased, 0);
    }

    QTimer m_timer;
    HWND m_window {nullptr};
    bool m_deliveredText {false};
};
#endif
