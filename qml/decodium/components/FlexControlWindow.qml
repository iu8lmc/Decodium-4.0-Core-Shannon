/* FlexControlWindow - i controlli di un FlexRadio dentro Decodium.
 *
 * Potenza, ATU, elaborazione della trasmissione, riduzione del rumore, AGC,
 * filtri, antenne, audio e profili, con i meter di trasmissione dal vivo. Parla
 * all'API SmartSDR (TCP 4992) dalla stessa connessione dell'audio, senza
 * SmartSDR CAT: quello che si cambia qui cambia sulla radio, e quello che si
 * cambia dalla radio (o da SmartSDR) si vede qui. Compare solo per chi ha un
 * FlexRadio collegato.
 * By IU8LMC
 */
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Window

GlassWindow {
    id: win

    readonly property var eng: (typeof appEngine !== 'undefined' ? appEngine : null)
    readonly property var lnk: eng ? eng.flexLink : null
    readonly property var c: lnk ? lnk.controls : null
    readonly property bool linked: !!(lnk && lnk.linked)
    readonly property bool ready: !!(c && c.available)
    readonly property bool useRemote: !!(eng && eng.flexUseRemote)
    readonly property var sl: c ? c.slice : ({})
    readonly property var tx: c ? c.transmit : ({})
    readonly property var rd: c ? c.radio : ({})
    readonly property var atu: c ? c.atu : ({})
    readonly property var tgxl: lnk ? lnk.tuner : null
    readonly property var amps: c ? c.amplifiers : []
    readonly property var mt: c ? c.meters : ({})
    property var info: ({})

    readonly property var tm: eng ? eng.themeManager : null
    readonly property color cPanel:  tm && tm.isGlassTheme && tm.glassTransparencySupported
                                      ? Qt.rgba(tm.panelColor.r, tm.panelColor.g, tm.panelColor.b, 0.58)
                                      : (tm ? tm.panelColor : "#111a22")
    readonly property color cBorder: tm ? tm.borderColor   : "#22303c"
    readonly property color cText:   tm ? tm.textPrimary   : "#dbe4ea"
    readonly property color cDim:    tm ? tm.textSecondary : "#7d8b96"
    readonly property color cAccent: tm ? tm.accentColor   : "#19d0ff"
    readonly property color cOk:     tm ? tm.successColor  : "#25d366"
    readonly property color cWarn:   tm ? tm.warningColor  : "#ffb84a"
    readonly property color cDanger: "#ff5b5b"

    Material.theme: tm && tm.isLightTheme ? Material.Light : Material.Dark
    Material.accent: cAccent
    Material.foreground: cText

    title: qsTr("FlexRadio - controls")
    width: 1020
    height: Math.min(880, Math.round((Screen.desktopAvailableHeight > 0 ? Screen.desktopAvailableHeight : 900) * 0.9))
    minimumWidth: 560
    minimumHeight: 480
    color: transparentCorners ? "transparent" : glassSurfaceColor

    // Valori della radio, con un ripiego se non ci sono ancora.
    function sv(key, def) { var v = sl[key]; return (v === undefined || v === null) ? def : v }
    function sn(key, def) { return Number(sv(key, def)) }
    function sflag(key) { return Number(sv(key, 0)) === 1 }
    function tv(key, def) { var v = tx[key]; return (v === undefined || v === null) ? def : v }
    function tn(key, def) { return Number(tv(key, def)) }
    function tflag(key) { return Number(tv(key, 0)) === 1 }
    function rn(key, def) { var v = rd[key]; return (v === undefined || v === null) ? def : Number(v) }
    function listOf(text) { return String(text || "").split(",").filter(function (s) { return s.length > 0 }) }
    function indexOfText(list, text) {
        for (var i = 0; i < list.length; ++i)
            if (String(list[i]).toLowerCase() === String(text).toLowerCase()) return i
        return -1
    }
    function clamp01(v) { return Math.max(0, Math.min(1, v)) }

    function refreshInfo() { info = lnk ? lnk.radioInfo() : ({}) }

    onVisibleChanged: {
        if (c) c.setMetersUser("controls", visible)
        if (visible) refreshInfo()
    }
    Connections { target: win.lnk; function onLinkedChanged() { win.refreshInfo() } }
    Component.onCompleted: { if (c) c.setMetersUser("controls", visible); refreshInfo() }
    Component.onDestruction: { if (c) c.setMetersUser("controls", false) }

    // ── elementi ───────────────────────────────────────────────────────────
    component Lbl: Text {
        color: win.cDim
        font.pixelSize: 11
        elide: Text.ElideRight
    }
    component Val: Text {
        color: win.cText
        font.pixelSize: 12
        horizontalAlignment: Text.AlignRight
        Layout.preferredWidth: 54
    }
    component Field: TextField {
        Layout.fillWidth: true
        color: win.cText
        placeholderTextColor: win.cDim
        selectByMouse: true
        font.pixelSize: 12
        background: Rectangle {
            radius: 4
            color: "transparent"
            border.width: 1
            border.color: parent.activeFocus ? win.cAccent : win.cBorder
        }
    }
    component Btn: Rectangle {
        id: btn
        property string label: ""
        property bool danger: false
        property bool live: true
        property bool lit: false
        signal clicked()
        implicitWidth: btnTxt.implicitWidth + 22
        implicitHeight: 28
        radius: 5
        opacity: btn.live ? 1.0 : 0.4
        color: btn.lit ? Qt.rgba(win.cAccent.r, win.cAccent.g, win.cAccent.b, 0.30)
               : (btnMA.containsMouse && btn.live ? Qt.rgba(win.cAccent.r, win.cAccent.g, win.cAccent.b, 0.16) : "transparent")
        border.width: 1
        border.color: btn.danger ? win.cWarn : win.cAccent
        Text {
            id: btnTxt
            anchors.centerIn: parent
            text: btn.label
            color: btn.danger ? win.cWarn : win.cAccent
            font.pixelSize: 11
            font.bold: true
        }
        MouseArea {
            id: btnMA
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: btn.live ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: if (btn.live) btn.clicked()
        }
    }
    component Toggle: Rectangle {
        id: tg
        property bool on: false
        property bool live: true
        signal toggled(bool value)
        implicitWidth: 34
        implicitHeight: 18
        radius: 9
        opacity: tg.live ? 1.0 : 0.4
        color: tg.on ? Qt.rgba(win.cAccent.r, win.cAccent.g, win.cAccent.b, 0.35) : "transparent"
        border.width: 1
        border.color: tg.on ? win.cAccent : win.cBorder
        Rectangle {
            width: 12; height: 12; radius: 6
            y: 3
            x: tg.on ? tg.width - width - 3 : 3
            color: tg.on ? win.cAccent : win.cDim
            Behavior on x { NumberAnimation { duration: 90 } }
        }
        MouseArea {
            anchors.fill: parent
            cursorShape: tg.live ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: if (tg.live) tg.toggled(!tg.on)
        }
    }
    component Card: Rectangle {
        id: card
        property string heading: ""
        default property alias content: body.data
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        implicitHeight: col.implicitHeight + 28
        radius: 8
        color: win.cPanel
        border.color: win.cBorder
        border.width: 1
        ColumnLayout {
            id: col
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 12 }
            spacing: 8
            Text {
                text: card.heading
                color: win.cAccent
                font.pixelSize: 10
                font.bold: true
                font.letterSpacing: 1.4
            }
            ColumnLayout { id: body; Layout.fillWidth: true; spacing: 7 }
        }
    }
    // Un cursore con titolo e valore. "tx" sceglie la fonte: la slice o "transmit".
    component LevelRow: RowLayout {
        id: lr
        property string title: ""
        property string flagKey: ""
        property string levelKey: ""
        property bool inTx: false
        property int from: 0
        property int to: 100
        property int stepBy: 1
        property string suffix: ""
        property bool live: win.ready
        Layout.fillWidth: true
        spacing: 8
        Toggle {
            visible: lr.flagKey.length > 0
            on: lr.inTx ? win.tflag(lr.flagKey) : win.sflag(lr.flagKey)
            live: lr.live
            onToggled: function (v) {
                if (lr.inTx) win.c.setTransmitOption(lr.flagKey, v)
                else win.c.setSliceOption(lr.flagKey, v)
            }
        }
        Lbl { text: lr.title; Layout.preferredWidth: 128 }
        Slider {
            id: lrSlider
            Layout.fillWidth: true
            implicitHeight: 26
            enabled: lr.live
            from: lr.from; to: lr.to; stepSize: lr.stepBy
            wheelEnabled: false
            value: lr.inTx ? win.tn(lr.levelKey, lr.from) : win.sn(lr.levelKey, lr.from)
            onMoved: {
                if (lr.inTx) win.c.setTransmitOption(lr.levelKey, Math.round(value))
                else win.c.setSliceOption(lr.levelKey, Math.round(value))
            }
        }
        Val { text: Math.round(lrSlider.value) + lr.suffix }
    }
    component MeterBar: RowLayout {
        id: mb
        property string title: ""
        property real value: 0
        property real from: 0
        property real to: 100
        property real warnAbove: -1
        property real dangerAbove: -1
        property string text: ""
        property bool valid: true
        Layout.fillWidth: true
        spacing: 8
        Lbl { text: mb.title; Layout.preferredWidth: 128 }
        Rectangle {
            Layout.fillWidth: true
            height: 10
            radius: 5
            color: "transparent"
            border.width: 1
            border.color: win.cBorder
            Rectangle {
                x: 1; y: 1; height: parent.height - 2
                radius: 4
                width: Math.max(0, (parent.width - 2) * win.clamp01((mb.value - mb.from) / (mb.to - mb.from)))
                color: !mb.valid ? "transparent"
                       : (mb.dangerAbove >= 0 && mb.value >= mb.dangerAbove ? win.cDanger
                          : (mb.warnAbove >= 0 && mb.value >= mb.warnAbove ? win.cWarn : win.cOk))
            }
        }
        Text {
            text: mb.valid ? mb.text : "-"
            color: win.cText
            font.pixelSize: 12
            horizontalAlignment: Text.AlignRight
            Layout.preferredWidth: 72
        }
    }

    // ── contenuto ──────────────────────────────────────────────────────────
    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            width: parent.width
            spacing: 12

            Item { Layout.preferredHeight: 2 }

            // Intestazione: la radio, la slice, lo stato.
            Rectangle {
                Layout.fillWidth: true
                Layout.leftMargin: 14
                Layout.rightMargin: 14
                implicitHeight: head.implicitHeight + 24
                radius: 8
                color: win.cPanel
                border.color: win.cBorder
                border.width: 1
                RowLayout {
                    id: head
                    anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: 12 }
                    spacing: 12
                    Rectangle {
                        width: 12; height: 12; radius: 6
                        color: win.lnk && win.lnk.ptt ? win.cDanger : (win.ready ? win.cOk : win.cWarn)
                    }
                    ColumnLayout {
                        spacing: 1
                        Layout.fillWidth: true
                        Text {
                            text: (win.info.name && win.info.name.length > 0 ? win.info.name : (win.info.model || "FlexRadio"))
                                  + (win.info.callsign ? "  -  " + win.info.callsign : "")
                            color: win.cText
                            font.pixelSize: 16
                            font.bold: true
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                        Text {
                            text: win.ready
                                  ? qsTr("Slice %1").arg(win.sv("index_letter", "?"))
                                    + "   " + (win.sn("RF_frequency", 0)).toFixed(6) + " MHz   " + win.sv("mode", "")
                                  : qsTr("No slice in use")
                            color: win.cDim
                            font.pixelSize: 12
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                    }
                    Text {
                        visible: win.lnk && win.lnk.ptt
                        text: qsTr("ON AIR")
                        color: win.cDanger
                        font.pixelSize: 13
                        font.bold: true
                    }
                    Btn {
                        label: qsTr("TUNE")
                        live: win.useRemote
                        lit: !!(win.eng && win.eng.tuning)
                        onClicked: { if (win.eng.tuning) win.eng.stopTune(); else win.eng.startTune() }
                    }
                    Btn {
                        label: qsTr("Connection...")
                        onClicked: { if (typeof mainWindow !== 'undefined' && mainWindow.openFlexRadioWindow) mainWindow.openFlexRadioWindow() }
                    }
                }
            }

            // Un rifiuto della radio, in chiaro.
            Rectangle {
                visible: win.c && win.c.lastError.length > 0
                Layout.fillWidth: true
                Layout.leftMargin: 14
                Layout.rightMargin: 14
                implicitHeight: errRow.implicitHeight + 16
                radius: 6
                color: Qt.rgba(win.cWarn.r, win.cWarn.g, win.cWarn.b, 0.12)
                border.color: win.cWarn
                border.width: 1
                RowLayout {
                    id: errRow
                    anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: 10 }
                    Text {
                        Layout.fillWidth: true
                        text: win.c ? win.c.lastError : ""
                        color: win.cWarn
                        font.pixelSize: 11
                        wrapMode: Text.Wrap
                    }
                    Btn { label: qsTr("Dismiss"); onClicked: win.c.clearError() }
                }
            }

            // Senza radio: dove andare.
            Text {
                visible: !win.ready
                Layout.fillWidth: true
                Layout.leftMargin: 14
                Layout.rightMargin: 14
                wrapMode: Text.Wrap
                color: win.cDim
                font.pixelSize: 12
                text: qsTr("Controls appear when a FlexRadio is connected. Use Connection... to choose the radio.")
            }

            GridLayout {
                visible: win.ready
                Layout.fillWidth: true
                Layout.leftMargin: 14
                Layout.rightMargin: 14
                columns: win.width >= 900 ? 2 : 1
                columnSpacing: 12
                rowSpacing: 12

                // ── TRASMISSIONE ───────────────────────────────────────────
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    spacing: 12

                    Card {
                        heading: qsTr("TRANSMIT")
                        LevelRow { title: qsTr("RF power"); inTx: true; levelKey: "rfpower" }
                        LevelRow { title: qsTr("Tune power"); inTx: true; levelKey: "tunepower" }

                        MeterBar {
                            title: qsTr("Forward power")
                            visible: !!win.mt.tx
                            valid: win.mt.fwdW !== undefined
                            value: Number(win.mt.fwdW || 0)
                            from: 0
                            to: Math.max(10, win.tn("max_power_level", 100))
                            text: Number(win.mt.fwdW || 0).toFixed(Number(win.mt.fwdW || 0) < 10 ? 1 : 0) + " W"
                        }
                        MeterBar {
                            title: qsTr("Reflected power")
                            visible: !!win.mt.tx
                            valid: win.mt.refW !== undefined
                            value: Number(win.mt.refW || 0)
                            from: 0; to: 10
                            warnAbove: 2; dangerAbove: 5
                            text: Number(win.mt.refW || 0).toFixed(1) + " W"
                        }
                        MeterBar {
                            title: "SWR"
                            visible: !!win.mt.tx
                            valid: win.mt.swr !== undefined
                            value: Number(win.mt.swr || 1)
                            from: 1; to: 4
                            warnAbove: 2; dangerAbove: 3
                            text: Number(win.mt.swr || 1).toFixed(2)
                        }
                        MeterBar {
                            title: "ALC"
                            visible: !!win.mt.tx
                            valid: win.mt.alc !== undefined
                            value: Number(win.mt.alc || -30)
                            from: -30; to: 0
                            warnAbove: -6; dangerAbove: -1
                            text: Number(win.mt.alc || -30).toFixed(1) + " dB"
                        }
                        MeterBar {
                            title: qsTr("PA temperature")
                            visible: !!win.mt.tx
                            valid: win.mt.paTemp !== undefined
                            value: Number(win.mt.paTemp || 0)
                            from: 20; to: 90
                            warnAbove: 65; dangerAbove: 80
                            text: Number(win.mt.paTemp || 0).toFixed(0) + " C"
                        }
                        MeterBar {
                            title: qsTr("Supply voltage")
                            visible: !!win.mt.tx
                            valid: win.mt.supplyV !== undefined
                            value: Number(win.mt.supplyV || 0)
                            from: 10; to: 15
                            text: Number(win.mt.supplyV || 0).toFixed(1) + " V"
                        }
                        Lbl {
                            visible: !win.mt.tx
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: qsTr("No transmit meters from this radio yet.")
                        }
                    }

                    Card {
                        heading: qsTr("ANTENNA TUNER")
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Btn { label: qsTr("Tune ATU"); onClicked: win.c.atuStart() }
                            Btn { label: qsTr("Bypass"); onClicked: win.c.atuBypass() }
                            Item { Layout.fillWidth: true }
                            Rectangle {
                                width: 10; height: 10; radius: 5
                                color: {
                                    var s = String(win.atu.status || "")
                                    if (s.indexOf("FAIL") >= 0 || s.indexOf("ABORT") >= 0) return win.cDanger
                                    if (s === "TUNE_SUCCESSFUL" || s === "TUNE_OK") return win.cOk
                                    if (s === "TUNE_IN_PROGRESS") return win.cWarn
                                    return win.cDim
                                }
                            }
                            Text {
                                color: win.cText
                                font.pixelSize: 12
                                text: {
                                    var s = String(win.atu.status || "")
                                    if (s.length === 0) return qsTr("no report yet")
                                    if (s === "TUNE_SUCCESSFUL" || s === "TUNE_OK") return qsTr("Tuned")
                                    if (s === "TUNE_IN_PROGRESS") return qsTr("Tuning...")
                                    if (s.indexOf("FAIL") >= 0) return qsTr("Tuning failed")
                                    if (s.indexOf("BYPASS") >= 0) return qsTr("Bypassed")
                                    if (s.indexOf("ABORT") >= 0) return qsTr("Aborted")
                                    if (s === "TUNE_NOT_STARTED" || s === "NONE") return qsTr("Idle")
                                    return s
                                }
                            }
                        }
                        Lbl {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: qsTr("The tuner keys the radio for a moment.")
                        }
                    }

                    // Gli amplificatori che la radio conosce (Power Genius XL): operate/standby
                    // passano dalla radio ("amplifier set <handle> operate=1|0").
                    Card {
                        heading: qsTr("POWER GENIUS XL")
                        visible: win.amps.length > 0
                        Repeater {
                            model: win.amps
                            delegate: RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                Rectangle {
                                    width: 10; height: 10; radius: 5
                                    color: modelData.fault ? win.cDanger
                                           : (modelData.transmitting ? win.cDanger
                                              : (modelData.starting ? win.cWarn
                                                 : (modelData.operate ? win.cOk : win.cDim)))
                                }
                                Text {
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                    color: win.cText
                                    font.pixelSize: 12
                                    text: (modelData.model || "Power Genius XL") + "  " + {
                                        "STANDBY": qsTr("Standby"),
                                        "IDLE": qsTr("Operate"),
                                        "OPERATE": qsTr("Operate"),
                                        "TRANSMIT_A": qsTr("Transmitting"),
                                        "TRANSMIT_B": qsTr("Transmitting"),
                                        "FAULT": qsTr("Fault"),
                                        "POWERUP": qsTr("Starting"),
                                        "SELFCHECK": qsTr("Starting")
                                    }[modelData.state] || modelData.state
                                }
                                Btn {
                                    label: "STBY"
                                    lit: !modelData.operate
                                    onClicked: win.c.setAmplifierOperate(modelData.handle, false)
                                }
                                Btn {
                                    label: "OPER"
                                    lit: modelData.operate
                                    onClicked: win.c.setAmplifierOperate(modelData.handle, true)
                                }
                            }
                        }
                    }

                    // Il Tuner Genius XL della stazione (protocollo suo, TCP 9010).
                    Card {
                        id: tgxlCard
                        heading: qsTr("TUNER GENIUS XL")
                        readonly property bool up: !!(win.tgxl && win.tgxl.connected)
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Rectangle {
                                width: 10; height: 10; radius: 5
                                color: !tgxlCard.up ? win.cDim
                                       : (win.tgxl.tuning ? win.cWarn : (win.tgxl.operate ? win.cOk : win.cDim))
                            }
                            Text {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                color: win.cText
                                font.pixelSize: 12
                                text: tgxlCard.up
                                      ? ((win.tgxl.nickname || "Tuner Genius XL") + "  " + win.tgxl.address
                                         + (win.tgxl.version ? "  v" + win.tgxl.version : ""))
                                      : (win.tgxl && win.tgxl.searching
                                         ? qsTr("Searching for the Tuner Genius XL...")
                                         : qsTr("Not found. If it is on another network, write its address."))
                            }
                        }
                        RowLayout {
                            visible: tgxlCard.up
                            Layout.fillWidth: true
                            spacing: 8
                            Btn { label: "STBY"; lit: !win.tgxl.operate; onClicked: win.tgxl.setOperate(false) }
                            Btn { label: "OPER"; lit: win.tgxl.operate; onClicked: win.tgxl.setOperate(true) }
                            Btn { label: "BYP"; lit: win.tgxl.bypass; onClicked: win.tgxl.setBypass(!win.tgxl.bypass) }
                            Btn { label: "TUNE"; lit: win.tgxl.tuning; onClicked: win.tgxl.autotune() }
                            Item { Layout.fillWidth: true }
                            Text {
                                visible: win.tgxl.tuning
                                color: win.cWarn
                                font.pixelSize: 12
                                text: qsTr("Tuning...")
                            }
                        }
                        MeterBar {
                            visible: tgxlCard.up
                            title: qsTr("Forward power")
                            valid: true
                            value: tgxlCard.up ? win.tgxl.forwardWatts : 0
                            from: 0; to: 1500
                            text: (tgxlCard.up ? win.tgxl.forwardWatts : 0).toFixed(0) + " W"
                        }
                        MeterBar {
                            visible: tgxlCard.up
                            title: "SWR"
                            valid: tgxlCard.up && win.tgxl.swrValid
                            value: tgxlCard.up ? win.tgxl.swr : 1
                            from: 1; to: 4
                            warnAbove: 2; dangerAbove: 3
                            text: (tgxlCard.up ? win.tgxl.swr : 1).toFixed(2)
                        }
                        Lbl {
                            visible: tgxlCard.up
                            Layout.fillWidth: true
                            text: "C1 " + win.tgxl.relayC1 + "   L " + win.tgxl.relayL + "   C2 " + win.tgxl.relayC2
                        }
                        Text {
                            visible: !!(win.tgxl && win.tgxl.message.length > 0)
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: win.cWarn
                            font.pixelSize: 12
                            text: win.tgxl ? win.tgxl.message : ""
                        }
                        RowLayout {
                            visible: !!(win.tgxl && win.tgxl.error.length > 0)
                            Layout.fillWidth: true
                            spacing: 8
                            Text {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                color: win.cDanger
                                font.pixelSize: 12
                                text: win.tgxl ? win.tgxl.error : ""
                            }
                            Btn { label: qsTr("Dismiss"); onClicked: win.tgxl.clearError() }
                        }
                        RowLayout {
                            visible: !tgxlCard.up
                            Layout.fillWidth: true
                            spacing: 8
                            Lbl { text: qsTr("Address") }
                            Field {
                                id: tgxlAddress
                                placeholderText: text.length === 0 ? "192.168.1.60" : ""
                                Component.onCompleted: if (win.tgxl && win.tgxl.lastAddress.length > 0) text = win.tgxl.lastAddress
                                onAccepted: if (win.tgxl) win.tgxl.connectToAddress(text)
                            }
                            Btn {
                                label: qsTr("Connect")
                                live: tgxlAddress.text.length > 0
                                onClicked: win.tgxl.connectToAddress(tgxlAddress.text)
                            }
                        }
                    }

                    Card {
                        heading: qsTr("TRANSMIT AUDIO")
                        LevelRow { title: qsTr("Compander"); inTx: true; flagKey: "compander"; levelKey: "compander_level" }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Toggle {
                                on: win.tflag("speech_processor_enable")
                                onToggled: function (v) { win.c.setTransmitOption("speech_processor_enable", v) }
                            }
                            Lbl { text: qsTr("Speech processor"); Layout.preferredWidth: 128 }
                            Repeater {
                                model: [qsTr("Normal"), "DX", "DX+"]
                                delegate: Btn {
                                    required property int index
                                    required property string modelData
                                    label: modelData
                                    lit: win.tn("speech_processor_level", 0) === index
                                    onClicked: win.c.setTransmitOption("speech_processor_level", index)
                                }
                            }
                            Item { Layout.fillWidth: true }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Item { Layout.preferredWidth: 42 }
                            Lbl { text: qsTr("DAX TX gain"); Layout.preferredWidth: 128 }
                            Slider {
                                id: daxTxSlider
                                Layout.fillWidth: true
                                implicitHeight: 26
                                from: 0; to: 100; stepSize: 1
                                wheelEnabled: false
                                value: win.lnk ? win.lnk.daxTxGain : 50
                                onMoved: win.lnk.daxTxGain = Math.round(value)
                            }
                            Val { text: Math.round(daxTxSlider.value) }
                        }
                        Lbl {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: qsTr("Level of the transmit audio sent to the radio (100 = full scale). Lower it until the ALC barely moves.")
                        }
                        Lbl {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: qsTr("For digital modes keep the compander and the speech processor off.")
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Item { Layout.preferredWidth: 42 }
                            Lbl { text: qsTr("TX profile"); Layout.preferredWidth: 128 }
                            DecoComboBox {
                                Layout.fillWidth: true
                                font.pixelSize: 12
                                wheelEnabled: false
                                model: win.c ? win.c.txProfiles : []
                                currentIndex: win.c ? win.indexOfText(win.c.txProfiles, win.c.txProfile) : -1
                                onActivated: function (i) { win.c.loadTxProfile(win.c.txProfiles[i]) }
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Item { Layout.preferredWidth: 42 }
                            Lbl { text: qsTr("TX antenna"); Layout.preferredWidth: 128 }
                            DecoComboBox {
                                Layout.fillWidth: true
                                font.pixelSize: 12
                                wheelEnabled: false
                                model: win.listOf(win.sv("tx_ant_list", ""))
                                currentIndex: win.indexOfText(win.listOf(win.sv("tx_ant_list", "")), win.sv("txant", ""))
                                onActivated: function (i) { win.c.setSliceOption("txant", win.listOf(win.sv("tx_ant_list", ""))[i]) }
                            }
                        }
                    }
                }

                // ── RICEZIONE ──────────────────────────────────────────────
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    spacing: 12

                    Card {
                        heading: qsTr("RECEIVE")
                        MeterBar {
                            title: "S"
                            value: win.lnk ? win.lnk.sMeterDbm : -140
                            from: -130; to: -20
                            warnAbove: -60
                            text: Math.round(win.lnk ? win.lnk.sMeterDbm : -140) + " dBm"
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Lbl { text: qsTr("Mode"); Layout.preferredWidth: 128 }
                            DecoComboBox {
                                Layout.fillWidth: true
                                font.pixelSize: 12
                                wheelEnabled: false
                                model: win.listOf(win.sv("mode_list", ""))
                                currentIndex: win.indexOfText(win.listOf(win.sv("mode_list", "")), win.sv("mode", ""))
                                onActivated: function (i) { win.c.setSliceOption("mode", win.listOf(win.sv("mode_list", ""))[i]) }
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Lbl { text: qsTr("RX antenna"); Layout.preferredWidth: 128 }
                            DecoComboBox {
                                Layout.fillWidth: true
                                font.pixelSize: 12
                                wheelEnabled: false
                                model: win.listOf(win.sv("ant_list", ""))
                                currentIndex: win.indexOfText(win.listOf(win.sv("ant_list", "")), win.sv("rxant", ""))
                                onActivated: function (i) { win.c.setSliceOption("rxant", win.listOf(win.sv("ant_list", ""))[i]) }
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Lbl { text: qsTr("Tuning step"); Layout.preferredWidth: 128 }
                            DecoComboBox {
                                Layout.fillWidth: true
                                font.pixelSize: 12
                                wheelEnabled: false
                                model: win.listOf(win.sv("step_list", ""))
                                currentIndex: win.indexOfText(win.listOf(win.sv("step_list", "")), String(win.sn("step", 0)))
                                onActivated: function (i) { win.c.setSliceOption("step", Number(win.listOf(win.sv("step_list", ""))[i])) }
                            }
                            Lbl { text: "Hz" }
                        }

                        // Filtro: due cursori e i valori usuali.
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Lbl { text: qsTr("Filter low"); Layout.preferredWidth: 128 }
                            Slider {
                                id: filterLoSlider
                                Layout.fillWidth: true
                                implicitHeight: 26
                                from: -4000; to: 4000; stepSize: 10
                                wheelEnabled: false
                                value: win.sn("filter_lo", 100)
                                onMoved: win.c.setSliceFilter(Math.round(value), win.sn("filter_hi", 2800))
                            }
                            Val { text: Math.round(filterLoSlider.value) + " Hz"; Layout.preferredWidth: 70 }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Lbl { text: qsTr("Filter high"); Layout.preferredWidth: 128 }
                            Slider {
                                id: filterHiSlider
                                Layout.fillWidth: true
                                implicitHeight: 26
                                from: -4000; to: 4000; stepSize: 10
                                wheelEnabled: false
                                value: win.sn("filter_hi", 2800)
                                onMoved: win.c.setSliceFilter(win.sn("filter_lo", 100), Math.round(value))
                            }
                            Val { text: Math.round(filterHiSlider.value) + " Hz"; Layout.preferredWidth: 70 }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Lbl { text: qsTr("Filter"); Layout.preferredWidth: 128 }
                            Text {
                                color: win.cText
                                font.pixelSize: 12
                                text: win.sn("filter_lo", 0) + " ... " + win.sn("filter_hi", 0) + " Hz"
                            }
                            Item { Layout.fillWidth: true }
                            Repeater {
                                model: [{ t: "3.0k", lo: 100, hi: 3100 }, { t: "2.4k", lo: 200, hi: 2600 }, { t: "1.8k", lo: 300, hi: 2100 }, { t: "0.5k", lo: 1250, hi: 1750 }]
                                delegate: Btn {
                                    required property var modelData
                                    label: modelData.t
                                    lit: win.sn("filter_lo", 0) === modelData.lo && win.sn("filter_hi", 0) === modelData.hi
                                    onClicked: win.c.setSliceFilter(modelData.lo, modelData.hi)
                                }
                            }
                        }
                    }

                    Card {
                        heading: qsTr("AGC")
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Lbl { text: "AGC"; Layout.preferredWidth: 128 }
                            Repeater {
                                model: [{ v: "off", t: qsTr("Off") }, { v: "slow", t: qsTr("Slow") }, { v: "med", t: qsTr("Medium") }, { v: "fast", t: qsTr("Fast") }]
                                delegate: Btn {
                                    required property var modelData
                                    label: modelData.t
                                    lit: String(win.sv("agc_mode", "")).toLowerCase() === modelData.v
                                    onClicked: win.c.setSliceOption("agc_mode", modelData.v)
                                }
                            }
                            Item { Layout.fillWidth: true }
                        }
                        LevelRow { title: qsTr("AGC threshold"); levelKey: "agc_threshold" }
                        LevelRow { title: qsTr("AGC off level"); levelKey: "agc_off_level" }
                    }

                    Card {
                        heading: qsTr("NOISE")
                        LevelRow { title: "NB"; flagKey: "nb"; levelKey: "nb_level" }
                        LevelRow { title: "WNB"; flagKey: "wnb"; levelKey: "wnb_level" }
                        LevelRow { title: "NR"; flagKey: "nr"; levelKey: "nr_level" }
                        LevelRow { title: "ANF"; flagKey: "anf"; levelKey: "anf_level" }
                        LevelRow {
                            title: "APF"; flagKey: "apf"; levelKey: "apf_level"
                            live: win.ready && String(win.sv("mode", "")).toUpperCase() === "CW"
                        }
                        LevelRow { title: qsTr("Squelch"); flagKey: "squelch"; levelKey: "squelch_level" }
                        Lbl {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: qsTr("NB and WNB blank impulse noise; NR and ANF reduce steady noise and tones; APF is for CW only.")
                        }
                    }

                    Card {
                        heading: qsTr("RIT / XIT")
                        LevelRow { title: "RIT"; flagKey: "rit_on"; levelKey: "rit_freq"; from: -2000; to: 2000; stepBy: 10; suffix: " Hz" }
                        LevelRow { title: "XIT"; flagKey: "xit_on"; levelKey: "xit_freq"; from: -2000; to: 2000; stepBy: 10; suffix: " Hz" }
                    }

                    Card {
                        heading: qsTr("AUDIO")
                        LevelRow { title: qsTr("Slice audio"); flagKey: ""; levelKey: "audio_level" }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Toggle {
                                on: win.sflag("audio_mute")
                                onToggled: function (v) { win.c.setSliceOption("audio_mute", v) }
                            }
                            Lbl { text: qsTr("Mute the slice"); Layout.fillWidth: true }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Lbl { text: qsTr("DAX RX gain"); Layout.preferredWidth: 128 }
                            Slider {
                                id: daxRxSlider
                                Layout.fillWidth: true
                                implicitHeight: 26
                                from: 0; to: 100; stepSize: 1
                                wheelEnabled: false
                                value: win.lnk ? win.lnk.daxRxGain : 50
                                onMoved: win.lnk.daxRxGain = Math.round(value)
                            }
                            Val { text: Math.round(daxRxSlider.value) }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Lbl { text: qsTr("Line out"); Layout.preferredWidth: 128 }
                            Slider {
                                id: loSlider
                                Layout.fillWidth: true
                                implicitHeight: 26
                                from: 0; to: 100; stepSize: 1
                                wheelEnabled: false
                                value: win.rn("lineout_gain", 50)
                                onMoved: win.c.setMixer("lineout", "gain", Math.round(value))
                            }
                            Val { text: Math.round(loSlider.value) }
                            Toggle {
                                on: win.rn("lineout_mute", 0) === 1
                                onToggled: function (v) { win.c.setMixer("lineout", "mute", v ? 1 : 0) }
                            }
                            Lbl { text: qsTr("mute") }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Lbl { text: qsTr("Headphones"); Layout.preferredWidth: 128 }
                            Slider {
                                id: hpSlider
                                Layout.fillWidth: true
                                implicitHeight: 26
                                from: 0; to: 100; stepSize: 1
                                wheelEnabled: false
                                value: win.rn("headphone_gain", 50)
                                onMoved: win.c.setMixer("headphone", "gain", Math.round(value))
                            }
                            Val { text: Math.round(hpSlider.value) }
                            Toggle {
                                on: win.rn("headphone_mute", 0) === 1
                                onToggled: function (v) { win.c.setMixer("headphone", "mute", v ? 1 : 0) }
                            }
                            Lbl { text: qsTr("mute") }
                        }
                    }

                    Card {
                        heading: qsTr("RADIO")
                        GridLayout {
                            columns: 2
                            columnSpacing: 12
                            rowSpacing: 4
                            Layout.fillWidth: true
                            Lbl { text: qsTr("Model") }
                            Text { text: win.info.model || "-"; color: win.cText; font.pixelSize: 12 }
                            Lbl { text: qsTr("Firmware") }
                            Text { text: win.info.firmware || "-"; color: win.cText; font.pixelSize: 12 }
                            Lbl { text: qsTr("Serial") }
                            Text { text: win.info.serial || "-"; color: win.cText; font.pixelSize: 12 }
                            Lbl { text: qsTr("Address") }
                            Text { text: win.info.address || "-"; color: win.cText; font.pixelSize: 12 }
                        }
                    }
                }
            }

            Item { Layout.preferredHeight: 10 }
        }
    }
}
