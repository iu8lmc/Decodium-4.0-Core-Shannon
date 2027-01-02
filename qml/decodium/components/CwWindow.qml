/* CwWindow - il modulo CW di Decodium: decodificatore, macro e manipolatore.
 *
 * Viene da DecoDXLog. Il testo parte come audio (sidetone) dal percorso di
 * trasmissione di Decodium, e per questo funziona anche con una radio remota
 * (DecoPort, Decolink); in alternativa da un manipolatore su una porta seriale
 * (DTR/RTS) o da un K1EL WinKeyer. Il decodificatore ascolta l'audio della
 * radio, locale o remota.
 * By IU8LMC
 */
import QtQuick.Templates as DecoTemplates
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Window

GlassWindow {
    id: win

    property bool integratedLayout: false
    signal workspaceLayoutRequested(bool integrated)
    signal workspaceModeRequested(string mode)

    // Window.close() only hides a QQuickWindow. Ask Main.qml to unload the
    // owning Loader as well, otherwise this large scene and its fast decoder
    // bindings remain alive in the background until process shutdown.
    signal releaseRequested()

    readonly property var eng: (typeof appEngine !== 'undefined' ? appEngine : null)
    readonly property var cw: (typeof cwModule !== 'undefined' ? cwModule : null)
    readonly property var multiCw: (typeof multiCwModule !== 'undefined' ? multiCwModule : null)
    // Aprire la finestra e' la sola cosa che avvia il modulo CW.
    Component.onCompleted: {
        restoreTrafficSplitRatio()
        if (cw) {
            cw.ensureStarted()
            cw.refreshTransmitState()
            if (typeof cw.setStraightKeyWindow === "function")
                cw.setStraightKeyWindow(win)
        }
    }
    readonly property var tm: eng ? eng.themeManager : null
    readonly property bool liquidGlassEnabled: !!(tm && tm.isGlassTheme
                                                    && tm.glassTransparencySupported)
    readonly property color cBg:     tm ? tm.bgDeep        : "#0a0f14"
    // CW is a dense operational window: on a transparent top-level surface,
    // the usual 58% panel alpha makes the controls and copied CW text hard to
    // read.  Keep the glass frame, but give its working surface enough
    // contrast to remain usable over a bright desktop or waterfall.
    readonly property color cContentSurface: liquidGlassEnabled
                                             ? Qt.rgba(cBg.r, cBg.g, cBg.b, 0.96)
                                             : cBg
    readonly property color cPanel:  liquidGlassEnabled
                                      ? Qt.rgba(tm.panelColor.r, tm.panelColor.g, tm.panelColor.b, 0.94)
                                      : (tm ? tm.panelColor : "#111a22")
    readonly property color cInputSurface: liquidGlassEnabled
                                           ? Qt.rgba(cBg.r, cBg.g, cBg.b, 0.98)
                                           : Qt.darker(cPanel, 1.12)
    readonly property color cReadSurface: liquidGlassEnabled
                                          ? Qt.rgba(cBg.r, cBg.g, cBg.b, 0.985)
                                          : Qt.darker(cPanel, 1.20)
    readonly property color cBorder: tm ? tm.borderColor   : "#22303c"
    readonly property color cText:   tm ? tm.textPrimary   : "#dbe4ea"
    readonly property color cDim:    tm ? tm.textSecondary : "#7d8b96"
    readonly property color cAccent: tm ? tm.accentColor   : "#19d0ff"
    readonly property color cOk:     tm ? tm.successColor  : "#25d366"
    readonly property color cWarn:   tm ? tm.warningColor  : "#ffb84a"
    readonly property color cBad:    "#ff5c5c"
    readonly property string mono:   (typeof decodiumMonoFontFamily !== 'undefined') ? decodiumMonoFontFamily : "monospace"
    property bool transmitWhileTyping: false
    property string queuedTypedText: ""
    // Keep the correction between earlier and later keystrokes, even when
    // a macro is still being keyed. A negative offset means no pending HH.
    property int queuedErrorAt: -1
    property bool flushingTypedInput: false
    property int lastTypedPosition: 0
    property string lastTypedText: ""
    // The receive and transmit transcripts have deliberately independent
    // widths.  The saved value is a ratio, so the chosen split follows the
    // window when it is resized or restored on a different display.
    property real trafficSplitRatio: 0.5
    readonly property real trafficMinimumPaneWidth: 180
    readonly property int trafficDividerWidth: 14

    readonly property bool canSend: !!(cw && cw.canSend)
    readonly property bool toneHeld: !!cw && cw.heldDecoderTone > 0
    readonly property bool cwKeysActive: !!cw && win.active && !macroEditor.visible && !setup.visible
    readonly property bool straightKeyAvailable: !!(cw && cw.straightKeyAvailable)
    readonly property bool straightKeyDown: !!(cw && cw.straightKeyDown)
    readonly property string straightKeyRequirement: qsTr("Straight Key requires a serial DTR/RTS keyer or a WinKeyer.")
    readonly property bool straightKeyReady: cwKeysActive && visible && straightKeyAvailable
                                              && !cw.sending && !straightKeyDown && !(eng && eng.transmitting)
                                              && !flushingTypedInput && queuedErrorAt < 0 && queuedTypedText.length === 0
    // Only the input that started this press may release it. A second
    // input while busy is ignored, never queued for later transmission.
    property string straightKeySource: ""
    function pressStraightKey(source) {
        if (!cwKeysActive || !visible || straightKeySource !== "") return
        if (!straightKeyAvailable) {
            win.say(straightKeyRequirement, "warning")
            return
        }
        if (!straightKeyReady) return
        straightKeySource = source
        if (!cw.beginStraightKey()) straightKeySource = ""
    }
    function releaseStraightKey(source) {
        if (!straightKeySource || (source && source !== straightKeySource)) return
        straightKeySource = ""
        if (cw) cw.endStraightKey()
    }
    onStraightKeyDownChanged: if (!straightKeyDown) straightKeySource = ""
    onStraightKeyAvailableChanged: if (!straightKeyAvailable) releaseStraightKey()
    onCwKeysActiveChanged: if (!cwKeysActive) releaseStraightKey()
    readonly property bool weatherComplete: wxField.text.trim().length > 0 && tempField.text.trim().length > 0
    readonly property bool weatherReady: canSend && !cw.sending && queuedErrorAt < 0
                                         && queuedTypedText.trim().length === 0 && weatherComplete
    function requestWeather() {
        if (weatherReady) cw.sendWeather(ctx())
        else if (!weatherComplete) say(qsTr("Enter both WX and Temp before sending."), "warning")
    }
    function cwActionKey(event) {
        return cwKeysActive && typeof cw.isCwActionKey === "function"
               && cw.isCwActionKey(event.key, event.modifiers)
    }
    function macroKeyIndex(event) {
        if (!cw || !win.active || !canSend || macroEditor.visible || setup.visible
                || typeof cw.macroForKey !== "function" || event.isAutoRepeat
                || event.key === Qt.Key_Escape)
            return -1
        return cw.macroForKey(event.key, event.modifiers)
    }
    function overrideMacroKey(event) {
        if (event.key === Qt.Key_Escape && event.modifiers === Qt.NoModifier && cw && cw.sending) {
            event.accepted = true
            return
        }
        if (cwActionKey(event) || macroKeyIndex(event) >= 0) event.accepted = true
    }
    function handleMacroKey(event) {
        if (event.key === Qt.Key_Escape && event.modifiers === Qt.NoModifier && cw && cw.sending) {
            event.accepted = true
            stopSending()
            return
        }
        if (cwActionKey(event)) {
            event.accepted = true
            if (event.isAutoRepeat) return
            if (event.key === Qt.Key_W) requestWeather()
            else if (event.key === Qt.Key_H) requestErrorSignal()
            return
        }
        var index = macroKeyIndex(event)
        if (index >= 0) {
            event.accepted = true
            cw.sendMacro(index, win.ctx())
        }
    }
    readonly property bool tuneReady: !!(eng && eng.catConnected && !eng.transmitting && cw && !cw.sending)
    readonly property bool remote: !!(eng && eng.decoPortUseRemote)

    title: qsTr("CW") + (eng && eng.catConnected ? " - " + eng.catRigName : "")
    width: integratedLayout
           ? Math.max(minimumWidth, Math.min(1180, Screen.desktopAvailableWidth - 48)) : 920
    height: integratedLayout
            ? Math.max(minimumHeight, Math.min(920, Screen.desktopAvailableHeight - 48))
            : Math.max(minimumHeight, Math.min(760, Screen.desktopAvailableHeight - 40))
    minimumWidth: integratedLayout
                  ? Math.min(820, Math.max(640, Screen.desktopAvailableWidth - 24)) : 640
    minimumHeight: integratedLayout
                   ? Math.min(660, Math.max(520, Screen.desktopAvailableHeight - 24))
                   : Math.min(620, Math.max(480, Screen.desktopAvailableHeight - 40))
    color: transparentCorners ? "transparent" : glassSurfaceColor

    // Le proprieta' Material si attaccano all'albero di UNA finestra: questa e'
    // una finestra a se', e senza queste righe ogni ComboBox e Slider resta col
    // tema chiaro di serie.
    Material.theme: (tm && tm.isLightTheme) ? Material.Light : Material.Dark
    Material.accent: cAccent
    Material.foreground: cText
    Material.background: cContentSurface

    // Il decodificatore riceve l'audio solo mentre la finestra e' aperta.
    onVisibleChanged: {
        if (eng) eng.cwInAscolto = visible
        if (!visible) releaseStraightKey()
        if (!visible) clearTypingQueue()
        if (!visible && multiCw) multiCw.active = false
    }
    onClosing: function(close) {
        releaseStraightKey()
        if (toneHeld) cw.decoderToneLock = 0
        if (cw && cw.autoDecoderTone > 0) cw.decoderToneLock = 0 // also drop the marker
        if (eng) eng.cwInAscolto = false
        if (multiCw) multiCw.active = false
        // Closing a window during a macro is also an explicit emergency stop.
        // Do not close an idle serial keyer merely because the UI is hidden.
        if (cw && cw.sending) cw.stop()
        releaseRequested()
    }
    Component.onDestruction: {
        releaseStraightKey()
        if (eng) eng.cwInAscolto = false
        if (multiCw) multiCw.active = false
    }

    function clampTrafficSplitRatio(value, availableWidth) {
        var ratio = Number(value)
        if (!isFinite(ratio)) ratio = 0.5
        var usableWidth = Number(availableWidth)
        if (!isFinite(usableWidth) || usableWidth <= 0)
            usableWidth = Math.max(1, width - 24 - trafficDividerWidth)
        // When the minimum window size cannot accommodate two 180 px panes,
        // a centred split remains the only non-overlapping safe choice.
        if (usableWidth <= trafficMinimumPaneWidth * 2)
            return 0.5
        var minimumRatio = trafficMinimumPaneWidth / usableWidth
        return Math.max(minimumRatio, Math.min(1 - minimumRatio, ratio))
    }
    function restoreTrafficSplitRatio() {
        if (!eng || typeof eng.getSetting !== "function") return
        trafficSplitRatio = clampTrafficSplitRatio(
                    eng.getSetting("uiCwTrafficSplitRatio", 0.5),
                    width - 24 - trafficDividerWidth)
    }
    function persistTrafficSplitRatio() {
        if (eng && typeof eng.setSetting === "function")
            eng.setSetting("uiCwTrafficSplitRatio", trafficSplitRatio)
    }
    function setTrafficSplitFromX(x, availableWidth) {
        var usableWidth = Math.max(1, Number(availableWidth))
        trafficSplitRatio = clampTrafficSplitRatio(Number(x) / usableWidth, usableWidth)
    }

    function ctx() {
        return {
            call: callField.text.trim(),
            rst: rstField.text.trim(),
            nr: nrField.text.trim(),
            exch: exchField.text.trim(),
            name: nameField.text.trim(),
            wx: wxField.text.trim(),
            temp: tempField.text.trim()
        }
    }
    function useDecodedCall(value) {
        const call = String(value || "").trim().toUpperCase()
        if (!call) return

        // Keep the application DX call and the CW field in sync. The macro
        // text is not overwritten: its {CALL} placeholder is expanded from
        // this field when the operator presses a macro key.
        if (win.eng) win.eng.dxCall = call
        callField.text = call
        win.say(qsTr("%1 loaded into Call and CW macros").arg(call), "info")
    }
    function say(text, level) {
        statusText.text = text
        statusText.color = level === "warning" ? cWarn : cDim
        statusTimer.restart()
    }
    function logCwQso() {
        if (!win.eng || !callField.text.trim()) return
        const ok = win.eng.registraQsoCw(callField.text, rstField.text, rcvdField.text,
                                         nameField.text, "", "")
        win.say(ok ? qsTr("QSO logged") : qsTr("Nothing to log: enter the call"),
                ok ? "info" : "warning")
    }
    function transmitWarningText() {
        if (!cw) return ""
        if (cw.txSetupError.length > 0)
            return cw.txSetupError
        var backend = cw.effectiveBackend
        if (backend === "rigkey")
            return qsTr("The radio CAT keyer is not currently available. Check the CAT connection and the radio's CW keyer support. The decoder works anyway.")
        if (backend === "serial")
            return qsTr("The serial keyer is not open: choose its port in Setup. The decoder works anyway.")
        if (backend === "winkeyer")
            return qsTr("The WinKeyer is not open: choose its port in Setup. The decoder works anyway.")
        if (eng && eng.mode === "CW" && backend === "audio")
            return qsTr("CW transmit is unavailable: choose a working serial keyer or WinKeyer in Setup, or use a radio with a supported CAT CW keyer.")
        if (backend === "audio")
            return qsTr("CW transmit is not ready: it needs the radio connected and a transmit audio output. The decoder works anyway, it only needs the radio audio.")
        return qsTr("CW transmit is not ready. Check the selected keyer and its connection. The decoder works anyway.")
    }
    function queueTypedInput(value) {
        if (!transmitWhileTyping) return
        // Track edits by their common prefix so inserting in the middle of the
        // field does not silently skip the new characters.
        var prefix = 0
        var limit = Math.min(lastTypedText.length, value.length)
        while (prefix < limit && lastTypedText.charAt(prefix) === value.charAt(prefix)) prefix++
        var suffix = 0
        while (suffix < limit - prefix
               && lastTypedText.charAt(lastTypedText.length - 1 - suffix)
                    === value.charAt(value.length - 1 - suffix)) suffix++
        var added = value.substring(prefix, value.length - suffix)
        lastTypedText = value
        lastTypedPosition = value.length
        if (added.length > 0) {
            queuedTypedText += added.toUpperCase()
            flushTypedInput()
        }
    }
    function clearTypingQueue() {
        queuedErrorAt = -1
        queuedTypedText = ""
    }
    function stopSending() {
        clearTypingQueue()
        if (cw) cw.stop()
    }
    function requestErrorSignal() {
        if (!cw || straightKeyDown || queuedErrorAt >= 0 || !cw.errorProsignSupported || (!canSend && !cw.sending))
            return
        queuedErrorAt = queuedTypedText.length
        flushTypedInput()
    }
    function flushTypedInput() {
        if (!cw || cw.sending || flushingTypedInput) return
        if (queuedErrorAt >= 0 && (!canSend || !cw.errorProsignSupported)) {
            clearTypingQueue()
            win.say(qsTr("CW error signal could not be sent."), "warning")
            return
        }
        var count = queuedErrorAt >= 0 ? queuedErrorAt : queuedTypedText.length
        var chunk = queuedTypedText.slice(0, count)
        if (queuedErrorAt >= 0 && chunk.trim().length === 0) {
            queuedErrorAt = -1
            // Send it on its own so even a long message cannot truncate it.
            if (!cw.sendErrorProsign()) {
                clearTypingQueue()
                win.say(qsTr("CW error signal could not be sent."), "warning")
            }
            return
        }
        if (!transmitWhileTyping || !canSend) return
        // Keep a standalone space until the next letter, so each chunk
        // preserves the word boundary rather than losing it in macro expansion.
        if (chunk.trim().length === 0) return
        queuedTypedText = queuedTypedText.slice(count)
        flushingTypedInput = true
        var accepted = cw.sendTypedText(chunk)
        flushingTypedInput = false
        if (!accepted) {
            queuedTypedText = chunk + queuedTypedText
            queuedErrorAt = -1
        } else if (queuedErrorAt >= 0) {
            queuedErrorAt = 0
        }
    }

    Connections {
        target: win.cw
        function onMessage(text, level) { win.say(text, level) }
    }
    // The window event filter receives both edges even when a text field
    // or a checkbox owns focus. A Shortcut would consume only the press.
    Connections {
        target: win.cw
        ignoreUnknownSignals: true
        function onStraightKeyPressed() { win.pressStraightKey("keyboard") }
        function onStraightKeyReleased() { win.releaseStraightKey("keyboard") }
    }
    Connections {
        target: win.eng
        function onDxCallChanged() { if (win.eng) callField.text = win.eng.dxCall }
    }
    Timer { id: statusTimer; interval: 7000; onTriggered: statusText.text = "" }
    Connections {
        target: win.cw
        function onStopRequested() { win.clearTypingQueue() }
        function onSendingChanged() {
            if (!win.flushingTypedInput && win.cw && !win.cw.sending
                    && (win.queuedErrorAt >= 0 || (win.transmitWhileTyping && win.queuedTypedText.length > 0)))
                Qt.callLater(win.flushTypedInput)
        }
    }

    component Lbl: Text {
        color: win.cDim
        font.pixelSize: 11
    }
    component CwCombo: ComboBox {
        implicitHeight: 36
        implicitWidth: 108
        font.pixelSize: 12
    }
    component Btn: Rectangle {
        id: btn
        property string label: ""
        property bool danger: false
        property bool live: true
        property bool armed: false
        property bool momentary: false
        property bool compact: false
        readonly property bool hovered: btnMA.containsMouse
        signal clicked()
        signal held(bool down)
        implicitWidth: btnTxt.implicitWidth + (compact ? 10 : 22)
        implicitHeight: 28
        radius: 5
        opacity: btn.live ? 1.0 : 0.4
        readonly property color tone: btn.danger ? win.cBad : win.cAccent
        color: btn.armed ? Qt.rgba(tone.r, tone.g, tone.b, 0.30)
                         : (btnMA.containsMouse && btn.live ? Qt.rgba(tone.r, tone.g, tone.b, 0.16) : "transparent")
        border.width: 1
        border.color: btn.tone
        Text {
            id: btnTxt
            anchors.centerIn: parent
            text: btn.label
            color: btn.tone
            font.pixelSize: 11
            font.bold: true
        }
        MouseArea {
            id: btnMA
            anchors.fill: parent
            hoverEnabled: true
            preventStealing: btn.momentary
            cursorShape: btn.live ? Qt.PointingHandCursor : Qt.ArrowCursor
            onPressed: if (btn.momentary && btn.live) btn.held(true)
            onReleased: if (btn.momentary) btn.held(false)
            onCanceled: if (btn.momentary) btn.held(false)
            onExited: if (btn.momentary) btn.held(false)
            onClicked: if (btn.live && !btn.momentary) btn.clicked()
        }
    }
    component Field: TextField {
        Keys.onShortcutOverride: function(event) { win.overrideMacroKey(event) }
        Keys.onPressed: function(event) { win.handleMacroKey(event) }
        color: win.cText
        placeholderTextColor: win.cDim
        selectByMouse: true
        font.pixelSize: 12
        font.family: win.mono
        background: Rectangle {
            radius: 4
            color: win.cInputSurface
            border.width: 1
            border.color: parent.activeFocus ? win.cAccent : win.cBorder
        }
    }

    // ── Le macro si scrivono qui ──────────────────────────────────────────
    Popup {
        id: macroEditor
        objectName: "cwMacroEditor"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        focus: true
        width: Math.min(win.width - 40, 760)
        height: Math.min(win.height - 60, 560)
        padding: 14
        background: Rectangle { color: win.cPanel; border.color: win.cBorder; radius: 8 }
        onOpened: macroList.model = win.cw ? win.cw.macros : []

        ColumnLayout {
            anchors.fill: parent
            spacing: 8
            Text {
                text: qsTr("MACROS")
                color: win.cAccent
                font.pixelSize: 10
                font.bold: true
                font.letterSpacing: 1.4
            }
            Text {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: win.cDim
                font.pixelSize: 11
                text: qsTr("Set a shortcut for each macro (for example F13 or Ctrl+K). A modifier by itself is not a shortcut; Esc is reserved for Stop. Holes filled when sent: {MYCALL} {CALL} {RST} {NR} {EXCH} {NAME} {WX} {TEMP}. Anything left empty is dropped.")
            }
            ListView {
                id: macroList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 4
                ScrollBar.vertical: ScrollBar {}
                delegate: RowLayout {
                    required property var modelData
                    required property int index
                    width: macroList.width - 12
                    spacing: 6
                    Field {
                        Layout.preferredWidth: 110
                        text: modelData.label
                        onEditingFinished: win.cw.setMacro(index, text, modelData.text)
                    }
                    Field {
                        Layout.preferredWidth: 100
                        placeholderText: qsTr("No shortcut")
                        text: modelData.shortcut || ""
                        onEditingFinished: {
                            if (!win.cw.setMacroShortcut(index, text))
                                text = modelData.shortcut || ""
                        }
                    }
                    Field {
                        Layout.fillWidth: true
                        text: modelData.text
                        onEditingFinished: win.cw.setMacro(index, modelData.label, text)
                    }
                    Btn {
                        label: "×"
                        danger: true
                        live: macroList.count > 1
                        onClicked: win.cw.removeMacro(index)
                    }
                }
            }
            RowLayout {
                spacing: 8
                Btn { label: qsTr("Add macro"); onClicked: win.cw.addMacro() }
                Btn { label: qsTr("Restore the defaults"); danger: true; onClicked: win.cw.resetMacros() }
                Item { Layout.fillWidth: true }
                Btn { label: qsTr("Close"); onClicked: macroEditor.close() }
            }
        }
    }
    Connections {
        target: win.cw
        function onMacrosChanged() { if (macroEditor.visible) macroList.model = win.cw.macros }
    }

    // ── Come si manda il CW ───────────────────────────────────────────────
    Popup {
        id: setup
        objectName: "cwSetupPopup"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        focus: true
        width: Math.min(win.width - 40, 560)
        padding: 16
        background: Rectangle { color: win.cPanel; border.color: win.cBorder; radius: 8 }

        contentItem: ScrollView {
            id: setupScroll
            clip: true
            implicitHeight: Math.min(win.height - 100, setupFields.implicitHeight)
            contentWidth: availableWidth
        ColumnLayout {
            id: setupFields
            width: setupScroll.availableWidth
            spacing: 10
            Text {
                text: qsTr("CW TRANSMIT")
                color: win.cAccent
                font.pixelSize: 10
                font.bold: true
                font.letterSpacing: 1.4
            }
            GridLayout {
                columns: 2
                columnSpacing: 10
                rowSpacing: 8
                Layout.fillWidth: true
                Lbl { text: qsTr("Send CW as") }
                ComboBox {
                implicitHeight: 36
                    id: backendBox
                    Layout.fillWidth: true
                    readonly property var keys: ["audio", "serial", "winkeyer"]
                    model: [qsTr("Audio tone (works with a remote radio)"),
                            qsTr("Serial keyer (DTR / RTS)"),
                            qsTr("K1EL WinKeyer")]
                    currentIndex: Math.max(0, keys.indexOf(win.cw ? win.cw.txBackend : "audio"))
                    onActivated: (i) => win.cw.txBackend = keys[i]
                    onCurrentIndexChanged: Qt.callLater(function() {
                        if (!win.cw || !portBox)
                            return
                        portBox.editText = currentIndex === 1 ? win.cw.keyerPort : win.cw.winKeyerPort
                    })
                }
                Lbl { text: qsTr("Port"); visible: backendBox.currentIndex > 0 }
                RowLayout {
                    visible: backendBox.currentIndex > 0
                    Layout.fillWidth: true
                    ComboBox {
                implicitHeight: 36
                        id: portBox
                        Layout.fillWidth: true
                        editable: true
                        model: win.cw ? win.cw.availablePorts() : []
                        function refresh() { model = win.cw ? win.cw.availablePorts() : [] }
                        onAccepted: apply(editText)
                        onActivated: apply(currentText)
                        function apply(p) {
                            const serial = backendBox.currentIndex === 1
                            if (serial) win.cw.keyerPort = p
                            else win.cw.winKeyerPort = p
                            // The controller rejects TCP endpoints.  Restore the
                            // actual accepted value instead of leaving a fake
                            // host:port visible in this editable ComboBox.
                            editText = serial ? win.cw.keyerPort : win.cw.winKeyerPort
                        }
                        Component.onCompleted: if (win.cw) {
                            editText = backendBox.currentIndex === 1 ? win.cw.keyerPort : win.cw.winKeyerPort
                        }
                    }
                    Btn { label: qsTr("Refresh"); onClicked: portBox.refresh() }
                }
                Text {
                    Layout.columnSpan: 2
                    Layout.fillWidth: true
                    visible: !!win.cw && win.cw.txSetupError.length > 0
                    wrapMode: Text.Wrap
                    color: win.cWarn
                    font.pixelSize: 11
                    text: win.cw ? win.cw.txSetupError : ""
                }
                Lbl { text: qsTr("Key line"); visible: backendBox.currentIndex === 1 }
                ComboBox {
                implicitHeight: 36
                    visible: backendBox.currentIndex === 1
                    model: ["DTR", "RTS"]
                    currentIndex: win.cw && win.cw.keyerLine === "RTS" ? 1 : 0
                    onActivated: (i) => win.cw.keyerLine = model[i]
                }
            }
            CheckBox {
                text: qsTr("TX sidetone on this computer")
                checked: win.eng ? win.eng.cwMonitorEnabled : true
                onToggled: win.eng.cwMonitorEnabled = checked
            }
            RowLayout {
                Layout.fillWidth: true
                Lbl { text: qsTr("TX sidetone volume") }
                Slider {
                    Layout.fillWidth: true
                    from: 0; to: 100; stepSize: 1
                    value: win.eng ? win.eng.cwMonitorVolume : 35
                    onMoved: win.eng.cwMonitorVolume = Math.round(value)
                }
                Lbl { text: (win.eng ? win.eng.cwMonitorVolume : 35) + "%" }
                Btn { label: qsTr("TX tone test"); onClicked: win.eng.testCwMonitor() }
            }
            ComboBox {
                implicitHeight: 36
                id: monitorOutput
                Layout.fillWidth: true
                textRole: "label"
                valueRole: "id"
                model: win.eng ? win.eng.cwMonitorOutputs() : []
                function refresh() {
                    model = win.eng ? win.eng.cwMonitorOutputs() : []
                    currentIndex = indexOfValue(win.eng ? win.eng.cwMonitorDevice : "")
                }
                Component.onCompleted: refresh()
                onPressedChanged: if (pressed) refresh()
                onActivated: win.eng.cwMonitorDevice = currentValue
            }
            Text {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: win.cDim
                font.pixelSize: 10
                text: qsTr("TX tone test plays a local V on the selected output; it does not key the radio. Use Test (V) below to test the configured CW transmitter.")
            }
            // Con una radio remota la scelta di sopra non conta: si decide qui
            // come arriva il CW alla radio lontana.
            RowLayout {
                visible: win.remote
                Layout.fillWidth: true
                spacing: 10
                CheckBox {
                    text: qsTr("Send the key, not audio (Decolink)")
                    checked: win.cw ? win.cw.remoteKey : true
                    onToggled: win.cw.remoteKey = checked
                }
                Lbl { text: qsTr("Tone"); visible: !!win.cw && win.cw.remoteKey }
                Slider {
                    visible: !!win.cw && win.cw.remoteKey
                    Layout.preferredWidth: 140
                    from: 400
                    to: 1000
                    stepSize: 10
                    value: win.cw ? win.cw.toneHz : 700
                    onMoved: win.cw.toneHz = Math.round(value)
                }
                Text {
                    visible: !!win.cw && win.cw.remoteKey
                    color: win.cText
                    font.family: win.mono
                    font.pixelSize: 11
                    text: qsTr("%1 Hz").arg(win.cw ? win.cw.toneHz : 700)
                }
            }
            Text {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: win.remote ? win.cWarn : win.cDim
                font.pixelSize: 11
                text: win.remote
                      ? (win.cw && win.cw.effectiveBackend === "remotekey"
                         ? qsTr("A remote radio is in use: only the key timing goes over the link, and the gateway next to the radio makes the tone.")
                         : qsTr("A remote radio is in use: the CW goes out as an audio tone through the link, whatever is chosen above."))
                      : (win.cw && win.cw.effectiveBackend === "rigkey"
                         ? qsTr("The radio's built-in CAT keyer sends CW while the rig stays in CW mode. It cannot always be interrupted: some radios finish the text they already received, even after Stop.")
                         : qsTr("The audio tone needs the radio in USB or DATA-U. A serial keyer or a WinKeyer keys the radio's own key input and needs the radio in CW."))
            }
            Text {
                Layout.fillWidth: true
                visible: !!win.cw && !win.remote && !!win.eng && win.eng.catConnected
                         && !win.cw.catCwKeyerAvailable
                wrapMode: Text.Wrap
                color: win.cWarn
                font.pixelSize: 11
                text: qsTr("CW via the current CAT connection is unavailable: the radio or rigctld server does not expose Hamlib send_morse. A rigctld host:port belongs in CAT settings, not in Serial keyer or WinKeyer.")
            }
            RowLayout {
                spacing: 8
                Btn { label: qsTr("Test (V)"); live: win.canSend; onClicked: win.cw.testKeyer() }
                Text {
                    color: win.cDim
                    font.pixelSize: 11
                    visible: !!win.cw && win.cw.winKeyerVersion > 0
                    text: qsTr("WinKeyer version %1").arg(win.cw ? win.cw.winKeyerVersion : 0)
                }
                Item { Layout.fillWidth: true }
                Btn { label: qsTr("Close"); onClicked: setup.close() }
            }
        }
        }
    }

    // ── La finestra ────────────────────────────────────────────────────────
    // The exterior stays on the common glass shell.  This inner surface is
    // deliberately almost opaque in Liquid Glass: CW is read for long
    // periods and must not inherit the desktop's luminance.
    Rectangle {
        id: cwReadabilitySurface
        anchors.fill: parent
        anchors.margins: win.transparentCorners ? 2 : 0
        radius: win.transparentCorners ? Math.max(4, win.frameRadius - 1) : 0
        color: win.cContentSurface
        border.width: win.liquidGlassEnabled ? 1 : 0
        border.color: win.liquidGlassEnabled
                      ? Qt.rgba(win.cBorder.r, win.cBorder.g, win.cBorder.b, 0.90)
                      : "transparent"
        z: -1
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 8

        ModeWorkspaceHeader {
            objectName: "cwWorkspaceHeader"
            currentMode: "CW"
            waterfall: integratedWaterfallLoader.item
            integratedLayout: win.integratedLayout
            onLayoutRequested: (integrated) => win.workspaceLayoutRequested(integrated)
            onModeRequested: (mode) => win.workspaceModeRequested(mode)
        }

        Loader {
            id: integratedWaterfallLoader
            objectName: "cwIntegratedWaterfall"
            Layout.fillWidth: true
            // Reserve room for the plot even when the controls wrap.
            Layout.minimumHeight: 100 + (item ? item.controlsHeight : 0)
            Layout.preferredHeight: Math.max(Layout.minimumHeight, 120, Math.min(190, win.height * 0.22))
            active: win.integratedLayout && win.visible
            // An inactive Loader still reserves a row in ColumnLayout.
            visible: active
            source: "Waterfall.qml"
        }
        Connections {
            target: integratedWaterfallLoader.item
            ignoreUnknownSignals: true
            function onTxFrequencySelected(freq) { bridge.txFrequency = freq }
        }

        RowLayout {
            objectName: "cwRadioStatus"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 8
            Rectangle {
                implicitWidth: 10; implicitHeight: 10; radius: 5
                color: win.canSend ? win.cOk : win.cDim
            }
            Text {
                color: win.cText
                font.pixelSize: 12
                font.family: win.mono
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: (win.eng && win.eng.catConnected
                       ? (win.eng.frequency / 1e6).toFixed(6) + " MHz  " + win.eng.catMode
                       : qsTr("no CAT")) + "   ·   "
                      + (win.cw ? (win.cw.effectiveBackend === "audio" ? qsTr("audio tone")
                                   : win.cw.effectiveBackend === "remotekey" ? qsTr("remote key")
                                   : win.cw.effectiveBackend === "rigkey"
                                     ? qsTr("radio CAT keyer") + (win.cw.txBackend === "audio" ? " (" + qsTr("audio tone selected") + ")" : "")
                                   : win.cw.effectiveBackend === "serial" ? qsTr("serial keyer") : "WinKeyer") : "")
                      + (win.remote ? "   ·   " + qsTr("remote radio") : "")
            }
            Btn {
                objectName: "cwStopButton"
                label: qsTr("Stop")
                danger: true
                armed: !!win.cw && win.cw.sending
                onClicked: win.stopSending()
            }
            Btn { label: qsTr("Macros…"); onClicked: macroEditor.open() }
            Btn { label: qsTr("Setup…"); onClicked: setup.open() }
        }

        // Keep the radio status and Stop accessible even when several rows
        // of macros and the decoder no longer fit on a small display.
        Flickable {
            id: cwControlsViewport
            objectName: "cwControlsViewport"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumWidth: 0
            Layout.minimumHeight: 0
            clip: true
            contentWidth: width
            contentHeight: cwControls.height
            boundsBehavior: Flickable.StopAtBounds
            flickableDirection: Flickable.VerticalFlick
            interactive: contentHeight > height
            ScrollBar.vertical: ScrollBar {
                id: cwScroll
                policy: cwControlsViewport.interactive ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            }
        }
    }

    ColumnLayout {
        id: cwControls
        parent: cwControlsViewport.contentItem
        width: cwControlsViewport.width - (cwControlsViewport.interactive ? cwScroll.width : 0)
        height: Math.max(cwControlsViewport.height, implicitHeight)
        spacing: 8

        Text {
            objectName: "cwCatKeyerStopNotice"
            Layout.fillWidth: true
            visible: !!win.cw && !win.remote && win.cw.effectiveBackend === "rigkey"
            wrapMode: Text.Wrap
            color: win.cWarn
            font.pixelSize: 11
            text: (win.cw && win.cw.txBackend === "audio"
                   ? qsTr("In CW mode the audio tone is replaced by the radio's CAT keyer. ")
                   : "")
                  + qsTr("Stop releases the PTT, but some radios (for example the Yaesu FT-991) have no command to empty their keyer and finish the text they already received. For an immediate stop choose a serial keyer in Setup.")
        }

        RowLayout {
            visible: win.remote
            Layout.fillWidth: true
            CheckBox {
                text: qsTr("Radio RX audio")
                checked: !!(win.eng && win.eng.decoPortMonitor)
                onToggled: win.eng.setDecoPortMonitor(checked)
            }
            Lbl { text: qsTr("RX volume") }
            Slider {
                Layout.preferredWidth: 110
                from: 0; to: 100; stepSize: 1
                value: win.eng ? win.eng.remoteRxVolume : 70
                onMoved: win.eng.remoteRxVolume = Math.round(value)
            }
            ComboBox {
                implicitHeight: 36
                id: rxOutput
                Layout.fillWidth: true
                Layout.minimumWidth: 120
                textRole: "label"
                valueRole: "id"
                model: win.eng ? win.eng.cwMonitorOutputs() : []
                function refresh() {
                    model = win.eng ? win.eng.cwMonitorOutputs() : []
                    currentIndex = indexOfValue(win.eng ? win.eng.remoteRxDevice : "")
                }
                Component.onCompleted: refresh()
                onPressedChanged: if (pressed) refresh()
                onActivated: win.eng.remoteRxDevice = currentValue
            }
        }

        Text {
            Layout.fillWidth: true
            visible: !win.canSend && !win.straightKeyDown
            wrapMode: Text.Wrap
            color: win.cWarn
            font.pixelSize: 12
            text: win.transmitWarningText()
        }

        // ── Con chi si parla ────────────────────────────────────────────
        GridLayout {
            Layout.fillWidth: true
            columns: win.width < 820 ? 6 : (win.width < 1500 ? 13 : 14)
            columnSpacing: 6
            rowSpacing: 4
            Lbl { text: qsTr("Call") }
            Field { id: callField; objectName: "cwLogCallField"; Layout.preferredWidth: 120; text: win.eng ? win.eng.dxCall : ""; font.capitalization: Font.AllUppercase; onAccepted: win.logCwQso() }
            Lbl { text: qsTr("RST") }
            Field { id: rstField; Layout.preferredWidth: 56; text: "599" }
            Lbl { text: qsTr("Rcvd") }
            Field { id: rcvdField; Layout.preferredWidth: 56; text: "599" }
            Lbl { text: qsTr("Nr") }
            Field { id: nrField; Layout.preferredWidth: 64 }
            Lbl { text: qsTr("Exch") }
            Field { id: exchField; Layout.preferredWidth: 90; font.capitalization: Font.AllUppercase }
            Lbl { text: qsTr("Name") }
            Field { id: nameField; Layout.preferredWidth: 120; Layout.maximumWidth: 180; Layout.fillWidth: true }
            Btn {
                objectName: "cwLogQsoButton"
                label: qsTr("Log QSO")
                live: !!win.eng && callField.text.trim().length > 0
                onClicked: win.logCwQso()
            }
            // Wrap the whole weather report together, including its action.
            RowLayout {
                Layout.columnSpan: parent.columns === 14 ? 1 : 5
                Layout.alignment: Qt.AlignLeft | Qt.AlignVCenter
                spacing: 6
                Lbl { text: qsTr("WX") }
                Field {
                    id: wxField
                    objectName: "cwWeatherField"
                    Layout.preferredWidth: 105
                    text: win.eng ? String(win.eng.getSetting("cwManualWeather", "")) : ""
                    onTextEdited: if (win.eng) win.eng.setSetting("cwManualWeather", text)
                }
                Lbl { text: qsTr("Temp") }
                Field {
                    id: tempField
                    objectName: "cwTemperatureField"
                    Layout.preferredWidth: 120
                    text: win.eng ? String(win.eng.getSetting("cwManualTemperature", "")) : ""
                    onTextEdited: if (win.eng) win.eng.setSetting("cwManualTemperature", text)
                }
                Btn {
                    objectName: "cwSendWeatherButton"
                    label: qsTr("Send WX")
                    live: win.weatherReady
                    Accessible.name: label
                    DecoTemplates.ToolTip.visible: hovered
                    DecoTemplates.ToolTip.text: win.weatherComplete
                        ? qsTr("Ctrl+W — Send WX and Temp twice each in CW.")
                        : qsTr("Enter both WX and Temp before sending.")
                    onClicked: win.requestWeather()
                }
            }
        }

        // ── Le macro: tasti tutti uguali, tasto destro per cambiarli ────
        GridLayout {
            Layout.fillWidth: true
            objectName: "cwMacroGrid"
            Layout.minimumWidth: 0
            // Keep the twelve standard macros on one row when they fit.
            columns: Math.max(1, Math.min(12, Math.floor((cwControls.width + columnSpacing) / 110)))
            columnSpacing: 6
            rowSpacing: 4
            Repeater {
                id: macroKeys
                model: win.cw ? win.cw.macros : []
                delegate: Item {
                    id: keyItem
                    required property var modelData
                    required property int index
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    Layout.minimumWidth: 0
                    objectName: "cwMacroKey" + index
                    Layout.maximumWidth: 174
                    implicitHeight: 23
                    readonly property bool active: !!win.cw && win.cw.activeMacroIndex === index
                    Rectangle {
                        anchors.fill: parent
                        radius: 5
                        opacity: win.canSend ? 1.0 : 0.45
                        color: keyItem.active ? Qt.rgba(win.cAccent.r, win.cAccent.g, win.cAccent.b, 0.30)
                               : (keyMA.pressed ? Qt.rgba(win.cAccent.r, win.cAccent.g, win.cAccent.b, 0.22)
                                  : (keyMA.containsMouse ? Qt.rgba(win.cAccent.r, win.cAccent.g, win.cAccent.b, 0.12) : "transparent"))
                        border.width: 1
                        border.color: keyItem.active ? win.cAccent : win.cBorder
                        Text {
                            anchors.fill: parent
                            anchors.margins: 3
                            text: keyItem.modelData.label.trim().length > 0 ? keyItem.modelData.label : "F" + (keyItem.index + 1)
                            elide: Text.ElideRight
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            color: keyItem.active ? win.cAccent : win.cText
                            font.family: win.mono
                            font.pixelSize: 12
                            font.bold: true
                        }
                    }
                    MouseArea {
                        id: keyMA
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        cursorShape: Qt.PointingHandCursor
                        onClicked: (mouse) => {
                            if (mouse.button === Qt.RightButton) macroEditor.open()
                            else if (win.canSend) win.cw.sendMacro(keyItem.index, win.ctx())
                        }
                    }
                    DecoTemplates.ToolTip.visible: keyMA.containsMouse
                    DecoTemplates.ToolTip.delay: 600
                    DecoTemplates.ToolTip.text: keyItem.modelData.label + "\n" + keyItem.modelData.text + "\n" + qsTr("Right click: change it")
                }
            }
        }

        // Keep labelled controls together when the operator narrows the window.
        // On wide screens all controls, including VFO tuning, share one row.
        Flow {
            objectName: "cwOperatingControls"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 8
            ColumnLayout {
                id: targetGroup
                spacing: 1
                Lbl {
                    objectName: "cwCenterTargetLabel"
                    text: qsTr("Center target (RX)")
                }
                CwCombo {
                    objectName: "cwCenterTarget"
                    readonly property var tones: [400, 500, 550, 600, 650, 700, 750, 800, 900, 1000]
                    model: tones.map(v => v + " Hz")
                    currentIndex: win.cw ? tones.indexOf(win.cw.toneHz) : 5
                    onActivated: (i) => win.cw.toneHz = tones[i]
                    DecoTemplates.ToolTip.visible: hovered
                    DecoTemplates.ToolTip.text: qsTr("Target received audio frequency for Center CW. That button retunes the VFO; this setting does not control the radio's CW pitch/sidetone.")
                }
            }
            ColumnLayout {
                spacing: 1
                Lbl { text: qsTr("CW receive sideband") }
                CwCombo {
                    objectName: "cwReceiveSideband"
                    model: ["CW-U", "CW-L"]
                    currentIndex: win.cw && win.cw.tuningLowerSideband ? 1 : 0
                    onActivated: (i) => win.cw.tuningLowerSideband = i === 1
                    DecoTemplates.ToolTip.visible: hovered
                    DecoTemplates.ToolTip.text: qsTr("Decoder/centering polarity only. It does not change the radio CAT mode; select the same sideband shown by the rig.")
                }
            }
            ColumnLayout {
                spacing: 1
                Lbl { text: qsTr("Decoder tone") }
                RowLayout {
                    spacing: 5
                    CwCombo {
                        objectName: "cwDecoderTone"
                        readonly property int selectedHz: win.cw ? win.cw.decoderToneLock : 0
                        readonly property var presets: [0, 400, 500, 550, 570, 575, 600, 610, 615, 620, 625, 630, 650, 700, 800, 1000, 1200, 1500, 1800, 2100, 2400, 2700]
                        // Hold tone and waterfall clicks can land between the presets.
                        readonly property var choices: presets.includes(selectedHz) ? presets
                            : presets.concat([selectedHz]).sort((a, b) => a - b)
                        model: choices.map(hz => hz === 0 ? qsTr("Auto") : hz + " Hz")
                        currentIndex: choices.indexOf(selectedHz)
                        onActivated: (row) => win.cw.decoderToneLock = choices[row]
                    }
                    DecoTemplates.Button {
                        id: holdToneButton
                        objectName: "cwHoldDecoderTone"
                        text: qsTr("Hold tone")
                        implicitWidth: holdLabel.implicitWidth + 18
                        Layout.minimumWidth: implicitWidth
                        implicitHeight: 36
                        enabled: !!win.cw && win.cw.decoderOn && (win.toneHeld || win.cw.decoderToneLock === 0)
                        opacity: enabled ? 1 : 0.45
                        hoverEnabled: true
                        Accessible.name: text
                        Accessible.checkable: true
                        Accessible.checked: win.toneHeld
                        readonly property string toneHint: win.toneHeld
                            ? qsTr("Holding %1 Hz. Click again to return to Auto.").arg(win.cw.heldDecoderTone)
                            : qsTr("In Auto, lock the decoder to the current CW tone without retuning the radio.")
                        Accessible.description: toneHint
                        DecoTemplates.ToolTip.visible: hovered
                        DecoTemplates.ToolTip.delay: 450
                        DecoTemplates.ToolTip.text: toneHint
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                        background: Rectangle {
                            radius: 5
                            border.width: holdToneButton.visualFocus ? 2 : 1
                            border.color: win.toneHeld ? "#ffdf36" : win.cAccent
                            color: win.toneHeld ? "#ffdf36" : (holdToneButton.hovered
                                   ? Qt.rgba(win.cAccent.r, win.cAccent.g, win.cAccent.b, 0.16) : "transparent")
                        }
                        contentItem: Text {
                            id: holdLabel
                            text: holdToneButton.text
                            color: win.toneHeld ? "#18212a" : win.cAccent
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            font.pixelSize: 11
                            font.bold: true
                        }
                        onClicked: win.cw.toggleDecoderToneHold()
                    }
                }
            }
            ColumnLayout {
                spacing: 1
                Lbl { text: qsTr("Decoder speed") }
                CwCombo {
                    objectName: "cwDecoderSpeed"
                    readonly property var choices: [0, 10, 12, 15, 16, 17, 18, 19, 20, 22, 25, 27, 30, 35, 40, 45, 50]
                    model: choices.map(w => w === 0 ? qsTr("Auto") : w + " WPM")
                    currentIndex: win.cw ? choices.indexOf(win.cw.decoderSpeedLock) : 0
                    onActivated: (row) => win.cw.decoderSpeedLock = choices[row]
                }
            }
            ColumnLayout {
                spacing: 1
                Lbl { text: qsTr("Key speed") }
                SpinBox {
                    objectName: "cwKeySpeed"
                    implicitHeight: 36
                    font.pixelSize: 12
                    from: 5; to: 60; stepSize: 1
                    value: win.cw ? win.cw.wpm : 20
                    editable: true
                    onValueModified: if (win.cw) win.cw.wpm = value
                    textFromValue: function(value) { return value + " WPM" }
                    valueFromText: function(text) { return parseInt(text) || 5 }
                }
            }
            Switch {
                objectName: "cwMultiSignal"
                height: targetGroup.implicitHeight
                padding: 0
                topPadding: height - 36
                spacing: 4
                text: qsTr("Multi-signal CW (experimental)")
                font.pixelSize: 11
                checked: !!win.multiCw && win.multiCw.active
                onToggled: if (win.multiCw) win.multiCw.active = checked
            }
            Item {
                implicitWidth: tuningRow.implicitWidth
                implicitHeight: targetGroup.implicitHeight
                RowLayout {
                    id: tuningRow
                    anchors.bottom: parent.bottom
                    spacing: 6
                    Lbl { text: "VFO" }
                    Field {
                        id: cwVfo
                        objectName: "cwVfoFrequency"
                        MouseArea {
                            anchors.fill: parent
                            acceptedButtons: Qt.NoButton
                            enabled: win.tuneReady
                            onWheel: (wheel) => {
                                if (wheel.angleDelta.y !== 0) {
                                    win.cw.tuneBy((wheel.angleDelta.y > 0 ? 1 : -1) * Number(cwStep.currentText))
                                    wheel.accepted = true
                                }
                            }
                        }
                        Layout.preferredWidth: 160
                        font.pixelSize: text.length > 11 ? 15 : 18
                        font.bold: true
                        color: win.cAccent
                        enabled: win.tuneReady
                        text: win.eng ? (win.eng.frequency / 1e6).toFixed(6) : "0.000000"
                        validator: DoubleValidator { bottom: 0.001; top: 1000000; decimals: 6; locale: "C" }
                        onAccepted: {
                            const hz = Number(text.replace(",", ".")) * 1e6
                            if (acceptableInput && win.cw.tuneTo(hz)) focus = false
                        }
                        Connections {
                            target: win.eng
                            function onFrequencyChanged() {
                                if (!cwVfo.activeFocus) cwVfo.text = (win.eng.frequency / 1e6).toFixed(6)
                            }
                        }
                        onActiveFocusChanged: if (!activeFocus && win.eng) text = (win.eng.frequency / 1e6).toFixed(6)
                        DecoTemplates.ToolTip.visible: hovered
                        DecoTemplates.ToolTip.text: qsTr("Frequency in MHz. Press Enter to tune.")
                    }
                    Lbl { text: "MHz" }
                    Btn { label: "−"; live: win.tuneReady; onClicked: win.cw.tuneBy(-Number(cwStep.currentText)) }
                    Btn { label: "+"; live: win.tuneReady; onClicked: win.cw.tuneBy(Number(cwStep.currentText)) }
                    CwCombo {
                        id: cwStep
                        implicitWidth: 88
                        model: ["1", "10", "50", "100", "1000"]
                        currentIndex: 1
                        DecoTemplates.ToolTip.visible: hovered
                        DecoTemplates.ToolTip.text: qsTr("VFO step in Hz")
                    }
                    Btn {
                        objectName: "cwAutoCenter"
                        label: qsTr("Center CW")
                        live: win.tuneReady && win.cw.decoderOn && !win.toneHeld
                        onClicked: win.cw.centerSignal()
                    }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 8
            Text {
                objectName: "cwCenterTargetHelp"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                wrapMode: Text.Wrap
                color: win.cDim
                font.pixelSize: 11
                text: qsTr("Center target does not read or change the radio's CW pitch/sidetone. Set it to match the radio (e.g. 600 Hz).")
            }
            Text {
                Layout.maximumWidth: parent.width * 0.35
                readonly property var info: win.cw ? win.cw.decoderScope : null
                readonly property bool readingNow: !!info && info.reading === true
                visible: !!win.cw && win.cw.decoderOn
                elide: Text.ElideRight
                text: {
                    if (!info) return ""
                    const speed = win.cw.decoderSpeedLock > 0 ? qsTr("fixed %1 WPM").arg(win.cw.decoderSpeedLock)
                                                              : qsTr("%1 WPM").arg(Math.round(info.wpm || 0))
                    if (win.cw.decoderToneLock > 0)
                        return readingNow ? qsTr("fixed %1 Hz · %2").arg(win.cw.decoderToneLock).arg(speed)
                                          : qsTr("fixed %1 Hz · noise").arg(win.cw.decoderToneLock)
                    return readingNow ? qsTr("auto · %1 · %2 Hz").arg(speed).arg(Math.round(info.pitch || 0))
                                      : qsTr("listening…")
                }
                color: readingNow ? win.cOk : win.cWarn
                font.family: win.mono
                font.pixelSize: 11
            }
            Btn {
                objectName: "cwClearDecoders"
                label: qsTr("Clear")
                onClicked: {
                    if (win.cw) {
                        win.cw.clearDecoder()
                        win.cw.clearTxTranscript()
                    }
                    if (win.multiCw) win.multiCw.clear()
                }
            }
        }

        ListView {
            id: multiCwList
            objectName: "cwMultiSignalList"
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(125, Math.max(28, contentHeight))
            visible: !!win.multiCw && win.multiCw.active && count > 0
            clip: true
            model: win.multiCw ? win.multiCw.channels : []
            ScrollBar.vertical: ScrollBar { }
            delegate: Rectangle {
                required property var modelData
                width: multiCwList.width
                implicitHeight: channelText.implicitHeight + 8
                color: win.cReadSurface
                border.color: win.cBorder
                Text {
                    id: channelText
                    textFormat: Text.PlainText
                    anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: 4 }
                    text: Math.round(modelData.frequency) + " Hz  " + modelData.text
                    color: win.cText
                    font.family: win.mono
                    wrapMode: Text.WrapAnywhere
                }
            }
        }
        Text {
            Layout.fillWidth: true
            visible: !!win.multiCw && win.multiCw.active
            text: qsTr("Weak signals can produce incorrect text; verify the callsign before using it.")
            color: win.cWarn
            font.pixelSize: 10
            wrapMode: Text.Wrap
        }

        // Il grafico come quello di ggmorse: sopra i segni come li sta
        // leggendo, sotto il segnale filtrato sul tono con la soglia.
        Rectangle {
            id: scope
            Layout.fillWidth: true
            // Leave room for both transcripts with the waterfall and channel list open.
            Layout.preferredHeight: win.integratedLayout && multiCwList.visible ? 64 : 92
            visible: !!win.cw && win.cw.decoderOn
            color: win.cReadSurface
            border.color: win.cBorder
            radius: 4
            clip: true

            readonly property var info: win.cw ? win.cw.decoderScope : null
            readonly property var trace: info && info.signal ? info.signal : []
            readonly property real level: info && info.level !== undefined ? info.level : 0
            readonly property bool reading: info ? info.reading === true : false
            onInfoChanged: plot.requestPaint()

            Canvas {
                id: plot
                anchors.fill: parent
                anchors.margins: 4
                anchors.bottomMargin: 18
                renderStrategy: Canvas.Cooperative
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.reset()
                    const sig = scope.trace
                    const n = sig.length
                    if (n < 2 || width <= 0)
                        return
                    const keyH = 12
                    const top = keyH + 6
                    const h = height - top
                    const dx = width / (n - 1)
                    ctx.fillStyle = win.cOk
                    ctx.globalAlpha = scope.reading ? 0.9 : 0.25
                    let start = -1
                    for (let i = 0; i <= n; ++i) {
                        const on = i < n && sig[i] > scope.level
                        if (on && start < 0) start = i
                        else if (!on && start >= 0) {
                            ctx.fillRect(start * dx, 1, Math.max(1.5, (i - start) * dx), keyH - 2)
                            start = -1
                        }
                    }
                    ctx.globalAlpha = 1
                    ctx.beginPath()
                    ctx.moveTo(0, top + h)
                    for (let i = 0; i < n; ++i) ctx.lineTo(i * dx, top + h - sig[i] * h)
                    ctx.lineTo(width, top + h)
                    ctx.closePath()
                    ctx.fillStyle = Qt.rgba(0.95, 0.55, 0.16, 0.25)
                    ctx.fill()
                    ctx.beginPath()
                    for (let i = 0; i < n; ++i) {
                        const y = top + h - sig[i] * h
                        if (i === 0) ctx.moveTo(0, y); else ctx.lineTo(i * dx, y)
                    }
                    ctx.strokeStyle = "#f28c28"
                    ctx.lineWidth = 1.2
                    ctx.stroke()
                    const ly = Math.round(top + h - scope.level * h) + 0.5
                    ctx.setLineDash([4, 3])
                    ctx.strokeStyle = win.cDim
                    ctx.lineWidth = 1
                    ctx.beginPath()
                    ctx.moveTo(0, ly)
                    ctx.lineTo(width, ly)
                    ctx.stroke()
                }
            }
            Text {
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                anchors.leftMargin: 6
                anchors.bottomMargin: 3
                text: scope.trace.length === 0 ? qsTr("waiting for audio…")
                      : qsTr("F: %1 Hz · S: %2 WPM · C: %3")
                          .arg(Number(scope.info.pitch || 0).toFixed(1))
                          .arg(Math.round(scope.info.wpm || 0))
                          .arg(Number(scope.info.cost || 0).toFixed(3))
                color: scope.reading ? win.cText : win.cDim
                font.family: win.mono
                font.pixelSize: 10
            }
            Text {
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.rightMargin: 6
                anchors.bottomMargin: 3
                visible: scope.trace.length > 0
                text: scope.reading ? qsTr("reading") : qsTr("noise")
                color: scope.reading ? win.cOk : win.cDim
                font.pixelSize: 10
                font.bold: scope.reading
            }
        }

        RowLayout {
            id: decodedCallsRow
            Layout.fillWidth: true
            Layout.preferredHeight: 28
            Layout.maximumHeight: 28
            spacing: 6
            visible: !!(win.cw && win.cw.decoderCalls && win.cw.decoderCalls.length > 0)

            Text {
                text: qsTr("Stations")
                color: win.cDim
                font.pixelSize: 10
                font.bold: true
            }
            ListView {
                id: decodedCallsView
                Layout.fillWidth: true
                Layout.fillHeight: true
                orientation: ListView.Horizontal
                spacing: 4
                clip: true
                model: win.cw ? win.cw.decoderCalls : []

                delegate: Rectangle {
                    width: decodedCallText.implicitWidth + 16
                    height: 24
                    radius: 4
                    color: callMouse.containsMouse
                           ? Qt.rgba(win.cAccent.r, win.cAccent.g, win.cAccent.b, 0.22)
                           : Qt.rgba(win.cAccent.r, win.cAccent.g, win.cAccent.b, 0.10)
                    border.width: 1
                    border.color: win.cAccent

                    Text {
                        id: decodedCallText
                        anchors.centerIn: parent
                        text: modelData
                        color: win.cAccent
                        font.family: win.mono
                        font.pixelSize: 11
                        font.bold: true
                    }
                    MouseArea {
                        id: callMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: win.useDecodedCall(modelData)
                    }
                    DecoTemplates.ToolTip.visible: callMouse.containsMouse
                    DecoTemplates.ToolTip.delay: 500
                    DecoTemplates.ToolTip.text: qsTr("Click to load %1 into Call and CW macros; no TX").arg(modelData)
                }
            }
        }

        // ── Scrivere a mano quello che non sta in una macro ─────────────
        RowLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 6
            Field {
                id: freeText
                objectName: "cwFreeText"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.minimumHeight: 42
                font.capitalization: Font.AllUppercase
                placeholderText: qsTr("write here and press Enter: it goes out in CW")
                enabled: win.straightKeyDown || win.canSend || (win.transmitWhileTyping && win.cw && win.cw.sending)
                readOnly: win.straightKeyDown
                onTextEdited: win.queueTypedInput(text)
                onAccepted: {
                    if (win.straightKeyDown) return
                    if (win.transmitWhileTyping) { win.flushTypedInput(); text = ""; win.lastTypedPosition = 0; win.lastTypedText = "" }
                    else if (win.canSend) { win.cw.sendText(text, win.ctx()); text = ""; win.lastTypedPosition = 0; win.lastTypedText = "" }
                }
            }
            Btn {
                label: qsTr("Send")
                visible: !win.transmitWhileTyping
                live: win.canSend && freeText.text.trim().length > 0
                onClicked: { win.cw.sendText(freeText.text, win.ctx()); freeText.text = ""; win.lastTypedPosition = 0; win.lastTypedText = "" }
            }
        }


        // RX e TX restano separati: il testo trasmesso comprende le macro
        // gia' espanse, mentre il testo ricevuto continua a provenire dal
        // decoder CW.  I due colori rendono immediata la distinzione.
        Item {
            id: cwTraffic
            objectName: "cwTraffic"
            Layout.fillWidth: true
            Layout.fillHeight: true
            // Switch and CheckBox have different native sizes. Share one
            // header height and let both transcripts use all remaining space.
            readonly property real headerHeight: Math.max(rxHeader.implicitHeight, txHeader.implicitHeight)
            Layout.minimumHeight: headerHeight + 4 + 70
            Layout.minimumWidth: 0
            readonly property real availablePaneWidth: Math.max(1, width - win.trafficDividerWidth)
            readonly property real effectiveSplitRatio: win.clampTrafficSplitRatio(
                                                            win.trafficSplitRatio, availablePaneWidth)
            readonly property real rxPaneWidth: Math.round(availablePaneWidth * effectiveSplitRatio)
            readonly property real txPaneWidth: Math.max(0, availablePaneWidth - rxPaneWidth)

            ColumnLayout {
                id: rxTrafficPane
                x: 0
                width: cwTraffic.rxPaneWidth
                height: cwTraffic.height
                spacing: 4
                RowLayout {
                    id: rxHeader
                    Layout.fillWidth: true
                    Layout.preferredHeight: cwTraffic.headerHeight
                    Text {
                        text: qsTr("RX / RECEIVED")
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        elide: Text.ElideRight
                        color: win.cOk
                        font.pixelSize: 11
                        font.bold: true
                        font.letterSpacing: 1.0
                    }
                    Switch {
                        text: qsTr("Decoder")
                        implicitHeight: 32
                        font.pixelSize: 10
                        spacing: 2
                        checked: win.cw ? win.cw.decoderOn : true
                        onToggled: if (win.cw) win.cw.decoderOn = checked
                    }
                    Btn { label: qsTr("Clear RX"); onClicked: win.cw.clearDecoder() }
                }
                // Keep the transcript content physically inside a dedicated,
                // clipped panel.  A TextArea used as ScrollView content does
                // not itself define the viewport's visual boundary on every
                // Qt Quick style, which previously allowed the first TX line
                // to appear in the gap above the apparent box.
                Rectangle {
                    id: rxTranscriptBox
                    objectName: "cwRxTranscriptBox"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.minimumHeight: 70
                    color: win.cReadSurface
                    border.color: win.cBorder
                    border.width: 1
                    radius: 4
                    clip: true

                    ScrollView {
                        id: decodedScroll
                        anchors.fill: parent
                        anchors.margins: 1
                        clip: true
                        contentWidth: availableWidth
                        background: Item { }
                        TextArea {
                            id: decoded
                            Keys.onShortcutOverride: function(event) { win.overrideMacroKey(event) }
                            Keys.onPressed: function(event) { win.handleMacroKey(event) }
                            objectName: "cwRxTranscriptText"
                            width: decodedScroll.availableWidth
                            height: Math.max(decodedScroll.availableHeight, implicitHeight)
                            readOnly: true
                            wrapMode: TextArea.WrapAnywhere
                            leftPadding: 8
                            rightPadding: 8
                            topPadding: 7
                            bottomPadding: 7
                            text: win.cw ? win.cw.decoderText : ""
                            color: win.cOk
                            font.family: win.mono
                            font.pixelSize: 14
                            background: Item { }
                            onTextChanged: cursorPosition = length
                        }
                    }
                }
            }

            Item {
                id: cwTrafficDivider
                objectName: "cwTrafficDivider"
                x: cwTraffic.rxPaneWidth
                width: win.trafficDividerWidth
                height: cwTraffic.height
                z: 2

                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.verticalCenter: parent.verticalCenter
                    width: cwTrafficDividerMouse.containsMouse || cwTrafficDividerMouse.pressed ? 3 : 1
                    height: Math.max(30, parent.height - 4)
                    radius: width / 2
                    color: cwTrafficDividerMouse.containsMouse || cwTrafficDividerMouse.pressed
                           ? win.cAccent : Qt.rgba(win.cBorder.r, win.cBorder.g, win.cBorder.b, 0.95)
                }
                Rectangle {
                    anchors.centerIn: parent
                    width: 6
                    height: 28
                    radius: 3
                    color: cwTrafficDividerMouse.containsMouse || cwTrafficDividerMouse.pressed
                           ? Qt.rgba(win.cAccent.r, win.cAccent.g, win.cAccent.b, 0.36)
                           : Qt.rgba(win.cPanel.r, win.cPanel.g, win.cPanel.b, 0.92)
                    border.width: 1
                    border.color: win.cBorder
                }
                MouseArea {
                    id: cwTrafficDividerMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: Qt.SizeHorCursor
                    property bool dragging: false
                    onPressed: function(mouse) {
                        dragging = true
                        var point = mapToItem(cwTraffic, mouse.x, mouse.y)
                        win.setTrafficSplitFromX(point.x, cwTraffic.availablePaneWidth)
                    }
                    onPositionChanged: function(mouse) {
                        if (!dragging) return
                        var point = mapToItem(cwTraffic, mouse.x, mouse.y)
                        win.setTrafficSplitFromX(point.x, cwTraffic.availablePaneWidth)
                    }
                    onReleased: {
                        if (dragging) win.persistTrafficSplitRatio()
                        dragging = false
                    }
                    onCanceled: {
                        if (dragging) win.persistTrafficSplitRatio()
                        dragging = false
                    }
                    onDoubleClicked: {
                        win.trafficSplitRatio = 0.5
                        win.persistTrafficSplitRatio()
                    }
                    DecoTemplates.ToolTip.visible: containsMouse
                    DecoTemplates.ToolTip.delay: 700
                    DecoTemplates.ToolTip.text: qsTr("Drag to resize RX and TX. Double-click to centre.")
                }
            }

            ColumnLayout {
                id: txTrafficPane
                x: cwTraffic.rxPaneWidth + win.trafficDividerWidth
                width: cwTraffic.txPaneWidth
                height: cwTraffic.height
                spacing: 4
                GridLayout {
                    id: txHeader
                    // First move the actions below the labelled checkbox,
                    // then use two pairs when the divider leaves only 180 px.
                    readonly property bool stacked: txTrafficPane.width < 550
                    readonly property bool paired: stacked && txTrafficPane.width <
                        straightButton.implicitWidth + errorButton.implicitWidth
                        + showProgress.implicitWidth + clearTxButton.implicitWidth + 3 * columnSpacing
                    columns: paired ? 2 : (stacked ? 4 : 5)
                    columnSpacing: 4
                    rowSpacing: 2
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.preferredHeight: cwTraffic.headerHeight
                    RowLayout {
                        Layout.columnSpan: txHeader.stacked ? txHeader.columns : 1
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: 4
                        Text {
                            text: txTrafficPane.width >= (txHeader.stacked ? 260 : 650)
                                  ? qsTr("TX / TRANSMITTED") : qsTr("TX")
                            Accessible.name: qsTr("TX / TRANSMITTED")
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            elide: Text.ElideRight
                            color: win.cWarn
                            font.pixelSize: 11
                            font.bold: true
                            font.letterSpacing: 1.0
                        }
                        CheckBox {
                            objectName: "cwTxWhileTyping"
                            text: qsTr("TX while typing")
                            Accessible.name: qsTr("TX while typing")
                            implicitHeight: 32
                            font.pixelSize: 10
                            spacing: 2
                            checked: win.transmitWhileTyping
                            DecoTemplates.ToolTip.visible: hovered
                            DecoTemplates.ToolTip.text: qsTr("Transmit each new character as soon as the keyer is ready.")
                            onToggled: {
                                win.transmitWhileTyping = checked
                                win.clearTypingQueue()
                                win.lastTypedPosition = freeText.text.length
                                win.lastTypedText = freeText.text
                            }
                        }
                    }
                    Btn {
                        id: straightButton
                        objectName: "cwStraightKey"
                        Layout.fillWidth: txHeader.stacked
                        label: qsTr("Straight Key")
                        compact: txHeader.stacked
                        momentary: true
                        armed: win.straightKeyDown
                        danger: armed
                        live: armed || win.straightKeyReady
                        Accessible.role: Accessible.Button
                        Accessible.name: label
                        Accessible.pressed: armed
                        Accessible.description: win.straightKeyAvailable
                            ? qsTr("Hold Ctrl+Space or the left mouse button to key CW. Release to stop. Automatic release after 30 seconds.")
                            : win.straightKeyRequirement
                        DecoTemplates.ToolTip.visible: hovered && !armed
                        DecoTemplates.ToolTip.delay: 450
                        DecoTemplates.ToolTip.text: Accessible.description
                        onHeld: function(down) {
                            if (down) win.pressStraightKey("mouse")
                            else win.releaseStraightKey("mouse")
                        }
                    }
                    Btn {
                        id: errorButton
                        objectName: "cwErrorSignal"
                        Layout.fillWidth: txHeader.stacked
                        label: txTrafficPane.width < 420 ? "HH" : qsTr("Error (HH)")
                        compact: txHeader.stacked
                        armed: win.queuedErrorAt >= 0
                        live: !!win.cw && !win.straightKeyDown && win.cw.errorProsignSupported
                              && (win.canSend || win.cw.sending) && !armed
                        Accessible.name: qsTr("Send CW error signal")
                        DecoTemplates.ToolTip.visible: hovered
                        DecoTemplates.ToolTip.text: win.cw && !win.cw.errorProsignSupported
                            ? qsTr("This CAT keyer cannot send the eight-dot error signal.")
                            : qsTr("Ctrl+H — Send eight dots as a single CW error signal.")
                        onClicked: win.requestErrorSignal()
                    }
                    DecoTemplates.Button {
                        id: showProgress
                        objectName: "cwShowProgress"
                        Layout.fillWidth: txHeader.stacked
                        implicitWidth: progressCaption.implicitWidth + (txHeader.stacked ? 10 : 22)
                        implicitHeight: 28
                        text: qsTr("Show progress")
                        checkable: true
                        checked: !!(win.cw && win.cw.showProgress)
                        enabled: !!win.cw && !win.transmitWhileTyping
                        opacity: enabled ? 1 : 0.4
                        hoverEnabled: true
                        onToggled: win.cw.showProgress = checked
                        Accessible.name: text
                        Accessible.description: qsTr("Underline the current CW character. Progress is estimated when the keyer provides no feedback.")
                        DecoTemplates.ToolTip.visible: hovered
                        DecoTemplates.ToolTip.delay: 450
                        DecoTemplates.ToolTip.text: Accessible.description
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                        background: Rectangle {
                            radius: 5
                            color: showProgress.checked || showProgress.hovered
                                   ? Qt.rgba(win.cAccent.r, win.cAccent.g, win.cAccent.b, showProgress.checked ? 0.30 : 0.16)
                                   : "transparent"
                            border.color: win.cAccent
                            border.width: showProgress.visualFocus ? 2 : 1
                        }
                        contentItem: Item {
                            Row {
                                id: progressCaption
                                anchors.centerIn: parent
                                spacing: 4
                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 10
                                    height: 10
                                    radius: 2
                                    color: "transparent"
                                    border.color: win.cAccent
                                    Rectangle {
                                        visible: showProgress.checked
                                        anchors.fill: parent
                                        anchors.margins: 2
                                        color: win.cAccent
                                    }
                                }
                                Text {
                                    text: showProgress.text
                                    color: win.cAccent
                                    font.bold: true
                                    font.pixelSize: 11
                                }
                            }
                        }
                    }
                    Btn {
                        id: clearTxButton
                        objectName: "cwClearTx"
                        Layout.fillWidth: txHeader.stacked
                        label: txHeader.stacked ? qsTr("Clear") : qsTr("Clear TX")
                        compact: txHeader.stacked
                        Accessible.name: qsTr("Clear TX")
                        onClicked: win.cw.clearTxTranscript()
                    }
                }
                Rectangle {
                    id: txTranscriptBox
                    objectName: "cwTxTranscriptBox"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.minimumHeight: 70
                    color: win.cReadSurface
                    border.color: win.cBorder
                    border.width: 1
                    radius: 4
                    clip: true

                    ScrollView {
                        id: txScroll
                        anchors.fill: parent
                        anchors.margins: 1
                        clip: true
                        contentWidth: availableWidth
                        background: Item { }
                        TextArea {
                            id: transmitted
                            Keys.onShortcutOverride: function(event) { win.overrideMacroKey(event) }
                            Keys.onPressed: function(event) { win.handleMacroKey(event) }
                            objectName: "cwTxTranscriptText"
                            width: txScroll.availableWidth
                            height: Math.max(txScroll.availableHeight, implicitHeight)
                            readOnly: true
                            textFormat: TextEdit.PlainText
                            wrapMode: TextArea.WrapAnywhere
                            leftPadding: 8
                            rightPadding: 8
                            topPadding: 7
                            bottomPadding: 7
                            text: win.cw ? win.cw.txText : ""
                            color: win.cWarn
                            font.family: win.mono
                            font.pixelSize: 14
                            background: Item { }
                            // Keep the transcript and any selection intact. Coordinates
                            // come from the laid-out plain text, including timestamps,
                            // newlines and soft wraps. No progress markup enters TX.
                            readonly property int progressIndex: showProgress.enabled && showProgress.checked
                                && win.cw && win.cw.sending && !win.straightKeyDown
                                && typeof win.cw.txProgressIndex === "number" ? win.cw.txProgressIndex : -1
                            function placeProgressMark() {
                                const i = progressIndex
                                if (i < 0 || i >= length || width <= 0) return
                                const here = positionToRectangle(i)
                                const next = positionToRectangle(i + 1)
                                // At a soft wrap the next caret starts on another line.
                                const advance = next.y === here.y && next.x > here.x
                                              ? next.x - here.x : txMetrics.advanceWidth(text.charAt(i))
                                progressMark.x = here.x
                                progressMark.y = Math.round(here.y + here.height) - progressMark.height
                                progressMark.width = Math.max(1, advance)
                                // A long macro starts well above the end of the text.
                                // Scroll only when the current character leaves view.
                                const view = txScroll.contentItem
                                if (!view || view.height <= 0) return
                                if (here.y < view.contentY)
                                    view.contentY = Math.max(0, here.y - topPadding)
                                else if (here.y + here.height > view.contentY + view.height)
                                    view.contentY = Math.min(Math.max(0, view.contentHeight - view.height),
                                                            here.y + here.height + bottomPadding - view.height)
                            }
                            onProgressIndexChanged: Qt.callLater(placeProgressMark)
                            onWidthChanged: Qt.callLater(placeProgressMark)
                            onHeightChanged: Qt.callLater(placeProgressMark)
                            onContentSizeChanged: Qt.callLater(placeProgressMark)
                            Connections {
                                target: txScroll
                                function onAvailableHeightChanged() { Qt.callLater(transmitted.placeProgressMark) }
                            }
                            onTextChanged: {
                                cursorPosition = length
                                Qt.callLater(placeProgressMark)
                            }
                            FontMetrics { id: txMetrics; font: transmitted.font }
                            Rectangle {
                                id: progressMark
                                objectName: "cwTxProgressMark"
                                visible: transmitted.progressIndex >= 0 && transmitted.progressIndex < transmitted.length
                                height: 2
                                color: win.cAccent
                                z: 1
                            }
                        }
                    }
                }
            }
        }

        Text {
            id: statusText
            visible: text.length > 0
            Layout.fillWidth: true
            color: win.cDim
            font.pixelSize: 11
            elide: Text.ElideRight
            text: ""
        }
    }

    // The local stop owns Escape while this window is active. The dashboard
    // disables its application shortcut in that case to avoid ambiguity.
    Shortcut {
        sequence: "Escape"
        context: Qt.WindowShortcut
        enabled: win.active && !!win.cw
        onActivated: win.stopSending()
    }

    Shortcut {
        sequence: win.cw ? win.cw.errorShortcut : ""
        context: Qt.WindowShortcut
        enabled: win.cwKeysActive
        autoRepeat: false
        onActivated: win.requestErrorSignal()
    }

    Shortcut {
        sequence: win.cw ? win.cw.weatherShortcut : ""
        context: Qt.WindowShortcut
        enabled: win.cwKeysActive
        autoRepeat: false
        onActivated: win.requestWeather()
    }

    // Shortcut configurabili delle macro, quando la finestra ha il fuoco.
    Repeater {
        model: win.cw ? win.cw.macros : []
            Item {
            required property int index
            required property var modelData
            Shortcut {
                sequence: modelData.shortcut || ""
                // The main dashboard also has global F1/F2/F3/F4/F11
                // shortcuts.  This window-local scope is what makes the
                // CW macro win whenever the operator is working in CW.
                context: Qt.WindowShortcut
                enabled: !!modelData.shortcut && String(modelData.shortcut).toLowerCase() !== "esc"
                         && String(modelData.shortcut).toLowerCase() !== "escape"
                         && win.active && win.canSend && !macroEditor.visible && !setup.visible
                onActivated: win.cw.sendMacro(index, win.ctx())
            }
        }
    }
}
