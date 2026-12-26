/* FlexRadioWindow - un FlexRadio come radio di Decodium, senza SmartSDR CAT ne' DAX.
 *
 * Il controllo passa dall'API SmartSDR in rete (TCP 4992), l'audio dai flussi
 * DAX VITA-49 (UDP). Le radio in rete si annunciano da sole; per una radio in
 * un'altra sottorete si scrive l'indirizzo. Con SmartSDR aperto Decodium si
 * lega alla sua stazione e usa la sua slice; senza, apre una slice sua.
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
    readonly property bool useRemote: !!(eng && eng.flexUseRemote)
    readonly property bool linked: !!(lnk && lnk.linked)
    readonly property bool connected: !!(lnk && lnk.connected)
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

    Material.theme: tm && tm.isLightTheme ? Material.Light : Material.Dark
    Material.accent: cAccent
    Material.foreground: cText

    title: qsTr("FlexRadio - native network connection")
    width: 580
    height: 680
    minimumWidth: 480
    minimumHeight: 460
    color: transparentCorners ? "transparent" : glassSurfaceColor

    property var diag: ({})
    readonly property var radios: lnk ? lnk.radios : []

    onVisibleChanged: {
        if (visible && lnk) {
            lnk.startDiscovery()
            if (addressField.text.length === 0)
                addressField.text = lnk.lastAddress
        }
    }

    Timer {
        interval: 1000
        repeat: true
        running: win.visible && win.connected
        onTriggered: win.diag = win.lnk ? win.lnk.diagnostics() : ({})
    }

    component Lbl: Text {
        color: win.cDim
        font.pixelSize: 11
    }
    component Val: Text {
        color: win.cText
        font.pixelSize: 12
        Layout.fillWidth: true
        elide: Text.ElideRight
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
        signal clicked()
        implicitWidth: btnTxt.implicitWidth + 22
        implicitHeight: 28
        radius: 5
        opacity: btn.live ? 1.0 : 0.4
        color: btnMA.containsMouse && btn.live
               ? Qt.rgba(win.cAccent.r, win.cAccent.g, win.cAccent.b, 0.16) : "transparent"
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
    component Panel: Rectangle {
        id: pan
        property string heading: ""
        default property alias content: body.data
        Layout.fillWidth: true
        Layout.leftMargin: 14
        Layout.rightMargin: 14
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
                text: pan.heading
                color: win.cAccent
                font.pixelSize: 10
                font.bold: true
                font.letterSpacing: 1.4
            }
            ColumnLayout { id: body; Layout.fillWidth: true; spacing: 6 }
        }
    }

    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        ColumnLayout {
            width: parent.width
            spacing: 12

            Item { Layout.preferredHeight: 2 }

            Panel {
                heading: qsTr("RADIOS ON THE NETWORK")
                Text {
                    Layout.fillWidth: true
                    visible: win.radios.length === 0
                    wrapMode: Text.Wrap
                    color: win.cDim
                    font.pixelSize: 11
                    text: qsTr("Listening for FlexRadio announcements (UDP 4992)... A radio on another subnet does not reach here: write its address below.")
                }
                Repeater {
                    model: win.radios
                    delegate: Rectangle {
                        required property var modelData
                        Layout.fillWidth: true
                        implicitHeight: 44
                        radius: 5
                        color: rMA.containsMouse ? Qt.rgba(win.cAccent.r, win.cAccent.g, win.cAccent.b, 0.12) : "transparent"
                        border.width: 1
                        border.color: win.lnk && modelData.address === win.lnk.peerAddress && win.connected ? win.cAccent : win.cBorder
                        ColumnLayout {
                            anchors { fill: parent; leftMargin: 10; rightMargin: 10; topMargin: 4; bottomMargin: 4 }
                            spacing: 1
                            RowLayout {
                                Layout.fillWidth: true
                                Text { text: modelData.name; color: win.cText; font.pixelSize: 12; font.bold: true; Layout.fillWidth: true; elide: Text.ElideRight }
                                Text { text: modelData.model + "  " + modelData.address; color: win.cDim; font.pixelSize: 10 }
                            }
                            Text {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                color: win.cDim
                                font.pixelSize: 10
                                text: (modelData.guiClients.length > 0 ? qsTr("In use by: %1").arg(modelData.guiClients) : qsTr("Free"))
                                      + "   " + qsTr("firmware %1").arg(modelData.version)
                            }
                        }
                        MouseArea {
                            id: rMA
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: win.lnk.connectToSerial(modelData.serial)
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Lbl { text: qsTr("Address") }
                    Field {
                        id: addressField
                        // Lo stile Material fa salire il suggerimento sopra il
                        // testo scritto: lo si mostra solo a campo vuoto.
                        placeholderText: text.length === 0 ? "192.168.1.50" : ""
                        onAccepted: win.lnk.connectToAddress(text)
                    }
                    Btn {
                        label: qsTr("Connect")
                        live: addressField.text.length > 0
                        onClicked: win.lnk.connectToAddress(addressField.text)
                    }
                }
            }

            Panel {
                heading: qsTr("SLICE AND DAX")
                GridLayout {
                    columns: 2
                    columnSpacing: 12
                    rowSpacing: 6
                    Layout.fillWidth: true
                    Lbl { text: qsTr("Slice") }
                    DecoComboBox {
                        id: sliceBox
                        Layout.fillWidth: true
                        font.pixelSize: 12
                        // La rotella fa scorrere la finestra, non cambia la scelta.
                        wheelEnabled: false
                        model: [qsTr("Automatic (active slice)"), "A", "B", "C", "D", "E", "F", "G", "H"]
                        currentIndex: win.lnk && win.lnk.preferredSlice.length === 1
                                      ? Math.max(0, "ABCDEFGH".indexOf(win.lnk.preferredSlice) + 1) : 0
                        onActivated: function (i) {
                            win.lnk.preferredSlice = i === 0 ? "" : "ABCDEFGH".charAt(i - 1)
                        }
                    }
                    Lbl { text: qsTr("DAX channel") }
                    DecoComboBox {
                        Layout.fillWidth: true
                        font.pixelSize: 12
                        // La rotella fa scorrere la finestra, non cambia la scelta.
                        wheelEnabled: false
                        model: ["1", "2", "3", "4", "5", "6", "7", "8"]
                        currentIndex: win.lnk ? win.lnk.daxChannel - 1 : 0
                        onActivated: function (i) { win.lnk.daxChannel = i + 1 }
                    }
                    Lbl { text: qsTr("DAX RX gain") }
                    RowLayout {
                        Layout.fillWidth: true
                        Slider {
                            id: gainSlider
                            Layout.fillWidth: true
                            from: 0; to: 100; stepSize: 1
                            wheelEnabled: false
                            value: win.lnk ? win.lnk.daxRxGain : 50
                            onMoved: win.lnk.daxRxGain = Math.round(value)
                        }
                        Text { text: Math.round(gainSlider.value); color: win.cText; font.pixelSize: 11 }
                    }
                    Lbl { text: qsTr("DAX TX gain") }
                    RowLayout {
                        Layout.fillWidth: true
                        Slider {
                            id: txGainSlider
                            Layout.fillWidth: true
                            from: 0; to: 100; stepSize: 1
                            wheelEnabled: false
                            value: win.lnk ? win.lnk.daxTxGain : 50
                            onMoved: win.lnk.daxTxGain = Math.round(value)
                        }
                        Text { text: Math.round(txGainSlider.value); color: win.cText; font.pixelSize: 11 }
                    }
                }
                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: win.cDim
                    font.pixelSize: 11
                    text: qsTr("If the slice already has a DAX channel in SmartSDR, Decodium follows it. The transmit audio source of the radio is set to DAX while connected and put back when you disconnect.")
                }
                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: win.cDim
                    font.pixelSize: 11
                    text: qsTr("The DAX TX gain sets the level of the transmit audio sent to the radio (100 = full scale). Too high and the ALC of the radio compresses the signal and splatters; lower it until the ALC barely moves.")
                }
            }

            Panel {
                heading: qsTr("LINK")
                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: win.linked && win.lnk.audioFlowing ? win.cOk : win.cWarn
                    font.pixelSize: 12
                    font.bold: true
                    text: win.lnk ? win.lnk.status : ""
                }
                // Un problema da risolvere fuori da Decodium (un altro
                // programma DAX sulla radio).
                Text {
                    Layout.fillWidth: true
                    visible: text.length > 0
                    wrapMode: Text.Wrap
                    color: win.cWarn
                    font.pixelSize: 11
                    text: win.lnk ? win.lnk.warning : ""
                }
                GridLayout {
                    columns: 2
                    columnSpacing: 12
                    rowSpacing: 4
                    visible: win.connected
                    Lbl { text: qsTr("Radio") }
                    Val { text: win.lnk ? win.lnk.rigLabel : "" }
                    Lbl { text: qsTr("Shared with") }
                    Val { text: win.lnk && win.lnk.boundStation.length > 0 ? win.lnk.boundStation : qsTr("nobody (own GUI client)") }
                    Lbl { text: qsTr("Frequency") }
                    Val {
                        text: win.lnk && win.lnk.frequencyHz > 0
                              ? (win.lnk.frequencyHz / 1e6).toFixed(6) + " MHz   " + win.lnk.modeName : "-"
                    }
                    Lbl { text: qsTr("S-meter") }
                    Val { text: win.lnk ? Math.round(win.lnk.sMeterDbm) + " dBm" : "" }
                    Lbl { text: qsTr("Audio") }
                    Val {
                        text: qsTr("%1 packets received, %2 lost, %3 sent")
                              .arg(win.diag.packetsReceived || 0).arg(win.diag.packetsLost || 0)
                              .arg(win.diag.packetsSent || 0)
                    }
                    Lbl { text: qsTr("Transmit") }
                    Val {
                        color: win.lnk && win.lnk.canTransmit ? win.cOk : win.cDim
                        text: win.lnk && win.lnk.canTransmit ? (win.lnk.ptt ? qsTr("ON AIR") : qsTr("ready (DAX)"))
                                                            : qsTr("no DAX transmit stream")
                    }
                }
                RowLayout {
                    spacing: 8
                    Btn {
                        label: qsTr("Controls...")
                        live: win.linked
                        onClicked: { if (typeof mainWindow !== 'undefined' && mainWindow.openFlexControlWindow) mainWindow.openFlexControlWindow() }
                    }
                    Btn {
                        label: qsTr("Disconnect")
                        danger: true
                        live: win.connected
                        onClicked: {
                            if (win.useRemote) win.eng.setFlexUseRemote(false)
                            win.lnk.disconnectFromRadio()
                        }
                    }
                }
                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.WrapAnywhere
                    color: win.cDim
                    font.pixelSize: 10
                    text: qsTr("Logs of the dialogue with the radio (all the decodium-flex*.log files): %1").arg(win.lnk ? win.lnk.tracePath : "")
                }
            }

            Panel {
                heading: qsTr("USE AS MY RADIO")
                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: win.cDim
                    font.pixelSize: 11
                    text: qsTr("Decodium decodes the DAX audio of the slice and drives its frequency, mode and PTT through the SmartSDR API, instead of the local sound card and CAT. Turning it off brings the local ones back.")
                }
                Btn {
                    label: win.useRemote ? qsTr("Stop using the FlexRadio") : qsTr("Use the FlexRadio")
                    danger: win.useRemote
                    live: win.useRemote || win.linked
                    onClicked: win.eng.setFlexUseRemote(!win.useRemote)
                }
                CheckBox {
                    id: listenBox
                    text: qsTr("Listen to the radio (RX audio)")
                    enabled: win.useRemote
                    checked: !!(win.eng && win.eng.decoPortMonitor)
                    onToggled: win.eng.setDecoPortMonitor(checked)
                    contentItem: Text {
                        text: listenBox.text
                        color: win.cText
                        font.pixelSize: 11
                        leftPadding: listenBox.indicator.width + 6
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }

            Item { Layout.preferredHeight: 10 }
        }
    }
}
