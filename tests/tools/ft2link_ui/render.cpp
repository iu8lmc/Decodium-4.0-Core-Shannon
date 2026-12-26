// Offscreen screenshots and mouse tests of the production FT2-Link panel.
// Usage: test_ft2link_ui <FT2LinkPanel.qml> <output-directory> [--before]
#include "controllers/FT2LinkQmlAdapter.hpp"
#include <QDir>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlPropertyMap>
#include <QQuickItem>
#include <QQuickView>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <stdexcept>

static void check(bool passed, const QString &what)
{
    if (!passed)
        throw std::runtime_error(what.toStdString());
}

static QQuickItem *visibleItem(QQuickItem *item, const QString &name)
{
    if (!item->isVisible())
        return nullptr;
    if (item->objectName() == name)
        return item;
    for (auto *child : item->childItems())
        if (auto *match = visibleItem(child, name))
            return match;
    return nullptr;
}

int main(int argc, char **argv) try
{
    QTemporaryDir home;
    if (!home.isValid())
        return 2;
    qputenv("HOME", home.path().toUtf8());
    qputenv("CFFIXED_USER_HOME", home.path().toUtf8());
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_QUICK_BACKEND", "software");
    qputenv("QT_QUICK_CONTROLS_STYLE", "Material");
    qputenv("QT_QUICK_CONTROLS_MATERIAL_THEME", "Dark");
    QStandardPaths::setTestModeEnabled(true);
    QGuiApplication app(argc, argv);
    app.setApplicationName("test_ft2link_ui"); // adapter skips the local store
    const auto args = app.arguments();
    if (args.size() < 3)
        return 2;
    const bool before = args.contains("--before");
    const QDir output(args[2]);
    if (!output.mkpath("."))
        return 2;

    FT2LinkQmlAdapter adapter;
    adapter.setLocalStation("9H1SR", "JM75FV", "Salvo");
    QSignalSpy tx(&adapter, &FT2LinkQmlAdapter::radioTxAudioRequested);
#if QT_VERSION >= QT_VERSION_CHECK(6, 11, 0)
    auto *bridge = QQmlPropertyMap::create(&app);
#else
    auto *bridge = new QQmlPropertyMap(&app);
#endif
    bridge->insert({{"callsign", "9H1SR"}, {"grid", "JM75FV"}, {"frequency", 7074000},
                    {"dialFrequency", 7074000}, {"deepSearchEnabled", true},
                    {"lowCpuModeEnabled", false}, {"ft2LinkSatelliteHalfDuplexStatus", QVariantMap{}},
                    {"themeManager", QVariantMap{{"isGlassTheme", false}}}});
    QQuickView view;
    QSignalSpy warnings(view.engine(), &QQmlEngine::warnings);
    view.rootContext()->setContextProperty("ft2Link", &adapter);
    view.rootContext()->setContextProperty("bridge", bridge);
    view.rootContext()->setContextProperty("decodiumMonoFontFamily",
        QFontDatabase::systemFont(QFontDatabase::FixedFont).family());
    view.setColor(QColor("#070b13"));
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.resize(1440, 850);
    view.setSource(QUrl::fromLocalFile(QFileInfo(args[1]).absoluteFilePath()));
    auto *panel = view.rootObject();
    if (!panel)
        return 3;
    view.show();

    auto capture = [&](QString name) {
        QTest::qWait(110);
        auto image = view.grabWindow();
        check(image.save(output.filePath(name + ".png")), "capture " + name);
    };
    auto item = [&](QString name) { return visibleItem(view.contentItem(), name); };
    auto click = [&](QString name) {
        auto *button = item(name);
        check(button && button->isEnabled(), "button " + name);
        const auto pos = button->mapToScene(button->boundingRect().center()).toPoint();
        check(QRect({}, view.size()).contains(pos), "viewport " + name);
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, pos);
        QTest::qWait(140);
    };
    auto series = [&](QString state) {
        for (auto size : {QSize(1856, 498), QSize(800, 460), QSize(1024, 650),
                          QSize(1920, 1080), QSize(1440, 850)}) {
            const bool dock = size.width() == 1856;
            panel->setProperty("poppedOut", !dock);
            if (before)
                panel->setProperty("toolTabsExternal", true);
            view.resize(size);
            capture(QString("%1-%2x%3").arg(state).arg(size.width()).arg(size.height()));
            if (!before) {
                check((item("ft2Stop") != nullptr) == !dock, "halt visibility");
                if (state == "chat") {
                    auto *input = item("ft2Composer");
                    check(input && view.height() >= input->mapToScene(QPointF(0, input->height())).y(),
                          "composer in viewport");
                    check(item("ft2Messages") && item("ft2Messages")->property("atYEnd").toBool(),
                          "latest message in view after resizing");
                }
            }
        }
    };
    series("empty");
    const auto now = QDateTime::currentMSecsSinceEpoch();
    adapter.observeStation("K1ABC", "FN42", "Ann", true, true, true, true, true, 2, 0, now - 30000);
    adapter.observeStation("IU8LMC", "JN70", "Martino", false, true, true, true, true, 2, 1, now - 52000);
    adapter.observeStation("JA1XYZ", "PM95", "Nori", true, true, true, false, false, 1, 0, now - 70000);
    series("stations");
    FT2LinkQmlAdapter peer;
    peer.setLocalStation("K1ABC", "FN42", "Ann");
    auto hello = adapter.startSessionHelloBytes("K1ABC", now - 29900);
    if (!adapter.receiveHelloAckBytes(peer.answerHelloBytes("9H1SR", hello, now - 29000), now - 28000))
        return 4;
    const auto id = adapter.activeSessionId();
    adapter.appendIncomingText(id, "Good morning Salvo, are you receiving me?", now - 21100);
    adapter.queueOutgoingText(id, "Hi Ann! Solid copy here in Malta. Thanks for the call.", now - 14700);
    adapter.appendIncomingText(id, "Great, you're 579 here in Boston.", now - 7000);
    series("chat");
    check(panel->property("selectedMessages").toList().size() == 3 && adapter.stationCount() == 3, "session data");

    if (!before) {
        // Main.qml owns the window. Exercise the requests and apply its panel flags.
        QSignalSpy pop(panel, SIGNAL(popDockRequested()));
        QSignalSpy full(panel, SIGNAL(fullScreenRequested()));
        QSignalSpy halt(panel, SIGNAL(haltRequested()));
        click("ft2Stop");
        check(halt.size() == 1, "halt request");
        click("ft2Composer");
        check(item("ft2Composer")->hasActiveFocus(), "composer focus");
        item("ft2Composer")->setProperty("text", "Draft");
        for (bool state : {false, true}) {
            click("ft2Pop");
            panel->setProperty("poppedOut", state);
            QTest::qWait(50);
        }
        click("ft2Full");
        panel->setProperty("fullScreenActive", true);
        capture("fullscreen-button");
        click("ft2Full");
        panel->setProperty("fullScreenActive", false);
        check(pop.size() == 2 && full.size() == 2, "dock and fullscreen requests");
        check(item("ft2Composer") && item("ft2Composer")->property("text") == "Draft"
              && panel->property("selectedSessionId").toInt() == id, "draft and session retention");
        const int initialSize = panel->property("chatFontSize").toInt();
        for (int i = 0; i < 4; ++i)
            click("ft2Larger");
        check(panel->property("chatFontSize").toInt() == initialSize + 8, "chat zoom");
        QTest::mouseMove(&view, QPoint(10, 10));
        QTest::qWait(250);
        capture("large-text");
        for (int i = 0; i < 4; ++i)
            click("ft2Smaller");
        check(panel->property("chatFontSize").toInt() == initialSize, "restore chat text size");
    }
    for (int i = 1; i <= 18; ++i) {
        const int page = i % 18;
        if (before) {
            QMetaObject::invokeMethod(panel, "openToolPage", Q_ARG(QVariant, page));
        } else {
            const auto button = QString("ft2Page%1").arg(page);
            if (!item(button))
                click("ft2Tools");
            click(button);
        }
        capture(QString("page-%1").arg(page));
        check(panel->property("toolPageIndex").toInt() == page, QString("page %1").arg(page));
        if (!before)
            check(item("ft2Add") && panel->property("stations").toList().size() == 3,
                  QString("station directory on page %1").arg(page));
    }
    if (!before) {
        for (QString name : {"ft2Tools", "ft2Add", "ft2Settings", "ft2Diagnostics", "ft2Radio"}) {
            if (name == "ft2Radio") {
                panel->setProperty("showDirectory", false);
                view.resize(800, 460);
                QTest::qWait(100);
            }
            click(name);
            capture(name);
            check(panel->property("popupOpen").toBool(), "popup " + name);
            if (name == "ft2Add") {
                auto *input = view.activeFocusItem();
                check(input && input != item("ft2Composer") && input->property("text").isValid(),
                      "callsign focus");
                input->setProperty("text", "G3ABC");
                QTest::keyClick(&view, Qt::Key_Return);
                check(adapter.stationCount() == 4, "manual station");
            } else {
                QTest::keyClick(&view, Qt::Key_Escape);
            }
            QTest::qWait(250);
            check(!panel->property("popupOpen").toBool(), "close " + name);
        }
        // A periodic refresh or a new message must not interrupt history reading.
        for (int i = 0; i < 12; ++i)
            adapter.appendIncomingText(id, QStringLiteral("History %1").arg(i), now + i);
        QTest::qWait(180);
        auto *list = item("ft2Messages");
        check(list && list->property("atYEnd").toBool(), "following latest message");
        auto offset = [list]() { return list->property("contentY").toReal() - list->property("originY").toReal(); };
        panel->setProperty("chatScrollPinned", false);
        list->setProperty("contentY", list->property("originY").toReal() + 110);
        QTest::qWait(80);
        const auto start = offset();
        check(start > 0 && !list->property("atYEnd").toBool(), "scrolled into history");
        check(QMetaObject::invokeMethod(panel, "refreshLivePollState"), "refresh");
        QTest::qWait(180);
        check(qAbs(start - offset()) < 2, "history position on poll");
        adapter.appendIncomingText(id, "New while reading", now + 13);
        QTest::qWait(180);
        check(qAbs(start - offset()) < 2 && panel->property("chatUnreadBelow").toBool(),
              "history position on incoming message");
        click("ft2Latest");
        check(list->property("atYEnd").toBool() && !panel->property("chatUnreadBelow").toBool(),
              "return to latest message");
    }
    check(tx.isEmpty() && !adapter.radioTxArmed() && warnings.isEmpty(), "TX or QML warnings");
    qInfo() << "FT2-Link UI passed" << output.absolutePath();
}
catch (const std::exception &error) {
    qCritical() << "FT2-Link UI failed" << error.what();
    return 1;
}
