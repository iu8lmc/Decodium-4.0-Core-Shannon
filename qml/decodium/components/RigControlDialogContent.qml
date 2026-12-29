/* Rig Control Dialog Content - CAT Configuration
 * Radio, port, baud rate and PTT method
 * By IU8LMC
 */
import QtQuick.Templates as DecoTemplates
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    color: "transparent"

    property color primaryBlue:    bridge.themeManager.primaryColor
    property color secondaryCyan:  bridge.themeManager.secondaryColor
    property color accentGreen:    bridge.themeManager.accentColor
    property color textPrimary:    bridge.themeManager.textPrimary
    property color textSecondary:  bridge.themeManager.textSecondary
    property color glassBorder:    bridge.themeManager.glassBorder
    property color errorRed:       "#f44336"

    property var cat: bridge.catManager
    CatSerialOptions { id: serialOptions; controller: cat }
    readonly property bool catConnecting: !!cat && !!cat.connecting
    readonly property bool canCancelCat: catConnecting && typeof cat.disconnectRig === "function"
    readonly property bool networkRig: !!cat && cat.portType === "network"
    readonly property bool serialRig: !!cat && cat.portType === "serial"
    readonly property bool usesDevicePort: serialRig || (!!cat && cat.portType === "usb")

    // Keep Cancel reachable even in the smallest detached window.
    Flickable {
        id: rigViewport
        anchors { left: parent.left; right: parent.right; top: parent.top; bottom: connectionActions.top; margins: 16 }
        contentWidth: width
        contentHeight: rigFields.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
    }

    ColumnLayout {
        id: rigFields
        parent: rigViewport.contentItem
        width: Math.max(0, rigViewport.width - 10)
        spacing: 14

        // ── Status bar ──────────────────────────────────────────
        Rectangle {
            Layout.fillWidth: true
            height: 48
            radius: 8
            color: cat && cat.connected
                   ? Qt.rgba(accentGreen.r, accentGreen.g, accentGreen.b, 0.15)
                   : Qt.rgba(errorRed.r,    errorRed.g,    errorRed.b,    0.12)
            border.color: cat && cat.connected ? accentGreen : errorRed

            RowLayout {
                anchors.fill: parent
                anchors.margins: 12
                spacing: 10

                Rectangle {
                    width: 14; height: 14; radius: 7
                    color: cat && cat.connected ? accentGreen : errorRed
                }
                Text {
                    text: catConnecting ? qsTr("Connecting...") : cat && cat.connected
                          ? qsTr("Connected — %1").arg(cat.rigName) : qsTr("Not connected")
                    font.pixelSize: 13; font.bold: true
                    color: catConnecting ? secondaryCyan : cat && cat.connected ? accentGreen : errorRed
                }
                Item { Layout.fillWidth: true }
                // Frequency + mode when connected
                Text {
                    visible: cat && cat.connected && cat.frequency > 0
                    text: cat ? (cat.frequency / 1e6).toFixed(6) + " MHz  " + cat.mode : ""
                    font.pixelSize: 12; font.family: decodiumMonoFontFamily
                    color: secondaryCyan
                }
            }
        }

        Text {
            id: rigErrorText
            Layout.fillWidth: true
            Layout.preferredWidth: 0
            visible: text.length > 0
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: "#ffb45b"
            font.pixelSize: 12
            text: {
                const error = String(bridge.lastCatError || "").trim()
                if (Qt.platform.os === "windows" && bridge.catBackend === "hamlib" && serialRig
                        && /\b(occupata|busy|in use|access is denied)\b/i.test(error))
                    return error + "\n" + qsTr("Tip: close OmniRig from the Windows tray icon, then press Connect again.")
                return error
            }
            onTextChanged: if (rigErrorText.text.length && rigViewport) rigViewport.contentY = 0
        }

        // ── Configuration grid ──────────────────────────────────
        GridLayout {
            Layout.fillWidth: true
            columns: 2
            rowSpacing: 10
            columnSpacing: 12

            // Row 0 — Rilevamento automatico della radio collegata
            Text { text: qsTr("Auto-detect"); color: textSecondary; font.pixelSize: 12 }
            Button {
                id: detectButton
                Layout.fillWidth: true
                implicitHeight: 34
                text: "🔍  " + qsTr("Detect my radio")
                DecoTemplates.ToolTip.visible: hovered
                DecoTemplates.ToolTip.delay: 500
                DecoTemplates.ToolTip.text: qsTr("Reads what the system already knows: it opens no port and sends no command")
                onClicked: detectResults.detectAndOpen("")
                background: Rectangle {
                    color: detectButton.hovered ? Qt.rgba(accentGreen.r, accentGreen.g, accentGreen.b, 0.18)
                                                : Qt.rgba(1, 1, 1, 0.07)
                    border.color: accentGreen
                    radius: 4
                }
                contentItem: Text {
                    text: detectButton.text
                    color: accentGreen
                    font.pixelSize: 12
                    font.bold: true
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }

            // Row 1 — Radio model
            Text { text: qsTr("Radio"); color: textSecondary; font.pixelSize: 12 }
            DecoComboBox {
                id: rigCombo
                Layout.fillWidth: true
                implicitHeight: 34
                model: cat ? cat.rigList : []
                property string filterText: ""
                property var filteredRigList: {
                    var src = cat ? cat.rigList : []
                    var q = filterText.trim().toLowerCase()
                    if (q.length === 0)
                        return src

                    var terms = q.split(/\s+/)
                    var out = []
                    for (var i = 0; i < src.length; ++i) {
                        var name = String(src[i])
                        var haystack = name.toLowerCase()
                        var match = true
                        for (var t = 0; t < terms.length; ++t) {
                            if (terms[t].length > 0 && haystack.indexOf(terms[t]) < 0) {
                                match = false
                                break
                            }
                        }
                        if (match)
                            out.push(name)
                    }
                    return out
                }
                function chooseRig(name) {
                    if (cat)
                        cat.rigName = name
                    rigComboPopup.close()
                }
                currentIndex: cat ? model.indexOf(cat.rigName) : -1
                onActivated: if (cat) cat.rigName = currentText
                background: Rectangle { color: Qt.rgba(1,1,1,0.05); border.color: glassBorder; radius: 4 }
                contentItem: Text {
                    leftPadding: 8
                    text: rigCombo.currentIndex >= 0 ? rigCombo.displayText : (cat ? cat.rigName : "")
                    color: textPrimary
                    font.pixelSize: 12
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                }
                popup: Popup {
                    id: rigComboPopup
                    width: rigCombo.width
                    height: Math.min(360, 48 + Math.max(34, rigComboPopupList.contentHeight))
                    focus: true
                    onOpened: {
                        rigCombo.filterText = ""
                        rigSearchField.forceActiveFocus()
                    }
                    contentItem: Column {
                        width: rigComboPopup.width
                        spacing: 6

                        DecoTextField {
                            id: rigSearchField
                            x: 8
                            width: parent.width - 16
                            height: 34
                            placeholderText: qsTr("Search radio...")
                            text: rigCombo.filterText
                            selectByMouse: true
                            color: textPrimary
                            placeholderTextColor: textSecondary
                            font.pixelSize: 12
                            leftPadding: 10
                            rightPadding: 10
                            onTextChanged: rigCombo.filterText = text
                            background: Rectangle {
                                color: Qt.rgba(1,1,1,0.05)
                                border.color: glassBorder
                                radius: 4
                            }
                        }

                        ListView {
                            id: rigComboPopupList
                            x: 8
                            width: parent.width - 16
                            height: rigComboPopup.height - rigSearchField.height - 22
                            clip: true
                            model: rigCombo.filteredRigList
                            boundsBehavior: Flickable.StopAtBounds
                            flickableDirection: Flickable.VerticalFlick
                            interactive: true
                            delegate: ItemDelegate {
                                width: rigComboPopupList.width
                                height: 32
                                highlighted: modelData === (cat ? cat.rigName : "")
                                contentItem: Text {
                                    text: modelData
                                    color: parent.highlighted ? secondaryCyan : textPrimary
                                    font.pixelSize: 11
                                    verticalAlignment: Text.AlignVCenter
                                    elide: Text.ElideRight
                                }
                                background: Rectangle {
                                    color: hovered || parent.highlighted ? Qt.rgba(1,1,1,0.09) : Qt.rgba(0,0,0,0.10)
                                }
                                onClicked: rigCombo.chooseRig(modelData)
                            }
                            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AlwaysOn }
                        }
                    }
                    background: Rectangle { color: "#0B111D"; border.color: glassBorder; radius: 4 }
                }
            }

            // Row 2 — network endpoint for HRD/DXLab-style rigs
            Text {
                visible: networkRig
                text: qsTr("Network host")
                color: textSecondary
                font.pixelSize: 12
            }
            DecoTextField {
                id: networkPortField
                visible: networkRig
                Layout.fillWidth: true
                implicitHeight: 34
                text: cat ? cat.networkPort : ""
                placeholderText: cat && cat.rigName === "Ham Radio Deluxe" ? "127.0.0.1:7809" : "host:port"
                selectByMouse: true
                color: textPrimary
                placeholderTextColor: textSecondary
                font.pixelSize: 12
                leftPadding: 8
                rightPadding: 8
                verticalAlignment: TextInput.AlignVCenter
                onEditingFinished: if (cat) cat.networkPort = text.trim()
                background: Rectangle { color: Qt.rgba(1,1,1,0.05); border.color: glassBorder; radius: 4 }
            }

            // Row 3 — COM port
            Text { visible: usesDevicePort; text: serialRig ? qsTr("Serial port") : qsTr("USB port"); color: textSecondary; font.pixelSize: 12 }
            RowLayout {
                visible: usesDevicePort
                Layout.fillWidth: true
                spacing: 6
                DecoComboBox {
                    id: portCombo
                    Layout.fillWidth: true
                    implicitHeight: 34
                    model: serialOptions.ports
                    currentIndex: model.indexOf(serialOptions.savedPort)
                    onActivated: if (cat) cat.serialPort = currentText
                    background: Rectangle { color: Qt.rgba(1,1,1,0.05); border.color: glassBorder; radius: 4 }
                    contentItem: Text { leftPadding: 8; text: serialOptions.savedPort; color: textPrimary; font.pixelSize: 12; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight }
                }
                Button {
                    implicitWidth: 32; implicitHeight: 34
                    text: "↻"
                    font.pixelSize: 16
                    background: Rectangle { color: Qt.rgba(1,1,1,0.07); border.color: glassBorder; radius: 4 }
                    contentItem: Text { text: parent.text; color: secondaryCyan; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                    onClicked: if (cat) cat.refreshPorts()
                    DecoTemplates.ToolTip.visible: hovered; DecoTemplates.ToolTip.text: qsTr("Refresh ports"); DecoTemplates.ToolTip.delay: 500
                }
            }

            // Row 4 — Baud rate
            Text { visible: serialRig; text: qsTr("Baud rate"); color: textSecondary; font.pixelSize: 12 }
            CatBaudCombo {
                id: baudCombo
                visible: serialRig
                Layout.fillWidth: true
                implicitHeight: 34
                controller: cat
                background: Rectangle { color: Qt.rgba(1,1,1,0.05); border.color: glassBorder; radius: 4 }
                contentItem: Text {
                    leftPadding: 8
                    text: baudCombo.displayText
                    color: textPrimary
                    font.pixelSize: 12
                    verticalAlignment: Text.AlignVCenter
                }
            }

            // Row 5 — PTT method
            Text { text: qsTr("PTT method"); color: textSecondary; font.pixelSize: 12 }
            DecoComboBox {
                id: pttCombo
                Layout.fillWidth: true
                implicitHeight: 34
                model: cat && cat.pttMethodList ? cat.pttMethodList : ["CAT", "DTR", "RTS", "VOX"]
                currentIndex: cat ? model.indexOf(cat.pttMethod) : -1
                onActivated: if (cat) cat.pttMethod = currentText
                background: Rectangle { color: Qt.rgba(1,1,1,0.05); border.color: glassBorder; radius: 4 }
                contentItem: Text { leftPadding: 8; text: pttCombo.currentIndex >= 0 ? pttCombo.displayText : (cat ? cat.pttMethod : ""); color: textPrimary; font.pixelSize: 12; verticalAlignment: Text.AlignVCenter }
            }
        }

        // ── Auto-options ─────────────────────────────────────────
        RowLayout {
            Layout.fillWidth: true
            spacing: 20

            CheckBox {
                text: qsTr("Auto-connect on startup")
                font.pixelSize: 11
                checked: cat ? cat.catAutoConnect : false
                onCheckedChanged: if (cat) cat.catAutoConnect = checked
                contentItem: Text { leftPadding: 26; text: parent.text; color: textSecondary; font.pixelSize: 11; verticalAlignment: Text.AlignVCenter }
                indicator: Rectangle {
                    implicitWidth: 18; implicitHeight: 18; radius: 3
                    x: parent.leftPadding; y: (parent.height - height) / 2
                    border.color: glassBorder
                    color: parent.checked ? accentGreen : Qt.rgba(1,1,1,0.05)
                    Text { visible: parent.parent.checked; text: "✓"; anchors.centerIn: parent; color: "#000"; font.pixelSize: 12; font.bold: true }
                }
            }

            CheckBox {
                text: qsTr("Auto-start audio")
                font.pixelSize: 11
                checked: cat ? cat.audioAutoStart : false
                onCheckedChanged: if (cat) cat.audioAutoStart = checked
                contentItem: Text { leftPadding: 26; text: parent.text; color: textSecondary; font.pixelSize: 11; verticalAlignment: Text.AlignVCenter }
                indicator: Rectangle {
                    implicitWidth: 18; implicitHeight: 18; radius: 3
                    x: parent.leftPadding; y: (parent.height - height) / 2
                    border.color: glassBorder
                    color: parent.checked ? accentGreen : Qt.rgba(1,1,1,0.05)
                    Text { visible: parent.parent.checked; text: "✓"; anchors.centerIn: parent; color: "#000"; font.pixelSize: 12; font.bold: true }
                }
            }
        }

        CatSerialDefaults {
            controller: cat
            textColor: textSecondary
            accent: secondaryCyan
        }
    }

    // ── Connect / Disconnect buttons ─────────────────────────
    RowLayout {
        id: connectionActions
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 16 }
        spacing: 10

        Button {
            Layout.fillWidth: true
            implicitHeight: 42
            text: qsTr("Save")
            background: Rectangle { radius: 6; color: Qt.rgba(1,1,1,0.07); border.color: glassBorder }
            contentItem: Text { text: parent.text; font.pixelSize: 13; font.bold: true; color: textSecondary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
            onClicked: if (cat) cat.saveSettings()
        }

        Button {
            id: connectButton
            Layout.fillWidth: true
            implicitHeight: 42
            enabled: !!cat && !cat.connected && !catConnecting
            text: qsTr("Connect")
            background: Rectangle {
                radius: 6
                gradient: Gradient {
                    GradientStop { position: 0.0; color: connectButton.enabled ? primaryBlue : Qt.rgba(0.3,0.3,0.3,0.5) }
                    GradientStop { position: 1.0; color: connectButton.enabled ? secondaryCyan : Qt.rgba(0.3,0.3,0.3,0.5) }
                }
            }
            contentItem: Text { text: parent.text; font.pixelSize: 13; font.bold: true; color: textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
            onClicked: if (cat) cat.connectRig()
        }

        Button {
            Layout.fillWidth: true
            implicitHeight: 42
            enabled: canCancelCat || (!!cat && cat.connected)
            text: canCancelCat ? qsTr("Cancel") : qsTr("Disconnect")
            background: Rectangle {
                radius: 6
                color: parent.enabled ? Qt.rgba(errorRed.r, errorRed.g, errorRed.b, 0.25) : Qt.rgba(0.3,0.3,0.3,0.3)
                border.color: parent.enabled ? errorRed : glassBorder
            }
            contentItem: Text { text: parent.text; font.pixelSize: 13; font.bold: true; color: parent.enabled ? errorRed : textSecondary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
            onClicked: if (cat) cat.disconnectRig()
        }
    }

    // Esito del rilevamento automatico. E' un Popup, non un Item: non entra
    // nel layout del pannello.
    RigDetectResults { id: detectResults }
}
