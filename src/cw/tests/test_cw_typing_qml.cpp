#include "CwController.h"
#include "CwCatText.h"
#include "MultiCwController.h"

#include <QFile>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>
#include <cmath>
#include <memory>

using namespace decodium::cw;

class TestCwTypingQml : public QObject {
    Q_OBJECT

    static void verifyTxHeader(QQuickWindow *window, bool paired)
    {
        auto *box = window->findChild<QQuickItem *>("cwTxTranscriptBox");
        auto *viewport = window->findChild<QQuickItem *>("cwControlsViewport");
        auto *typing = window->findChild<QQuickItem *>("cwTxWhileTyping");
        QVERIFY(box && viewport && typing);
        const auto bounds = box->mapRectToScene(box->boundingRect());
        const auto typed = typing->mapRectToScene(typing->boundingRect());
        QList<QRectF> actions;
        for (const char *name : {"cwStraightKey", "cwErrorSignal", "cwShowProgress", "cwClearTx"}) {
            auto *item = window->findChild<QQuickItem *>(name);
            QVERIFY2(item && item->isVisible() && item->height() > 0, name);
            QVERIFY2(item->width() + 1 >= item->implicitWidth(), name);
            QVERIFY2(viewport->boundingRect().contains(item->mapRectToItem(viewport, item->boundingRect())), name);
            const auto rect = item->mapRectToScene(item->boundingRect());
            QVERIFY2(rect.left() >= bounds.left() && rect.right() <= bounds.right(), name);
            QVERIFY2(rect.bottom() <= bounds.top(), name);
            QVERIFY2(typed.bottom() <= rect.top() || typed.right() <= rect.left(), name);
            actions.append(rect);
        }
        const int columns = paired ? 2 : 4;
        for (int i = 1; i < actions.size(); ++i) {
            if (i % columns) {
                QCOMPARE(actions[i].top(), actions[i - 1].top());
                QVERIFY(actions[i].left() >= actions[i - 1].right());
            }
            if (i >= columns) {
                QCOMPARE(actions[i].left(), actions[i - columns].left());
                QVERIFY(actions[i].top() >= actions[i - columns].bottom());
            }
        }
    }

private slots:
    void clearResetsMultiSignalWithoutSwitchingItOff()
    {
        QFile file(QFINDTESTDATA("../../../tests/fixtures/cw/multicw-5.s16le"));
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(file.errorString()));
        const auto bytes = file.readAll();
        QVector<short> samples(bytes.size() / sizeof(qint16));
        qFromLittleEndian<qint16>(bytes.constData(), samples.size(), samples.data());

        CwController cw;
        CwController::Hooks hooks;
        hooks.sendAudio = [](const QString&, int) { return true; };
        cw.setHooks(hooks);
        MultiCwController multi;
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("cwModule", &cw);
        engine.rootContext()->setContextProperty("multiCwModule", &multi);
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(CW_WINDOW_QML)));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(object.get());
        QVERIFY(window);
        window->resize(1280, 900);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *clear = window->findChild<QQuickItem *>("cwClearDecoders");
        auto *list = window->findChild<QQuickItem *>("cwMultiSignalList");
        auto *toggle = window->findChild<QQuickItem *>("cwMultiSignal");
        auto *tx = window->findChild<QQuickItem *>("cwTxTranscriptText");
        auto *mark = window->findChild<QQuickItem *>("cwTxProgressMark");
        QVERIFY(clear && list && toggle && tx && mark);
        const auto clickClear = [&] {
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              clear->mapToScene(clear->boundingRect().center()).toPoint());
        };

        multi.setActive(true);
        multi.feed(samples, 12000);
        QTRY_COMPARE(list->property("count").toInt(), 5);
        QVERIFY(list->isVisible());
        QSignalSpy singleCleared(&cw, &CwController::decodedStationsCleared);
        QSignalSpy toggled(&multi, &MultiCwController::activeChanged);
        cw.sendText("CQ TEST", {});
        QTRY_VERIFY(tx->property("text").toString().endsWith("CQ TEST") && mark->isVisible());
        // More audio may still be waiting for the throttled display update.
        multi.feed(samples.first(12000), 12000);
        clickClear();
        QCOMPARE(singleCleared.count(), 1);
        QVERIFY(cw.txText().isEmpty());
        QVERIFY(tx->property("text").toString().isEmpty());
        QCOMPARE(cw.txProgressIndex(), -1);
        QVERIFY(!mark->isVisible());
        QVERIFY(cw.sending()); // Clear must not act as Stop.
        QCOMPARE(list->property("count").toInt(), 0);
        QVERIFY(!list->isVisible());
        QCOMPARE(toggled.count(), 0);
        QVERIFY(toggle->property("checked").toBool());
        multi.feed(QVector<short>(36000, 0), 12000);
        QTest::qWait(250);
        QVERIFY(multi.channels().isEmpty());
        QVERIFY(tx->property("text").toString().isEmpty() && !mark->isVisible());
        cw.stop();

        // New signals are still decoded. Clear also removes hidden results.
        multi.feed(samples, 12000);
        QTRY_COMPARE(list->property("count").toInt(), 5);
        multi.setActive(false);
        QVERIFY(!multi.channels().isEmpty());
        cw.sendText("73", {});
        cw.stop();
        QVERIFY(tx->property("text").toString().endsWith("73"));
        QVERIFY(!cw.txText().contains("CQ TEST"));
        clickClear();
        QVERIFY(tx->property("text").toString().isEmpty());
        QVERIFY(!multi.active());
        QVERIFY(multi.channels().isEmpty());
        multi.setActive(true);
        QCOMPARE(list->property("count").toInt(), 0);
    }

    void centerTargetIsLocalAndExplained_data()
    {
        QTest::addColumn<int>("width");
        QTest::newRow("compact") << 640;
        QTest::newRow("normal") << 920;
    }

    void centerTargetIsLocalAndExplained()
    {
        QFETCH(int, width);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath("cw.ini"), QSettings::IniFormat);
        settings.setValue("CW/toneHz", 600);
        CwController cw;
        int tunes = 0, sends = 0, pttChanges = 0;
        CwController::Hooks hooks;
        hooks.rigKeyerAvailable = [] { return true; };
        hooks.tuneFrequency = [&](double) { ++tunes; return true; };
        hooks.sendRigMorse = [&](const QString&, int) { ++sends; return true; };
        hooks.rigPtt = [&](bool) { ++pttChanges; };
        cw.setHooks(hooks);
        cw.deferStart(&settings);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("cwModule", &cw);
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(CW_WINDOW_QML)));
        std::unique_ptr<QObject> window(component.create());
        QVERIFY2(window, qPrintable(component.errorString()));
        window->setProperty("width", width);
        auto* label = window->findChild<QObject*>(QStringLiteral("cwCenterTargetLabel"));
        auto* target = window->findChild<QObject*>(QStringLiteral("cwCenterTarget"));
        auto* explanation = window->findChild<QObject*>(QStringLiteral("cwCenterTargetHelp"));
        QVERIFY(label);
        QVERIFY(target);
        QVERIFY(explanation);
        QCOMPARE(label->property("text").toString(), QStringLiteral("Center target (RX)"));
        QVERIFY(explanation->property("text").toString().contains("does not read or change"));
        auto* quickWindow = qobject_cast<QQuickWindow*>(window.get());
        QVERIFY(quickWindow);
        quickWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
        // The explanation must remain visible (and wrapped) in both layouts.
        for (QObject* control : {label, target, explanation}) {
            auto* item = qobject_cast<QQuickItem*>(control);
            QVERIFY(item);
            QTRY_VERIFY(item->isVisible() && item->width() > 0 && item->height() > 0);
            const QPointF origin = item->mapToScene(QPointF(0, 0));
            QVERIFY(origin.x() >= 0 && origin.y() >= 0);
            QVERIFY(origin.x() + item->width() <= quickWindow->width());
            QVERIFY(origin.y() + item->height() <= quickWindow->height());
        }
        QCOMPARE(cw.toneHz(), 600);
        QCOMPARE(target->property("currentText").toString(), QStringLiteral("600 Hz"));
        // Selecting 700 is a local target change, not a CAT operation. The
        // VFO must only move when the operator explicitly presses Center CW.
        target->setProperty("currentIndex", 5);
        QVERIFY(QMetaObject::invokeMethod(target, "activated", Q_ARG(int, 5)));
        QCOMPARE(cw.toneHz(), 700);
        QCOMPARE(settings.value("CW/toneHz").toInt(), 700);
        QCOMPARE(cw.decoderToneLock(), 0); // Does not replace the decoder filter.
        QCOMPARE(tunes, 0);
        QCOMPARE(sends, 0);
        QCOMPARE(pttChanges, 0);
    }

    void holdButtonCapturesAutoToneAndReleasesIt()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath("cw.ini"), QSettings::IniFormat);
        CwController cw;
        cw.deferStart(&settings);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("cwModule", &cw);
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(CW_WINDOW_QML)));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(object.get());
        QVERIFY(window);
        window->resize(640, 800);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *tone = window->findChild<QQuickItem *>("cwDecoderTone");
        auto *hold = window->findChild<QQuickItem *>("cwHoldDecoderTone");
        auto *speed = window->findChild<QQuickItem *>("cwDecoderSpeed");
        auto *viewport = window->findChild<QQuickItem *>("cwControlsViewport");
        QVERIFY(hold && tone && speed && viewport);
        QTRY_VERIFY(hold->isVisible() && hold->isEnabled());
        QCOMPARE(hold->property("text").toString(), QStringLiteral("Hold tone"));
        auto *label = hold->property("contentItem").value<QQuickItem *>();
        QVERIFY(label && label->isVisible());
        QCOMPARE(label->property("text").toString(), QStringLiteral("Hold tone"));
        QTRY_VERIFY(label->width() + 1 >= label->implicitWidth());
        QVERIFY(viewport->boundingRect().contains(hold->mapRectToItem(viewport, hold->boundingRect())));
        const auto bounds = hold->mapRectToScene(hold->boundingRect());
        const auto combo = tone->mapRectToScene(tone->boundingRect());
        QVERIFY(bounds.left() >= combo.right() && bounds.right() <= window->width());
        QVERIFY(combo.top() <= bounds.center().y() && combo.bottom() >= bounds.center().y());
        QVERIFY(!bounds.intersects(speed->mapRectToScene(speed->boundingRect())));
        const auto autoHint = hold->property("toneHint").toString();
        QVERIFY(autoHint.contains("Auto"));
        auto clickHold = [&] {
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              hold->mapToScene(hold->boundingRect().center()).toPoint());
        };
        QVector<short> audio(6000, 0);
        bool down = false;
        for (const auto& event : timelineFor("CQ CQ CQ DE IU8LMC TEST", 20)) {
            for (int i = 0; i < event.deltaMs * 12; ++i)
                audio.append(down ? short(8000 * std::sin(audio.size() * 2.0 * 3.141592653589793 * 641 / 12000)) : 0);
            down = event.down;
        }
        cw.feedRxAudio(audio, 12000);
        QCOMPARE(cw.autoDecoderTone(), 641);
        QCOMPARE(tone->property("currentText").toString(), QStringLiteral("Auto"));
        clickHold();
        QCOMPARE(cw.decoderToneLock(), 641);
        QCOMPARE(cw.heldDecoderTone(), 641);
        QVERIFY(window->property("toneHeld").toBool());
        QVERIFY(hold->property("toneHint").toString().contains("641 Hz"));
        QCOMPARE(tone->property("currentText").toString(), QStringLiteral("641 Hz"));
        clickHold();
        QCOMPARE(cw.decoderToneLock(), 0);
        QCOMPARE(cw.heldDecoderTone(), 0);
        QCOMPARE(cw.autoDecoderTone(), 641);
        QVERIFY(!window->property("toneHeld").toBool());
        QCOMPARE(hold->property("toneHint").toString(), autoHint);
        QCOMPARE(tone->property("currentText").toString(), QStringLiteral("Auto"));
        cw.setDecoderToneLock(637);
        QCOMPARE(cw.autoDecoderTone(), 0);
        QCOMPARE(tone->property("currentText").toString(), QStringLiteral("637 Hz"));
        QVERIFY(!hold->isEnabled());
        cw.setDecoderToneLock(0);
        cw.feedRxAudio(audio, 12000);
        clickHold();
        QCOMPARE(cw.heldDecoderTone(), 641);
        window->close();
        QTRY_COMPARE(cw.decoderToneLock(), 0);
        QCOMPARE(cw.heldDecoderTone(), 0);
        QCOMPARE(cw.autoDecoderTone(), 0);
    }

    void wideWindowFitsOperatingControlsAndMacrosOnOneRowEach()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath("cw.ini"), QSettings::IniFormat);
        CwController cw;
        cw.deferStart(&settings);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("cwModule", &cw);
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(CW_WINDOW_QML)));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(object.get());
        QVERIFY(window);
        window->resize(1920, 1080);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *grid = window->findChild<QQuickItem *>("cwMacroGrid");
        auto *entry = window->findChild<QQuickItem *>("cwFreeText");
        QVERIFY(grid && entry);
        QTRY_VERIFY(grid->height() <= 24 && entry->height() >= 42);
        const auto macros = cw.macros();
        QCOMPARE(macros.size(), 12);
        for (int i = 0; i < macros.size(); ++i)
            QCOMPARE(macros.at(i).toMap().value("shortcut").toString(), QStringLiteral("F%1").arg(i + 1));
        int keys = 0;
        for (auto *key : grid->childItems()) {
            if (!key->objectName().startsWith("cwMacroKey")) continue;
            QVERIFY(key->width() > 0 && key->width() <= 174);
            QCOMPARE(key->y(), 0.0);
            ++keys;
        }
        QCOMPARE(keys, 12);

        auto *centre = window->findChild<QQuickItem *>("cwAutoCenter");
        QVERIFY(centre);
        const auto centreLine = centre->mapToScene(centre->boundingRect().center()).y();
        qreal right = 0;
        for (const char *name : {"cwCenterTarget", "cwReceiveSideband", "cwDecoderTone", "cwHoldDecoderTone",
                                 "cwDecoderSpeed", "cwKeySpeed", "cwMultiSignal",
                                 "cwVfoFrequency", "cwAutoCenter"}) {
            auto *control = window->findChild<QQuickItem *>(QString::fromLatin1(name));
            QVERIFY2(control && control->isVisible(), name);
            const auto bounds = control->mapRectToScene(control->boundingRect());
            QVERIFY2(bounds.left() >= right && bounds.right() <= window->width(), name);
            QVERIFY2(bounds.top() <= centreLine && bounds.bottom() >= centreLine, name);
            right = bounds.right();
        }
        QVERIFY(window->findChild<QQuickItem *>("cwVfoFrequency")->width() <= 180);
    }

    void ic7100FreeTextUsesNativeKeyerAndKeepsOriginalTranscript()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath("cw.ini"), QSettings::IniFormat);
        QStringList frames;
        CwController cw;
        CwController::Hooks hooks;
        hooks.rigKeyerAvailable = [] { return true; };
        hooks.rigMorseTextLimit = [] { return icomTextLimit; };
        hooks.usesIcomMorseJoins = [] { return true; };
        hooks.rigCwRequiresExplicitPtt = [] { return false; };
        hooks.sendRigMorseAsync = [&](const QString& text, int, auto done) {
            frames.append(icomMorsePayload(text));
            done(QString());
            return true;
        };
        cw.setHooks(hooks);
        cw.start(&settings);
        cw.setWpm(60);
        QCOMPARE(cw.txBackend(), QStringLiteral("audio"));
        QCOMPARE(cw.effectiveBackend(), QStringLiteral("rigkey"));
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("cwModule", &cw);
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(CW_WINDOW_QML)));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(object.get());
        QVERIFY(window);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *field = window->findChild<QQuickItem *>("cwFreeText");
        QVERIFY(field);
        field->forceActiveFocus();
        // The IC-7100 text path cannot drive an immediate contact. Swallow
        // the reserved chord without typing a space, sending HH or keying.
        auto* manual = window->findChild<QQuickItem*>("cwStraightKey");
        QVERIFY(manual && !manual->property("live").toBool());
#ifdef Q_OS_MACOS
        QTest::keyClick(window, Qt::Key_Space, Qt::MetaModifier);
#else
        QTest::keyClick(window, Qt::Key_Space, Qt::ControlModifier);
#endif
        QVERIFY(frames.isEmpty() && cw.txText().isEmpty() && !cw.sending());
        QVERIFY(field->property("text").toString().isEmpty());
        const QString text = QStringLiteral("&$!_;");
        for (QChar c : text)
            QTest::keyClick(window, c.toLatin1());
        QCOMPARE(field->property("text").toString(), text);
        QTest::keyClick(window, Qt::Key_Return);
        QVERIFY(cw.sending());
        QTRY_VERIFY_WITH_TIMEOUT(!cw.sending(), 5000);
        QCOMPARE(frames, QStringList({"^AS", "^SX", "^KW", "^UK", "^KR"}));
        QVERIFY(cw.txText().endsWith(text));
    }

    void weatherButtonAndShortcutSendOnlyOneCompleteReport()
    {
        QStringList sent;
        CwController cw;
        CwController::Hooks hooks;
        hooks.sendAudio = [&](const QString& text, int) { sent << text; return true; };
        cw.setHooks(hooks);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("cwModule", &cw);
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(CW_WINDOW_QML)));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(object.get());
        QVERIFY(window);
        window->resize(920, 700);
        window->show();
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        auto *wx = window->findChild<QQuickItem *>("cwWeatherField");
        auto *temp = window->findChild<QQuickItem *>("cwTemperatureField");
        auto *button = window->findChild<QQuickItem *>("cwSendWeatherButton");
        auto *typing = window->findChild<QQuickItem *>("cwTxWhileTyping");
        QVERIFY(wx && temp && button && typing);
        QTRY_VERIFY(button->isVisible() && button->width() > 0);
#ifdef Q_OS_MACOS
        constexpr auto control = Qt::MetaModifier;
#else
        constexpr auto control = Qt::ControlModifier;
#endif
        const auto shortcut = [&] { QTest::keyClick(window, Qt::Key_W, control); };
        wx->setProperty("text", "sunny");
        temp->forceActiveFocus();
        shortcut();
        QVERIFY(!button->property("live").toBool() && sent.isEmpty());
        temp->setProperty("text", "17.4 deg c");
        QTRY_VERIFY(button->property("live").toBool());
        shortcut();
        const QString report = QStringLiteral("WX SUNNY SUNNY TEMP 17.4 DEG C 17.4 DEG C");
        QCOMPARE(sent, QStringList{report});
        QCOMPARE(temp->property("text").toString(), QStringLiteral("17.4 deg c"));
        QVERIFY(window->isVisible() && !button->property("live").toBool());
        shortcut();
        QCOMPARE(sent.size(), 1);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(button->property("live").toBool());

        temp->setProperty("text", "40 DEG F");
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          button->mapToScene(button->boundingRect().center()).toPoint());
        QCOMPARE(sent.size(), 2);
        QCOMPARE(sent.last(), QStringLiteral("WX SUNNY SUNNY TEMP 40 DEG F 40 DEG F"));
        cw.stop();
        typing->forceActiveFocus();
        shortcut();
        QCOMPARE(sent.size(), 3);
        QVERIFY(window->isVisible());
        cw.stop();
        for (const char *name : {"cwMacroEditor", "cwSetupPopup"}) {
            auto *popup = window->findChild<QObject *>(QString::fromLatin1(name));
            QVERIFY(popup);
            QVERIFY(QMetaObject::invokeMethod(popup, "open"));
            QTRY_VERIFY(popup->property("visible").toBool());
            shortcut();
            QCOMPARE(sent.size(), 3);
            QVERIFY(QMetaObject::invokeMethod(popup, "close"));
            QTRY_VERIFY(!popup->property("visible").toBool());
        }
    }

    void errorSignalButtonAndShortcutKeepTypingInOrder()
    {
        QStringList frames;
        CwController::Hooks::MorseCompletion pending;
        CwController cw;
        CwController::Hooks hooks;
        hooks.rigKeyerAvailable = [] { return true; };
        hooks.usesIcomMorseJoins = [] { return true; };
        hooks.rigMorseTextLimit = [] { return icomTextLimit; };
        hooks.rigCwRequiresExplicitPtt = [] { return false; };
        hooks.sendRigMorseAsync = [&](const QString& text, int, auto done) {
            frames.append(icomMorsePayload(text));
            if (text == "E")
                pending = done;
            else
                done(QString());
            return true;
        };
        cw.setHooks(hooks);
        cw.setWpm(60);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("cwModule", &cw);
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(CW_WINDOW_QML)));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(object.get());
        QVERIFY(window);
        window->resize(640, 640);
        window->show();
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        auto *field = window->findChild<QQuickItem *>("cwFreeText");
        auto *typing = window->findChild<QQuickItem *>("cwTxWhileTyping");
        auto *error = window->findChild<QQuickItem *>("cwErrorSignal");
        auto *clear = window->findChild<QQuickItem *>("cwClearTx");
        auto *viewport = window->findChild<QQuickItem *>("cwControlsViewport");
        QVERIFY(field && typing && error && clear && viewport);
        QTRY_VERIFY(error->isVisible() && error->width() > 0 && clear->x() > 0);
        // The bottom of the compact window is reached by scrolling.
        QVERIFY(viewport->setProperty("contentY", qMax(0.0, viewport->property("contentHeight").toReal() - viewport->height())));
        QTRY_VERIFY(viewport->boundingRect().contains(error->mapRectToItem(viewport, error->boundingRect())));
        verifyTxHeader(window, false);

        cw.setMacro(0, "Report", "579");
        cw.sendMacro(0, {});
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          error->mapToScene(error->boundingRect().center()).toPoint());
        QCOMPARE(frames, QStringList{"579"});
        QTRY_VERIFY_WITH_TIMEOUT(frames.size() == 2 && !cw.sending(), 4000);
        QCOMPARE(frames.last(), QStringLiteral("^HH"));
        QVERIFY(cw.txText().endsWith("<HH>"));

#ifdef Q_OS_MACOS
        constexpr auto control = Qt::MetaModifier;
#else
        constexpr auto control = Qt::ControlModifier;
#endif
        window->setProperty("transmitWhileTyping", true);
        field->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_A);
        QTest::keyClick(window, Qt::Key_B);
        QTest::keyClick(window, Qt::Key_H, control);
        QTest::keyClick(window, Qt::Key_C);
        QTRY_VERIFY_WITH_TIMEOUT(frames.size() >= 6 && !cw.sending(), 5000);
        QCOMPARE(frames, QStringList({"579", "^HH", "A", "B", "^HH", "C"}));
        QCOMPARE(field->property("text").toString().toUpper(), QStringLiteral("ABC"));

        QTest::keyClick(window, Qt::Key_D);
        QTest::keyClick(window, Qt::Key_H, control);
        QVERIFY(window->property("queuedErrorAt").toInt() >= 0);
        QTest::keyClick(window, Qt::Key_Escape);
        QCoreApplication::processEvents();
        QCOMPARE(window->property("queuedErrorAt").toInt(), -1);
        QCOMPARE(frames.last(), QStringLiteral("D"));
        QVERIFY(!cw.sending());

        // A CAT failure is not permission to transmit the queued correction.
        QTest::keyClick(window, Qt::Key_E);
        QVERIFY(bool(pending));
        QTest::keyClick(window, Qt::Key_H, control);
        QVERIFY(window->property("queuedErrorAt").toInt() >= 0);
        pending(QStringLiteral("CAT timeout"));
        QCoreApplication::processEvents();
        QCOMPARE(window->property("queuedErrorAt").toInt(), -1);
        QCOMPARE(frames.last(), QStringLiteral("E"));
        QVERIFY(!cw.sending());

        // The window shortcut also works outside text fields with typing off.
        window->setProperty("transmitWhileTyping", false);
        typing->forceActiveFocus();
        const int before = frames.size();
        QTest::keyClick(window, Qt::Key_H, control);
        QTRY_COMPARE(frames.size(), before + 1);
        QCOMPARE(frames.last(), QStringLiteral("^HH"));
        cw.stop();
    }

    void showProgressFollowsTextWithoutEditingIt()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath("cw.ini"), QSettings::IniFormat);
        CwController cw;
        CwController::Hooks hooks;
        hooks.sendAudio = [](const QString&, int) { return true; };
        cw.setHooks(hooks);
        cw.start(&settings);
        cw.setWpm(40);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("cwModule", &cw);
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(CW_WINDOW_QML)));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(object.get());
        QVERIFY(window);
        window->resize(1280, 900);
        window->show();
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        auto *box = window->findChild<QQuickItem *>("cwTxTranscriptBox");
        auto *tx = window->findChild<QQuickItem *>("cwTxTranscriptText");
        auto *progress = window->findChild<QQuickItem *>("cwShowProgress");
        auto *mark = window->findChild<QQuickItem *>("cwTxProgressMark");
        auto *typing = window->findChild<QQuickItem *>("cwTxWhileTyping");
        auto *clear = window->findChild<QQuickItem *>("cwClearTx");
        QVERIFY(box && tx && progress && mark && typing && clear);
        QTRY_VERIFY(progress->isEnabled() && progress->width() > 0);
        verifyTxHeader(window, false);
        const auto click = [window](QQuickItem *item) {
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              item->mapToScene(item->boundingRect().center()).toPoint());
        };
        QVERIFY(cw.showProgress() && progress->property("checked").toBool());
        QVERIFY(!mark->isVisible());
        click(progress);
        QTRY_VERIFY(!cw.showProgress() && !progress->property("checked").toBool());
        settings.sync();
        {
            CwController restored;
            restored.start(&settings);
            QVERIFY(!restored.showProgress());
        }

        // Force soft wrapping and a transcript taller than its scroll area.
        window->setProperty("trafficSplitRatio", 1.0);
        QTRY_COMPARE(box->width(), 180.0);
        // GridLayout rearranges the controls on its next polish pass.
        QTRY_VERIFY(progress->x() + progress->width() <= box->width());
        verifyTxHeader(window, true);
        cw.sendText(QString(900, QLatin1Char('T')), {});
        QTRY_VERIFY(cw.sending() && tx->height() > box->height());
        QVERIFY(!mark->isVisible());
        const QString transcript = cw.txText();
        click(progress);
        QTRY_VERIFY(cw.showProgress() && mark->isVisible() && mark->width() > 1);
        QTRY_VERIFY(box->boundingRect().contains(mark->mapRectToItem(box, mark->boundingRect())));
        const auto firstIndex = cw.txProgressIndex();
        QVERIFY(firstIndex >= 0);
        const auto firstPosition = mark->position();
        QVERIFY(QMetaObject::invokeMethod(tx, "select", Q_ARG(int, 1), Q_ARG(int, 3)));
        QTRY_VERIFY_WITH_TIMEOUT(cw.txProgressIndex() > firstIndex && mark->position() != firstPosition, 2000);
        QCOMPARE(tx->property("selectedText").toString(), transcript.mid(1, 2));
        QCOMPARE(tx->property("text").toString(), transcript);

        click(typing);
        QTRY_VERIFY(!progress->isEnabled() && !mark->isVisible());
        click(progress);
        QVERIFY(cw.showProgress() && progress->property("checked").toBool());
        click(typing);
        QTRY_VERIFY(progress->isEnabled() && mark->isVisible());
        cw.stop();
        QTRY_VERIFY(!mark->isVisible());
        QCOMPARE(cw.txText(), transcript);
        cw.sendText("TTTTTT", {});
        QTRY_VERIFY(mark->isVisible());
        click(clear);
        QTRY_VERIFY(!mark->isVisible() && cw.txText().isEmpty());
        cw.stop();
    }

    void straightKeyKeepsTypingAndTranscriptUntouched()
    {
        QVector<bool> edges;
        QStringList sent;
        CwController cw;
        CwController::Hooks hooks;
        hooks.straightKeySupported = [] { return true; };
        hooks.straightKey = [&](bool down) { edges.append(down); return true; };
        hooks.sendAudio = [&](const QString& text, int) { sent << text; return true; };
        cw.setHooks(hooks);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("cwModule", &cw);
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(CW_WINDOW_QML)));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(object.get());
        QVERIFY(window);
        window->show();
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        auto *field = window->findChild<QQuickItem *>("cwFreeText");
        auto *typing = window->findChild<QQuickItem *>("cwTxWhileTyping");
        auto *button = window->findChild<QQuickItem *>("cwStraightKey");
        auto *error = window->findChild<QQuickItem *>("cwErrorSignal");
        QVERIFY(field && typing && button && error);
        QTRY_VERIFY(button->property("live").toBool());
        window->setProperty("transmitWhileTyping", true);
        field->setProperty("text", "CQ");
        field->forceActiveFocus();
        QSignalSpy transcript(&cw, &CwController::txTranscriptChanged);
#ifdef Q_OS_MACOS
        constexpr auto control = Qt::MetaModifier;
        constexpr auto controlKey = Qt::Key_Meta;
#else
        constexpr auto control = Qt::ControlModifier;
        constexpr auto controlKey = Qt::Key_Control;
#endif
        const auto press = [&] { QTest::keyPress(window, Qt::Key_Space, control); };
        const auto release = [&] { QTest::keyRelease(window, Qt::Key_Space, control); };
        press();
        QCOMPARE(edges, QVector<bool>{true});
        QVERIFY(cw.straightKeyDown() && cw.sending());
        QVERIFY(button->property("armed").toBool() && button->property("danger").toBool());
        QVERIFY(!error->property("live").toBool());
        for (auto type : {QEvent::KeyRelease, QEvent::KeyPress}) {
            QKeyEvent repeat(type, Qt::Key_Space, control, QStringLiteral(" "), true);
            QCoreApplication::sendEvent(window, &repeat);
        }
        QCOMPARE(edges, QVector<bool>{true});
        release();
        QCOMPARE(edges, (QVector<bool>{true, false}));
        QVERIFY(!cw.straightKeyDown() && !cw.sending());
        QVERIFY(!button->property("armed").toBool());
        QCOMPARE(field->property("text").toString(), QStringLiteral("CQ"));

        // A non-editor can also own focus. Releasing Control first must
        // unkey immediately, before the Space release arrives.
        typing->forceActiveFocus();
        press();
        QVERIFY(cw.straightKeyDown());
        QTest::keyRelease(window, controlKey);
        QVERIFY(!cw.straightKeyDown());
        QTest::keyRelease(window, Qt::Key_Space);
        QCOMPARE(edges.size(), 4);
        press();
        QVERIFY(cw.straightKeyDown());
        QTest::keyClick(window, Qt::Key_Escape, control);
        QVERIFY(!cw.straightKeyDown());
        release();
        QCOMPARE(edges.size(), 6);

        // A blocked press must never turn into a delayed transmission.
        window->setProperty("queuedTypedText", "K");
        press();
        window->setProperty("queuedTypedText", "");
        release();
        for (const char *name : {"cwMacroEditor", "cwSetupPopup"}) {
            auto *popup = window->findChild<QObject *>(QString::fromLatin1(name));
            QVERIFY(popup);
            QVERIFY(QMetaObject::invokeMethod(popup, "open"));
            QTRY_VERIFY(popup->property("visible").toBool());
            press();
            release();
            QVERIFY(QMetaObject::invokeMethod(popup, "close"));
            QTRY_VERIFY(!popup->property("visible").toBool());
        }
        QCOMPARE(edges.size(), 6);
        press();
        QVERIFY(cw.straightKeyDown());
        QEvent deactivate(QEvent::WindowDeactivate);
        QCoreApplication::sendEvent(window, &deactivate);
        QVERIFY(!cw.straightKeyDown());
        release();
        QCOMPARE(edges.size(), 8);
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        press();
        QVERIFY(cw.straightKeyDown());
        window->hide();
        QTRY_VERIFY(!cw.straightKeyDown());
        QCOMPARE(edges.size(), 10);
        QVERIFY(window->property("queuedTypedText").toString().isEmpty());
        QCOMPARE(window->property("queuedErrorAt").toInt(), -1);
        QVERIFY(sent.isEmpty() && cw.txText().isEmpty() && transcript.isEmpty());
    }

    void straightKeyMouseReleaseAndDragOutside()
    {
        QVector<bool> edges;
        CwController cw;
        CwController::Hooks hooks;
        hooks.straightKeySupported = [] { return true; };
        hooks.straightKey = [&](bool down) { edges.append(down); return true; };
        hooks.sendAudio = [](const QString&, int) { return true; };
        cw.setHooks(hooks);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("cwModule", &cw);
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(CW_WINDOW_QML)));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(object.get());
        QVERIFY(window);
        window->resize(640, 640);
        window->setProperty("trafficSplitRatio", 1.0);
        window->show();
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        auto *button = window->findChild<QQuickItem *>("cwStraightKey");
        auto *error = window->findChild<QQuickItem *>("cwErrorSignal");
        auto *clear = window->findChild<QQuickItem *>("cwClearTx");
        auto *box = window->findChild<QQuickItem *>("cwTxTranscriptBox");
        auto *viewport = window->findChild<QQuickItem *>("cwControlsViewport");
        QVERIFY(button && error && clear && box && viewport);
        QTRY_VERIFY(button->property("live").toBool() && button->width() > 0);
        QTRY_COMPARE(box->width(), 180.0);
        QVERIFY(viewport->setProperty("contentY", qMax(0.0, viewport->property("contentHeight").toReal() - viewport->height())));
        QTRY_VERIFY(viewport->boundingRect().contains(button->mapRectToItem(viewport, button->boundingRect())));
        QCOMPARE(button->property("label").toString(), QStringLiteral("Straight Key"));
        verifyTxHeader(window, true);
        const auto point = button->mapToScene(button->boundingRect().center()).toPoint();
        QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier, point);
        QVERIFY(edges.isEmpty());
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, point);
        QVERIFY(cw.straightKeyDown());
        // A competing keyboard press/release must not unkey the mouse.
#ifdef Q_OS_MACOS
        QTest::keyClick(window, Qt::Key_Space, Qt::MetaModifier);
#else
        QTest::keyClick(window, Qt::Key_Space, Qt::ControlModifier);
#endif
        QCOMPARE(edges, QVector<bool>{true});
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, point);
        QCOMPARE(edges, (QVector<bool>{true, false}));
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, point);
        QVERIFY(cw.straightKeyDown());
        QTest::mouseMove(window, point - QPoint(0, 40), 20);
        QTRY_VERIFY(!cw.straightKeyDown());
        QTest::mouseMove(window, point, 20);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, point);
        QCOMPARE(edges, (QVector<bool>{true, false, true, false}));
        QVERIFY(cw.txText().isEmpty());
    }

    void stopButtonAlwaysRequestsEmergencyRelease()
    {
        CwController cw;
        int stops = 0;
        QVector<bool> ptt;
        CwController::Hooks hooks;
        hooks.stopRigMorse = [&] { ++stops; };
        hooks.rigPtt = [&](bool on) { ptt.append(on); };
        cw.setHooks(hooks);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("cwModule", &cw);
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(CW_WINDOW_QML)));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto* stop = object->findChild<QObject*>(QStringLiteral("cwStopButton"));
        QVERIFY(stop);
        // Btn's MouseArea emits this same signal on a real left click. Calling
        // it directly keeps the test deterministic on the off-screen QPA
        // backend while still exercising the QML onClicked wiring.
        QVERIFY(QMetaObject::invokeMethod(stop, "clicked", Qt::DirectConnection));

        QCOMPARE(stops, 1);
        QCOMPARE(ptt, (QVector<bool>{false}));
    }

    void typingPreservesEveryLetterAndWordBoundary()
    {
        CwController cw;
        QStringList sent;
        CwController::Hooks hooks;
        hooks.rigKeyerAvailable = [] { return true; };
        hooks.sendRigMorse = [&](const QString& text, int) { sent.append(text); return true; };
        cw.setHooks(hooks);
        cw.setWpm(60);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("cwModule", &cw);
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(CW_WINDOW_QML)));
        std::unique_ptr<QObject> window(component.create());
        QVERIFY2(window, qPrintable(component.errorString()));
        window->setProperty("transmitWhileTyping", true);
        QVERIFY(QMetaObject::invokeMethod(window.get(), "queueTypedInput", Q_ARG(QVariant, QVariant("C"))));
        QCOMPARE(sent, (QStringList{"C"}));
        for (const QString& value : {QString("CQ"), QString("CQ "), QString("CQ D"), QString("CQ DE"), QString("CQ DE2")})
            QVERIFY(QMetaObject::invokeMethod(window.get(), "queueTypedInput", Q_ARG(QVariant, QVariant(value))));
        QTRY_VERIFY_WITH_TIMEOUT(!cw.sending() && window->property("queuedTypedText").toString().isEmpty(), 5000);
        QCOMPARE(sent.join(QString()), QStringLiteral("CQ DE2"));
    }

    void stopClearsThePendingKeyboardQueue()
    {
        CwController cw;
        QStringList sent;
        CwController::Hooks hooks;
        hooks.rigKeyerAvailable = [] { return true; };
        hooks.sendRigMorse = [&](const QString& text, int) { sent.append(text); return true; };
        cw.setHooks(hooks);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("cwModule", &cw);
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(CW_WINDOW_QML)));
        std::unique_ptr<QObject> window(component.create());
        QVERIFY2(window, qPrintable(component.errorString()));
        window->setProperty("transmitWhileTyping", true);
        QVERIFY(QMetaObject::invokeMethod(window.get(), "queueTypedInput", Q_ARG(QVariant, QVariant("C"))));
        QVERIFY(QMetaObject::invokeMethod(window.get(), "queueTypedInput", Q_ARG(QVariant, QVariant("CQ"))));
        QCOMPARE(window->property("queuedTypedText").toString(), QStringLiteral("Q"));
        QVERIFY(QMetaObject::invokeMethod(window.get(), "stopSending"));
        QTest::qWait(300);
        QVERIFY(!cw.sending());
        QVERIFY(window->property("queuedTypedText").toString().isEmpty());
        QCOMPARE(sent, (QStringList{"C"}));
    }

    void rejectedInputIsRetainedWithoutAnAutomaticRetryLoop()
    {
        CwController cw;
        bool accept = false;
        int attempts = 0;
        QStringList sent;
        CwController::Hooks hooks;
        hooks.rigKeyerAvailable = [] { return true; };
        hooks.sendRigMorse = [&](const QString& text, int) {
            ++attempts;
            if (accept) sent.append(text);
            return accept;
        };
        cw.setHooks(hooks);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("cwModule", &cw);
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(CW_WINDOW_QML)));
        std::unique_ptr<QObject> window(component.create());
        QVERIFY2(window, qPrintable(component.errorString()));
        window->setProperty("transmitWhileTyping", true);
        QVERIFY(QMetaObject::invokeMethod(window.get(), "queueTypedInput", Q_ARG(QVariant, QVariant("C"))));
        QTest::qWait(100);
        QCOMPARE(attempts, 1);
        QCOMPARE(window->property("queuedTypedText").toString(), QStringLiteral("C"));
        accept = true;
        QVERIFY(QMetaObject::invokeMethod(window.get(), "queueTypedInput", Q_ARG(QVariant, QVariant("CQ"))));
        QCOMPARE(sent, (QStringList{"CQ"}));
        cw.stop();
    }
};

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_QUICK_BACKEND", "software");
    QGuiApplication app(argc, argv);
    TestCwTypingQml test;
    return QTest::qExec(&test, argc, argv);
}
#include "test_cw_typing_qml.moc"
