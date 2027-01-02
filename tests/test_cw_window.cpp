#include <QColor>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QJSValue>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QtTest>

#include <memory>

class CwThemeStub final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool isGlassTheme READ isGlassTheme CONSTANT)
    Q_PROPERTY(bool isLightTheme READ isLightTheme CONSTANT)
    Q_PROPERTY(bool glassTransparencySupported READ glassTransparencySupported CONSTANT)
    Q_PROPERTY(QColor bgDeep READ bgDeep CONSTANT)
    Q_PROPERTY(QColor bgMedium READ bgMedium CONSTANT)
    Q_PROPERTY(QColor panelColor READ panelColor CONSTANT)
    Q_PROPERTY(QColor borderColor READ borderColor CONSTANT)
    Q_PROPERTY(QColor glassBorder READ glassBorder CONSTANT)
    Q_PROPERTY(QColor textPrimary READ textPrimary CONSTANT)
    Q_PROPERTY(QColor textSecondary READ textSecondary CONSTANT)
    Q_PROPERTY(QColor accentColor READ accentColor CONSTANT)
    Q_PROPERTY(QColor successColor READ successColor CONSTANT)
    Q_PROPERTY(QColor warningColor READ warningColor CONSTANT)

public:
    bool isGlassTheme() const { return true; }
    bool isLightTheme() const { return false; }
    bool glassTransparencySupported() const { return true; }
    QColor bgDeep() const { return QColor(QStringLiteral("#0A1020")); }
    QColor bgMedium() const { return QColor(QStringLiteral("#14223A")); }
    QColor panelColor() const { return QColor(QStringLiteral("#192B48")); }
    QColor borderColor() const { return QColor(QStringLiteral("#DCF2FF")); }
    QColor glassBorder() const { return QColor(QStringLiteral("#DCF2FF")); }
    QColor textPrimary() const { return QColor(QStringLiteral("#F5FAFF")); }
    QColor textSecondary() const { return QColor(QStringLiteral("#AFC6DF")); }
    QColor accentColor() const { return QColor(QStringLiteral("#8DEBFF")); }
    QColor successColor() const { return QColor(QStringLiteral("#7CF4C8")); }
    QColor warningColor() const { return QColor(QStringLiteral("#FFD18A")); }
};

class CwEngineStub final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QObject *themeManager READ themeManager CONSTANT)
    Q_PROPERTY(bool cwInAscolto READ cwInAscolto WRITE setCwInAscolto NOTIFY cwInAscoltoChanged)
    Q_PROPERTY(bool catConnected READ catConnected CONSTANT)
    Q_PROPERTY(bool transmitting READ transmitting CONSTANT)
    Q_PROPERTY(bool decoPortUseRemote READ decoPortUseRemote CONSTANT)
    Q_PROPERTY(bool cwMonitorEnabled MEMBER cwMonitorEnabled CONSTANT)
    Q_PROPERTY(int cwMonitorVolume MEMBER cwMonitorVolume CONSTANT)
    Q_PROPERTY(int remoteRxVolume MEMBER remoteRxVolume CONSTANT)
    Q_PROPERTY(int frequency MEMBER frequency NOTIFY frequencyChanged)
    Q_PROPERTY(QString dxCall MEMBER dxCall NOTIFY dxCallChanged)

public:
    explicit CwEngineStub(CwThemeStub *theme)
        : m_theme(theme)
    {
        m_settings.insert(QStringLiteral("uiCwTrafficSplitRatio"), 0.68);
    }

    QObject *themeManager() const { return m_theme; }
    bool cwInAscolto() const { return m_cwInAscolto; }
    void setCwInAscolto(bool value)
    {
        if (m_cwInAscolto == value)
            return;
        m_cwInAscolto = value;
        emit cwInAscoltoChanged();
    }
    bool catConnected() const { return false; }
    bool transmitting() const { return false; }
    bool decoPortUseRemote() const { return false; }
    Q_INVOKABLE QVariantList cwMonitorOutputs() const { return {}; }
    bool cwMonitorEnabled = false;
    int cwMonitorVolume = 35;
    int remoteRxVolume = 70;
    int frequency = 7074000;
    QString dxCall;
    int loggedCount = 0;
    QString lastCall;
    Q_INVOKABLE bool registraQsoCw(const QString &call, const QString &, const QString &,
                                   const QString &, const QString &, const QString &)
    {
        if (call.trimmed().isEmpty()) return false;
        lastCall = call.trimmed();
        ++loggedCount;
        return true;
    }

    Q_INVOKABLE QVariant getSetting(const QString &key, const QVariant &fallback) const
    {
        return m_settings.value(key, fallback);
    }
    Q_INVOKABLE void setSetting(const QString &key, const QVariant &value)
    {
        m_settings.insert(key, value);
    }
    QVariant setting(const QString &key) const { return m_settings.value(key); }

signals:
    void frequencyChanged();
    void cwInAscoltoChanged();
    void dxCallChanged();

private:
    CwThemeStub *m_theme {};
    bool m_cwInAscolto {};
    QHash<QString, QVariant> m_settings;
};

class TestCwWindow final : public QObject
{
    Q_OBJECT

private slots:
    void waterfallOnlyReservesSpaceInIntegratedView();
    void compactWindowKeepsStopFixedAndTranscriptsReachable();
    void liquidGlassCwSurfaceStaysReadableAndTrafficSplitPersists();
    void enterLogsLikeButton();
    void manualWeatherFieldsPersistAndFeedMacroContext();
};

void TestCwWindow::manualWeatherFieldsPersistAndFeedMacroContext()
{
    CwThemeStub theme;
    CwEngineStub bridge(&theme);
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("appEngine"), &bridge);
    engine.rootContext()->setContextProperty(QStringLiteral("bridge"), &bridge);
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(
        DECODIUM_SOURCE_DIR "/qml/decodium/components/CwWindow.qml")));
    std::unique_ptr<QObject> object(component.create());
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY(window);
    window->setWidth(700);
    window->setHeight(700);
    window->show();
    auto *wx = window->findChild<QQuickItem *>(QStringLiteral("cwWeatherField"));
    auto *temp = window->findChild<QQuickItem *>(QStringLiteral("cwTemperatureField"));
    auto *send = window->findChild<QQuickItem *>(QStringLiteral("cwSendWeatherButton"));
    auto *log = window->findChild<QQuickItem *>(QStringLiteral("cwLogQsoButton"));
    QVERIFY(wx && temp && send && log);
    // TextField::boundingRect() covers the text, not the full input control.
    const auto bounds = [](QQuickItem *item) {
        return item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
    };
    for (int width : {640, 700, 820, 920, 1500, 1600}) {
        QSignalSpy frames(window, &QQuickWindow::frameSwapped);
        window->setWidth(width);
        window->requestUpdate();
        QTRY_VERIFY(!frames.isEmpty());
        QTRY_VERIFY(wx->width() > 0 && temp->width() > 0 && send->width() > 0);
        QTRY_VERIFY(bounds(send).right() <= window->width());
        QTRY_VERIFY(bounds(log).right() <= window->width());
        QTRY_VERIFY(bounds(temp).left() >= bounds(wx).right());
        QTRY_VERIFY(bounds(send).left() >= bounds(temp).right());
        QTRY_VERIFY(qAbs(bounds(send).center().y() - bounds(temp).center().y()) <= 1);
        QCOMPARE(send->height(), log->height());
        if (width >= 1500) {
            QTRY_VERIFY(qAbs(bounds(send).center().y() - bounds(log).center().y()) <= 1);
            QVERIFY(bounds(wx).left() >= bounds(log).right());
        } else if (width >= 820) {
            QTRY_VERIFY(bounds(wx).top() >= bounds(log).bottom());
        }
    }
    wx->forceActiveFocus();
    for (char c : QByteArray("SUNNY")) QTest::keyClick(window, static_cast<Qt::Key>(c));
    temp->forceActiveFocus();
    for (char c : QByteArray("17.4 DEG C")) QTest::keyClick(window, static_cast<Qt::Key>(c));
    QCOMPARE(bridge.setting(QStringLiteral("cwManualWeather")).toString(), QStringLiteral("sunny"));
    QCOMPARE(bridge.setting(QStringLiteral("cwManualTemperature")).toString(), QStringLiteral("17.4 deg c"));
    QVariant context;
    QVERIFY(QMetaObject::invokeMethod(window, "ctx", Q_RETURN_ARG(QVariant, context)));
    const QVariantMap map = context.value<QJSValue>().toVariant().toMap();
    QCOMPARE(map.value(QStringLiteral("wx")).toString(), QStringLiteral("sunny"));
    QCOMPARE(map.value(QStringLiteral("temp")).toString(), QStringLiteral("17.4 deg c"));
    object.reset();
    object.reset(component.create());
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    wx = object->findChild<QQuickItem *>(QStringLiteral("cwWeatherField"));
    temp = object->findChild<QQuickItem *>(QStringLiteral("cwTemperatureField"));
    QVERIFY(wx && temp);
    QCOMPARE(wx->property("text").toString(), QStringLiteral("sunny"));
    QCOMPARE(temp->property("text").toString(), QStringLiteral("17.4 deg c"));
}

void TestCwWindow::compactWindowKeepsStopFixedAndTranscriptsReachable()
{
    CwThemeStub theme;
    CwEngineStub bridge(&theme);
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("appEngine"), &bridge);
    engine.rootContext()->setContextProperty(QStringLiteral("bridge"), &bridge);
    QQmlComponent module(&engine);
    module.setData(R"(
        import QtQuick
        QtObject {
            property bool sending: false
            property bool canSend: true
            property bool errorProsignSupported: true
            property string errorShortcut: "Ctrl+H"
            property string weatherShortcut: "Ctrl+W"
            function isCwActionKey(key, modifiers) { return (key === Qt.Key_H || key === Qt.Key_W) && modifiers === Qt.ControlModifier }
            property bool remoteKey: false
            property bool decoderOn: true
            property int toneHz: 700
            property int wpm: 25
            property int decoderToneLock: 0
            property int decoderSpeedLock: 0
            property string txBackend: "audio"
            property string effectiveBackend: "rigkey"
            property string winKeyerPort: ""
            property string txSetupError: ""
            property string txText: ""
            property string decoderText: ""
            property var decoderCalls: []
            property var macros: Array.from({length: 12}, () => ({label: "CQ", text: "CQ"}))
            signal message(string text, string level)
            signal stopRequested()
            signal macroSent(int index)
            function ensureStarted() {}
            function refreshTransmitState() {}
            function availablePorts() { return [] }
            function stop() { stopRequested() }
            function macroForKey(key, modifiers) {
                if (modifiers !== Qt.ControlModifier) return -1
                if (key === Qt.Key_Z) return 0
                if (key === Qt.Key_C) return 1
                if (key === Qt.Key_L) return 2
                return -1
            }
            function sendMacro(index, context) { macroSent(index) }
        }
    )", QUrl());
    std::unique_ptr<QObject> cw(module.create());
    QVERIFY2(cw, qPrintable(module.errorString()));
    engine.rootContext()->setContextProperty(QStringLiteral("cwModule"), cw.get());
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(
        DECODIUM_SOURCE_DIR "/qml/decodium/components/CwWindow.qml")));
    std::unique_ptr<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY(window);
    auto *viewport = window->findChild<QQuickItem *>(QStringLiteral("cwControlsViewport"));
    auto *stop = window->findChild<QQuickItem *>(QStringLiteral("cwStopButton"));
    auto *centre = window->findChild<QQuickItem *>(QStringLiteral("cwAutoCenter"));
    auto *rx = window->findChild<QQuickItem *>(QStringLiteral("cwRxTranscriptBox"));
    auto *tx = window->findChild<QQuickItem *>(QStringLiteral("cwTxTranscriptBox"));
    QVERIFY(viewport && stop && centre && rx && tx);
    window->resize(640, 620);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto overflow = [&] {
        return viewport->property("contentHeight").toReal() - viewport->height();
    };
    const auto inView = [viewport](QQuickItem *item) {
        return viewport->boundingRect().contains(item->mapRectToItem(viewport, item->boundingRect()));
    };
    QTRY_VERIFY(viewport->height() > 0 && overflow() > 0);
    QTRY_VERIFY(viewport->property("interactive").toBool());
    const QPointF stopPos = stop->mapToScene(stop->boundingRect().center());
    // At the minimum width the VFO and centre button need their own row.
    const auto centreY = centre->mapToItem(viewport, QPointF()).y();
    QVERIFY(viewport->setProperty("contentY", qBound(0.0, centreY - viewport->height() / 2,
                                                    overflow())));
    QTRY_VERIFY(inView(centre));
    QVERIFY(viewport->setProperty("contentY", overflow()));
    QTRY_VERIFY(inView(rx) && inView(tx));
    const auto aligned = [rx, tx] {
        return rx->mapToScene(QPointF()).y() == tx->mapToScene(QPointF()).y()
            && rx->height() == tx->height();
    };
    QTRY_VERIFY(aligned());
    QCOMPARE(stop->mapToScene(stop->boundingRect().center()), stopPos);
    QSignalSpy stopped(cw.get(), SIGNAL(stopRequested()));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, stopPos.toPoint());
    QTRY_COMPARE(stopped.count(), 1);
    window->resize(1180, 960);
    QTRY_VERIFY(!viewport->property("interactive").toBool());
    QTRY_COMPARE(viewport->property("contentY").toReal(), 0.0);
    QTRY_VERIFY(inView(centre) && inView(rx) && inView(tx));
    QTRY_VERIFY(aligned());
    const auto previousHeight = rx->height();
    QVERIFY(cw->setProperty("decoderCalls", QStringList{"YI1CW"}));
    QTRY_VERIFY(rx->height() < previousHeight && aligned());
    QVERIFY(window->setProperty("transmitWhileTyping", true));
    QTRY_VERIFY(inView(rx) && inView(tx) && aligned());
    QVERIFY(window->setProperty("transmitWhileTyping", false));
    auto *call = window->findChild<QQuickItem *>(QStringLiteral("cwLogCallField"));
    QVERIFY(call);
    window->requestActivate();
    QTRY_VERIFY(window->isActive());
    call->forceActiveFocus();
    QTRY_VERIFY(call->hasActiveFocus());
    QSignalSpy sent(cw.get(), SIGNAL(macroSent(int)));
    for (int i = 0; i < 10; ++i) {
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
    }
    QCOMPARE(sent.size(), 30);
    QCOMPARE(sent.at(0).at(0).toInt(), 0);
    QCOMPARE(sent.at(1).at(0).toInt(), 1);
    QCOMPARE(sent.at(2).at(0).toInt(), 2);
    auto *received = window->findChild<QQuickItem *>(QStringLiteral("cwRxTranscriptText"));
    QVERIFY(received);
    received->forceActiveFocus();
    QTRY_VERIFY(received->hasActiveFocus());
    QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
    QCOMPARE(sent.size(), 31);
    QCOMPARE(sent.last().at(0).toInt(), 1);
    QVERIFY(cw->setProperty("sending", true));
    QVERIFY(window->setProperty("queuedTypedText", QStringLiteral("QUEUED")));
    QTest::keyClick(window, Qt::Key_Escape);
    QCOMPARE(stopped.count(), 2);
    QCOMPARE(window->property("queuedTypedText").toString(), QString());
    call->forceActiveFocus();
    QTRY_VERIFY(call->hasActiveFocus());
    QTest::keyClick(window, Qt::Key_Escape);
    QCOMPARE(stopped.count(), 3);
}

void TestCwWindow::waterfallOnlyReservesSpaceInIntegratedView()
{
    CwThemeStub theme;
    CwEngineStub bridge(&theme);
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("appEngine"), &bridge);
    engine.rootContext()->setContextProperty(QStringLiteral("bridge"), &bridge);

    // Keep the real Loader and layout, without requiring the radio's PanadapterItem.
    QQmlComponent waterfall(&engine);
    waterfall.setData(R"(
        import QtQuick
        Item {
            property bool showControls: true
            property bool controlsExpanded: true
            property bool controlsOverflow: false
            readonly property real controlsHeight: controlsExpanded ? 166 : 0
            function setControlsExpanded(expanded) { controlsExpanded = expanded }
        }
    )", QUrl());
    QVERIFY2(waterfall.isReady(), qPrintable(waterfall.errorString()));
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(
        DECODIUM_SOURCE_DIR "/qml/decodium/components/CwWindow.qml")));
    std::unique_ptr<QObject> object(component.create());
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY(window);
    auto *header = window->findChild<QQuickItem *>(QStringLiteral("cwWorkspaceHeader"));
    auto *loader = window->findChild<QQuickItem *>(QStringLiteral("cwIntegratedWaterfall"));
    auto *radio = window->findChild<QQuickItem *>(QStringLiteral("cwRadioStatus"));
    QVERIFY(header && loader && radio);
    QVERIFY(loader->setProperty("sourceComponent", QVariant::fromValue(&waterfall)));
    const auto gap = [&] { return radio->y() - (header->y() + header->height()); };

    window->show();
    QTRY_VERIFY(header->height() > 0 && radio->height() > 0);
    auto *mode = header->findChild<QQuickItem *>("workspaceModeCombo");
    auto *view = header->findChild<QQuickItem *>("workspaceLayoutCombo");
    auto *show = header->findChild<QQuickItem *>("workspaceShowWaterfallControls");
    QVERIFY(mode && view && show);
    QVERIFY(!show->isVisible());
    QTRY_COMPARE(mode->size(), QSizeF(112, 32));
    QTRY_COMPARE(view->size(), mode->size());
    QTRY_VERIFY(qAbs(gap() - 8.0) <= 1.0);
    QVERIFY(!loader->isVisible());

    QVERIFY(window->setProperty("integratedLayout", true));
    QTRY_VERIFY(loader->isVisible() && loader->height() >= 266);
    QCOMPARE(view->size(), mode->size());
    QTRY_VERIFY(qAbs(gap() - loader->height() - 16.0) <= 1.0);
    auto *item = loader->property("item").value<QObject *>();
    QVERIFY(item);
    QVERIFY(!show->isVisible());
    QVERIFY(item->setProperty("controlsExpanded", false));
    QTRY_VERIFY(loader->height() >= 100 && loader->height() <= 190);
    QTRY_VERIFY(qAbs(gap() - loader->height() - 16.0) <= 1.0);
    QTRY_VERIFY(show->isVisible() && show->width() > 0);
    QCOMPARE(show->property("text").toString(), QStringLiteral("Show waterfall controls"));
    QVERIFY(show->x() >= mode->x() + mode->width());
    QVERIFY(show->x() + show->width() < view->x());
    QVERIFY(qAbs(show->y() + show->height() / 2 - view->y() - view->height() / 2) <= 1.0);
    const auto centre = show->mapToScene(show->boundingRect().center()).toPoint();
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, centre);
    QTRY_VERIFY(item->property("controlsExpanded").toBool());
    QTRY_VERIFY(!show->isVisible() && loader->height() >= 266);

    // A wrapped toolbar in a short slot must still be collapsible from its header.
    QVERIFY(item->setProperty("controlsOverflow", true));
    QTRY_VERIFY(show->isVisible());
    QCOMPARE(show->property("text").toString(), QStringLiteral("Hide waterfall controls"));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                      show->mapToScene(show->boundingRect().center()).toPoint());
    QTRY_VERIFY(!item->property("controlsExpanded").toBool());
    QCOMPARE(show->property("text").toString(), QStringLiteral("Show waterfall controls"));
    QVERIFY(item->setProperty("showControls", false));
    QTRY_VERIFY(!show->isVisible());
    QVERIFY(item->setProperty("showControls", true));
    QTRY_VERIFY(show->isVisible());
    QVERIFY(window->setProperty("integratedLayout", false));
    QTRY_VERIFY(qAbs(gap() - 8.0) <= 1.0);
    QVERIFY(!loader->isVisible());
    QVERIFY(!show->isVisible());
    QVERIFY(bridge.cwInAscolto());
}

void TestCwWindow::enterLogsLikeButton()
{
    CwThemeStub theme;
    CwEngineStub bridge(&theme);
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("appEngine"), &bridge);
    engine.rootContext()->setContextProperty(QStringLiteral("bridge"), &bridge);
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(DECODIUM_SOURCE_DIR "/qml/decodium/components/CwWindow.qml")));
    std::unique_ptr<QObject> object(component.create());
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY(window);
    window->show();
    auto *call = window->findChild<QQuickItem *>(QStringLiteral("cwLogCallField"));
    auto *button = window->findChild<QQuickItem *>(QStringLiteral("cwLogQsoButton"));
    QVERIFY(call && button);
    call->setProperty("text", QStringLiteral("K1ABC"));
    call->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_Return);
    QTRY_COMPARE(bridge.loggedCount, 1);
    QCOMPARE(bridge.lastCall, QStringLiteral("K1ABC"));
    call->setProperty("text", QStringLiteral("K2XYZ"));
    const QPoint pos = button->mapToScene(QPointF(button->width()/2, button->height()/2)).toPoint();
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, pos);
    QTRY_COMPARE(bridge.loggedCount, 2);
    QCOMPARE(bridge.lastCall, QStringLiteral("K2XYZ"));
    call->setProperty("text", QStringLiteral("   "));
    call->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_Return);
    QCOMPARE(bridge.loggedCount, 2);
}

void TestCwWindow::liquidGlassCwSurfaceStaysReadableAndTrafficSplitPersists()
{
    CwThemeStub theme;
    CwEngineStub bridge(&theme);
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("appEngine"), &bridge);
    engine.rootContext()->setContextProperty(QStringLiteral("bridge"), &bridge);

    QQmlComponent component(
        &engine,
        QUrl::fromLocalFile(QStringLiteral(
            DECODIUM_SOURCE_DIR "/qml/decodium/components/CwWindow.qml")));
    std::unique_ptr<QObject> object(component.create());
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));

    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY(window != nullptr);
    QTRY_VERIFY(window->property("liquidGlassEnabled").toBool());

    const QColor contentSurface = qvariant_cast<QColor>(window->property("cContentSurface"));
    const QColor readSurface = qvariant_cast<QColor>(window->property("cReadSurface"));
    QCOMPARE(contentSurface.alpha(), 245); // 96% opacity: readable over any backdrop.
    QCOMPARE(readSurface.alpha(), 251);    // Transcript needs still more contrast.
    QTRY_COMPARE(window->property("trafficSplitRatio").toDouble(), 0.68);

    // Exercise the actual MouseArea, not merely its helper function: a drag
    // must change the split and commit the result on release.
    auto *divider = window->findChild<QQuickItem *>(QStringLiteral("cwTrafficDivider"));
    QVERIFY(divider != nullptr);
    // The offscreen display can be smaller than the full desktop at high DPI.
    // This test must drag the real divider without first scrolling it into view.
    window->resize(920, 760);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QTRY_VERIFY(divider->width() > 0 && divider->height() > 100);

    // RX and TX content must belong to their bordered transcript panels.  In
    // particular, the first visible line must not be laid out in the header
    // gap above a ScrollView background (the original CW-window regression).
    auto *rxBox = window->findChild<QQuickItem *>(QStringLiteral("cwRxTranscriptBox"));
    auto *txBox = window->findChild<QQuickItem *>(QStringLiteral("cwTxTranscriptBox"));
    auto *rxText = window->findChild<QQuickItem *>(QStringLiteral("cwRxTranscriptText"));
    auto *txText = window->findChild<QQuickItem *>(QStringLiteral("cwTxTranscriptText"));
    QVERIFY(rxBox != nullptr);
    QVERIFY(txBox != nullptr);
    QVERIFY(rxText != nullptr);
    QVERIFY(txText != nullptr);
    QVERIFY(rxBox->property("clip").toBool());
    QVERIFY(txBox->property("clip").toBool());
    rxText->setProperty("text", QStringLiteral("[RX] TEST MESSAGE"));
    txText->setProperty("text", QStringLiteral("[TX] TEST MESSAGE"));
    QTRY_VERIFY(rxBox->width() > 0 && rxBox->height() >= 70);
    QTRY_VERIFY(txBox->width() > 0 && txBox->height() >= 70);
    const QRectF rxBoxScene(rxBox->mapToScene(QPointF(0, 0)),
                            QSizeF(rxBox->width(), rxBox->height()));
    const QRectF txBoxScene(txBox->mapToScene(QPointF(0, 0)),
                            QSizeF(txBox->width(), txBox->height()));
    const QPointF rxTextOrigin = rxText->mapToScene(
        QPointF(rxText->property("leftPadding").toReal(),
                rxText->property("topPadding").toReal()));
    const QPointF txTextOrigin = txText->mapToScene(
        QPointF(txText->property("leftPadding").toReal(),
                txText->property("topPadding").toReal()));
    QVERIFY(rxBoxScene.adjusted(1, 1, -1, -1).contains(rxTextOrigin));
    QVERIFY(txBoxScene.adjusted(1, 1, -1, -1).contains(txTextOrigin));

    const double ratioBeforeDrag = window->property("trafficSplitRatio").toDouble();
    const QPoint pressPoint = divider->mapToScene(
        QPointF(divider->width() / 2.0, divider->height() / 2.0)).toPoint();
    const QPoint dragPoint(qMin(window->width() - 190, pressPoint.x() + 80), pressPoint.y());
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, pressPoint);
    QTest::mouseMove(window, dragPoint, 20);
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, dragPoint);
    QTRY_VERIFY(window->property("trafficSplitRatio").toDouble() > ratioBeforeDrag);
    QTRY_COMPARE(bridge.setting(QStringLiteral("uiCwTrafficSplitRatio")).toDouble(),
                 window->property("trafficSplitRatio").toDouble());

    // A drag near the edge cannot collapse a pane below its 180 px minimum.
    QVERIFY(QMetaObject::invokeMethod(window, "setTrafficSplitFromX",
                                      Q_ARG(QVariant, QVariant(10.0)),
                                      Q_ARG(QVariant, QVariant(1000.0))));
    QTRY_COMPARE(window->property("trafficSplitRatio").toDouble(), 0.18);

    // The final ratio is stored only when the drag finishes (or is cancelled),
    // exactly as the UI's MouseArea does.
    window->setProperty("trafficSplitRatio", 0.61);
    QVERIFY(QMetaObject::invokeMethod(window, "persistTrafficSplitRatio"));
    QCOMPARE(bridge.setting(QStringLiteral("uiCwTrafficSplitRatio")).toDouble(), 0.61);
    QSignalSpy releaseSpy(window, SIGNAL(releaseRequested()));
    QVERIFY(releaseSpy.isValid());
    QVERIFY(bridge.cwInAscolto());
    window->close();
    QTRY_COMPARE(releaseSpy.count(), 1);
    QTRY_VERIFY(!window->isVisible());
    QTRY_VERIFY(!bridge.cwInAscolto());
}

QTEST_MAIN(TestCwWindow)
#include "test_cw_window.moc"
