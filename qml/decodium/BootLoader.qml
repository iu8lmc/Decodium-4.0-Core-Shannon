/* Decodium 4.0 - Boot Loader
 * Shows a splash window immediately, then loads Main.qml asynchronously.
 * This guarantees the window appears even if component compilation is slow.
 */
import QtQuick
import QtQuick.Controls
import QtQuick.Window
import "components"

GlassApplicationWindow {
    id: bootWindow
    font.family: Qt.platform.os === "windows" ? "Segoe UI" : (Qt.platform.os === "osx" ? "Helvetica Neue" : "")
    visible: true
    visibility: Window.Windowed
    flags: Qt.SplashScreen | Qt.WindowStaysOnTopHint
    width: 1200
    height: 700
    minimumWidth: 800
    minimumHeight: 500
    x: centeredBootX()
    y: centeredBootY()
    title: qsTr("Decodium 4.0 — Loading...")
    // The splash is a real top-level Decodium window too.  Keep it on the
    // same Liquid Glass path so users never see an opaque intermediate window
    // during startup.
    color: bootWindow.transparentCorners
           ? "transparent"
           : (bootWindow.glassTheme ? bootWindow.surfaceColor : "#1a1a2e")
    property int mainLoadElapsedSeconds: 0
    property double mainLoadStartedMs: 0
    property double bootStartedMs: Date.now()
    property bool startupTimedOut: false
    property var mainComponent: null
    property var mainWindowObject: null
    property int mainLoadStatus: Component.Null

    function bootElapsedMs() {
        return Math.round(Date.now() - bootStartedMs)
    }

    function safeNumber(value, fallback) {
        var numeric = Number(value)
        return isFinite(numeric) ? numeric : fallback
    }

    function primaryBootScreenGeometry() {
        var g = null
        try {
            if (bridge && typeof bridge.primaryScreenAvailableGeometry === "function")
                g = bridge.primaryScreenAvailableGeometry()
        } catch (e) {
            console.log("BootLoader: primary screen geometry unavailable: " + e)
        }

        var gx = safeNumber(g ? g.x : 0, 0)
        var gy = safeNumber(g ? g.y : 0, 0)
        var gw = safeNumber(g ? g.width : 0, 0)
        var gh = safeNumber(g ? g.height : 0, 0)
        if (gw > 0 && gh > 0)
            return { x: gx, y: gy, width: gw, height: gh }

        return {
            x: safeNumber(Screen.virtualX, 0),
            y: safeNumber(Screen.virtualY, 0),
            width: safeNumber(Screen.desktopAvailableWidth,
                              safeNumber(Screen.width, width)),
            height: safeNumber(Screen.desktopAvailableHeight,
                               safeNumber(Screen.height, height))
        }
    }

    function centeredBootX() {
        var g = primaryBootScreenGeometry()
        return Math.round(g.x + Math.max(0, (g.width - width) / 2))
    }

    function centeredBootY() {
        var g = primaryBootScreenGeometry()
        return Math.round(g.y + Math.max(0, (g.height - height) / 2))
    }

    function centerOnPrimaryBootScreen() {
        x = centeredBootX()
        y = centeredBootY()
        console.log("BootLoader: centered on primary screen at "
                    + x + "," + y + " size " + width + "x" + height)
    }

    function updateMainComponentStatus() {
        if (!mainComponent)
            return

        mainLoadStatus = mainComponent.status
        var elapsedMs = mainLoadStartedMs > 0
                ? Math.round(Date.now() - mainLoadStartedMs)
                : -1

        if (mainLoadStatus === Component.Ready) {
            componentStatusPoller.stop()
            var createStartedMs = Date.now()
            if (!mainWindowObject) {
                // Keep Main hidden until C++ applies the graphics configuration.
                // The engine objectCreated hook only sees this BootLoader window.
                mainWindowObject = mainComponent.createObject(null, { "visible": false })
                if (!mainWindowObject) {
                    mainLoadStatus = Component.Error
                    console.log("BootLoader: Main.qml createObject(null) failed")
                    return
                }
                if (bridge && typeof bridge.configureQuickWindowGraphics === "function") {
                    var graphicsConfigured = bridge.configureQuickWindowGraphics(mainWindowObject)
                    console.log("BootLoader: Main window graphics configured before show="
                                + graphicsConfigured)
                }
                if (mainWindowObject.closing) {
                    // Con il tray la X nasconde la finestra: l'app resta viva.
                    mainWindowObject.closing.connect(function() {
                        if (!mainWindowObject.closesToTray)
                            Qt.quit()
                    })
                }
                if (mainWindowObject.showRestoredWindowState)
                    mainWindowObject.showRestoredWindowState()
                else if (mainWindowObject.show)
                    mainWindowObject.show()
                if (mainWindowObject.raise)
                    mainWindowObject.raise()
                if (mainWindowObject.requestActivate)
                    mainWindowObject.requestActivate()
            }
            console.log("BootLoader: Main.qml created as top-level window in "
                        + elapsedMs + " ms (component load); object creation and window setup "
                        + Math.round(Date.now() - createStartedMs) + " ms")
            // Keep this hidden root object alive so the top-level main window
            // is not garbage-collected. The splash type has no taskbar button.
            bootWindow.visible = false
            Qt.callLater(function() {
                if (!bootWindow.visible && typeof bootWindow.releaseResources === "function")
                    bootWindow.releaseResources()
            })
        } else if (mainLoadStatus === Component.Error) {
            componentStatusPoller.stop()
            console.log("BootLoader: Main.qml load error: "
                        + (mainComponent ? mainComponent.errorString() : "unknown"))
        }
    }

    Component.onCompleted: {
        centerOnPrimaryBootScreen()
        console.log("BootLoader: window visible at +" + bootElapsedMs()
                    + " ms, starting async load of Main.qml")
        show()
        raise()
        requestActivate()
    }

    // Splash content while loading
    Column {
        id: splashContent
        anchors.centerIn: parent
        spacing: 20
        visible: bootWindow.mainLoadStatus !== Component.Ready || !bootWindow.mainWindowObject

        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("DECODIUM 4.0")
            color: "#ff7814"
            font.pixelSize: 42
            font.bold: true
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Core Gallager")
            color: "#aaaacc"
            font.pixelSize: 18
        }
        BusyIndicator {
            anchors.horizontalCenter: parent.horizontalCenter
            running: bootWindow.mainLoadStatus === Component.Loading && !bootWindow.startupTimedOut
            // 1.0.184 — RIMOSSO Material.accent (non esiste come attached
            // property sotto FluentWinUI3/Universal/Basic) — causava
            // "Non-existent attached object" → rootObjects empty → CRASH al
            // boot quando l'utente sceglieva uno stile non-Material in 1.0.183.
            // Per colorare accent in modo style-agnostic usare contentItem custom.
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: {
                if (bootWindow.startupTimedOut)
                    return "Startup is taking too long. Safe graphics will be used on the next launch."
                switch (bootWindow.mainLoadStatus) {
                case Component.Loading: return "Loading UI components..."
                case Component.Error:   return "Error loading UI."
                default:             return ""
                }
            }
            color: bootWindow.startupTimedOut || bootWindow.mainLoadStatus === Component.Error ? "#ff8844" : "#888899"
            font.pixelSize: 13
        }

        // Error details
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: bootWindow.mainLoadStatus === Component.Error || bootWindow.startupTimedOut
            text: bootWindow.startupTimedOut
                  ? "Decodium will close now. Open it again to retry with the software renderer."
                  : (bootWindow.mainComponent ? bootWindow.mainComponent.errorString() : "Try reinstalling Decodium or report this bug.")
            color: "#ff8844"
            font.pixelSize: 12
        }
    }

    Timer {
        id: componentStatusPoller
        interval: 50
        repeat: true
        onTriggered: bootWindow.updateMainComponentStatus()
    }

    Timer {
        id: mainLoadWatchdog
        interval: 10000
        repeat: true
        running: bootWindow.mainLoadStatus === Component.Loading && !bootWindow.startupTimedOut
        onTriggered: {
            bootWindow.mainLoadElapsedSeconds += 10
            console.log("BootLoader watchdog: Main.qml still loading after "
                        + bootWindow.mainLoadElapsedSeconds + " s")
            if (bootWindow.mainLoadElapsedSeconds >= 90) {
                bootWindow.startupTimedOut = true
                console.log("BootLoader watchdog: enabling safe graphics for next launch")
                bridge.requestSafeGraphicsNextLaunch("BootLoader Main.qml load exceeded "
                                                     + bootWindow.mainLoadElapsedSeconds
                                                     + " seconds")
                componentStatusPoller.stop()
                bootWindow.mainComponent = null
                bootWindow.mainLoadStatus = Component.Error
                delayedQuitTimer.restart()
            }
        }
    }

    Timer {
        id: delayedQuitTimer
        interval: 3500
        repeat: false
        onTriggered: Qt.quit()
    }

    Timer {
        interval: 100  // let the boot window paint first
        running: true
        repeat: false
        onTriggered: {
            console.log("BootLoader: starting Main.qml load at +" + bootWindow.bootElapsedMs() + " ms")
            try {
                if (bridge)
                    bridge.notifyMainQmlLoadStarted()
            } catch (e) {
                console.log("BootLoader: notifyMainQmlLoadStarted failed: " + e)
            }
            bootWindow.mainLoadElapsedSeconds = 0
            bootWindow.mainLoadStartedMs = Date.now()
            bootWindow.mainComponent = Qt.createComponent("Main.qml", Component.Asynchronous)
            bootWindow.updateMainComponentStatus()
            if (bootWindow.mainLoadStatus === Component.Loading)
                componentStatusPoller.start()
        }
    }
}
