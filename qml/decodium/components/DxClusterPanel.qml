/* Decodium DX Cluster Panel
 * Shows live TCP DX Cluster spots.
 * Double-click a spot to QSY.
 */

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root
    signal closeRequested()
    signal positionCommitted()

    // La lista usa il modello C++ degli spot (bridge.dxCluster.spotModel): uno
    // spot nuovo aggiunge una riga e il piu' vecchio la toglie, senza rifare le
    // altre. Prima il modello era bridge.dxCluster.spots, cioe' l'intero elenco
    // ricopiato in JavaScript e ricostruito da capo a ogni gruppo di spot, in
    // ognuna delle due copie del pannello (incassata e staccata) anche a pannello
    // chiuso: 100-180 ms di thread dell'interfaccia ogni volta, barra a scatti e
    // campioni audio persi durante i pile-up.
    readonly property var spotModel: bridge.dxCluster ? bridge.dxCluster.spotModel : null
    readonly property bool onlineServicesPaused: !!(bridge && bridge.offlineMode)
    readonly property var calendarBridge: bridge

    DxCalendar {
        id: dxCalendar
        bridge: root.calendarBridge
        panelColor: root.bgDeep
        textColor: root.textPrimary
        mutedColor: root.textSecondary
        accentColor: root.secondaryCyan
    }

    // 1.0.343 — se incassato in un layout (DX-Pedition SplitView): disabilita
    // drag header + resize grip (il grip scriveva saveGeometry corrompendo il
    // pannello Cluster floating classico). La cella SplitView lo dimensiona.
    property bool embedded: false

    property color bgDeep:        bridge.themeManager.bgDeep
    property color secondaryCyan: bridge.themeManager.secondaryColor
    property color accentGreen:   bridge.themeManager.accentColor
    property color textPrimary:   bridge.themeManager.textPrimary
    property color textSecondary: bridge.themeManager.textSecondary
    property color glassBorder:   bridge.themeManager.glassBorder
    property color warningOrange: bridge.themeManager.warningColor
    readonly property bool glassSurfaceEnabled: !root.embedded && bridge.themeManager
                                                && bridge.themeManager.isGlassTheme
                                                && bridge.themeManager.glassTransparencySupported

    // The window shell can be transparent while this panel is still opaque.
    // Keep the content surface translucent as well, otherwise DX Cluster
    // visually masks the spectrum behind it.
    color:         root.embedded
                   ? root.bgDeep
                   : root.glassSurfaceEnabled
                   ? Qt.rgba(bridge.themeManager.panelColor.r,
                             bridge.themeManager.panelColor.g,
                             bridge.themeManager.panelColor.b, 0.30)
                   : Qt.rgba(bgDeep.r, bgDeep.g, bgDeep.b, 0.93)
    border.color:  glassBorder
    border.width:  1
    radius:        8
    property int minPanelWidth: 500
    property int minPanelHeight: 300

    width:         Math.max(minPanelWidth, Number(bridge.getSetting("uiDxClusterPanelWidth", 560)))
    height:        Math.max(minPanelHeight, Number(bridge.getSetting("uiDxClusterPanelHeight", 360)))

    function saveGeometry() {
        bridge.setSetting("uiDxClusterPanelWidth", Math.round(width))
        bridge.setSetting("uiDxClusterPanelHeight", Math.round(height))
    }

    // Header
    Rectangle {
        id: header
        width: parent.width; height: 34
        color: Qt.rgba(secondaryCyan.r, secondaryCyan.g, secondaryCyan.b, 0.12)
        radius: 8
        // Square off the bottom corners.
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 8; color: parent.color }

        MouseArea {
            anchors.fill: parent
            enabled: !root.embedded
            drag.target: root
            drag.axis: Drag.XAndYAxis
            drag.minimumX: 0
            drag.maximumX: root.parent ? root.parent.width - root.width : root.x
            drag.minimumY: 0
            drag.maximumY: root.parent ? root.parent.height - 50 : root.y
            hoverEnabled: true
            cursorShape: drag.active ? Qt.ClosedHandCursor : Qt.OpenHandCursor
            onPressed: root.z = 250
            onReleased: root.positionCommitted()
        }

        RowLayout {
            anchors { fill: parent; leftMargin: 10; rightMargin: 6 }
            spacing: 6

            Rectangle {
                Layout.preferredWidth: 8; Layout.preferredHeight: 8; radius: 4
                color: root.onlineServicesPaused ? root.warningOrange
                      : bridge.dxCluster && bridge.dxCluster.connected ? "#00e676" : "#ef5350"
            }
            Text {
                text: qsTr("DX Cluster")
                color: secondaryCyan; font.bold: true; font.pixelSize: 12
            }
            Text {
                visible: root.width >= 480
                text: root.onlineServicesPaused
                      ? qsTr("online services paused")
                      : bridge.dxCluster && bridge.dxCluster.connected
                      ? "● " + bridge.dxCluster.host
                      : "disconnected"
                color: root.onlineServicesPaused ? root.warningOrange : textSecondary; font.pixelSize: 10
            }
            Item { Layout.fillWidth: true }

            Text {
                visible: root.width >= 480
                text: (root.spotModel ? root.spotModel.count : 0) + " spot"
                color: textSecondary; font.pixelSize: 10
            }

            Button {
                id: calendarButton
                objectName: "openDxCalendar"
                Layout.preferredWidth: 105
                Layout.preferredHeight: 24
                Layout.minimumHeight: 24
                Layout.maximumHeight: 24
                padding: 0
                topInset: 0
                bottomInset: 0
                text: qsTr("DX calendar")
                contentItem: Text {
                    objectName: "dxCalendarButtonLabel"
                    text: calendarButton.text
                    color: root.secondaryCyan
                    font.pixelSize: 11
                    font.bold: true
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                background: Rectangle {
                    radius: 4
                    color: root.bgDeep
                    border.color: root.secondaryCyan
                    border.width: 1
                }
                onClicked: dxCalendar.open()
            }

            Rectangle {
                Layout.preferredWidth: root.onlineServicesPaused ? 112 : 86
                Layout.preferredHeight: 22
                radius: 4
                color: connMouse.containsMouse
                       ? Qt.rgba(secondaryCyan.r, secondaryCyan.g, secondaryCyan.b, 0.35)
                       : Qt.rgba(secondaryCyan.r, secondaryCyan.g, secondaryCyan.b, 0.15)
                border.color: secondaryCyan; border.width: 1
                MouseArea {
                    id: connMouse; anchors.fill: parent; hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        if (!bridge.dxCluster) return
                        if (root.onlineServicesPaused)
                            bridge.resumeOnlineServices()
                        if (bridge.dxCluster.connected)
                            bridge.disconnectDxCluster()
                        else
                            bridge.connectDxCluster()
                    }
                }
                Text {
                    anchors.centerIn: parent
                    text: root.onlineServicesPaused ? qsTr("Go online")
                          : bridge.dxCluster && bridge.dxCluster.connected ? qsTr("Disconnect") : qsTr("Connect")
                    color: secondaryCyan; font.pixelSize: 10
                    elide: Text.ElideRight
                }
            }

            Rectangle {
                width: 22; height: 22; radius: 4
                color: closeMouse.containsMouse ? Qt.rgba(1, 0.2, 0.2, 0.4) : "transparent"
                MouseArea {
                    id: closeMouse; anchors.fill: parent; hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.closeRequested()
                }
                Text { anchors.centerIn: parent; text: "✕"; color: textSecondary; font.pixelSize: 11 }
            }
        }
    }

    Rectangle {
        id: offlineNotice
        anchors.top: header.bottom
        width: parent.width
        height: root.onlineServicesPaused ? 28 : 0
        visible: height > 0
        clip: true
        color: Qt.rgba(root.warningOrange.r, root.warningOrange.g, root.warningOrange.b, 0.14)
        border.color: Qt.rgba(root.warningOrange.r, root.warningOrange.g, root.warningOrange.b, 0.48)
        border.width: 1

        Text {
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 8
            verticalAlignment: Text.AlignVCenter
            text: qsTr("Online services are paused locally; this is not a Windows Internet-status check. Click Go online to resume Cluster and updates.")
            color: root.warningOrange
            font.pixelSize: 10
            elide: Text.ElideRight
        }
    }

    // Table headers
    Rectangle {
        id: colHeader
        anchors.top: offlineNotice.bottom
        width: parent.width; height: 22
        color: Qt.rgba(0, 0, 0, 0.25)

        Row {
            anchors { fill: parent; leftMargin: 6 }
            spacing: 0
            Text { width: 46;  text: qsTr("Time");     color: textSecondary; font.pixelSize: 10; font.bold: true }
            Text { width: 76;  text: qsTr("DX Call");  color: textSecondary; font.pixelSize: 10; font.bold: true }
            Text { width: 70;  text: qsTr("Freq");     color: textSecondary; font.pixelSize: 10; font.bold: true }
            Text { width: 44;  text: qsTr("Band");     color: textSecondary; font.pixelSize: 10; font.bold: true }
            Text { width: 48;  text: qsTr("Mode");     color: textSecondary; font.pixelSize: 10; font.bold: true }
            Text { width: 70;  text: qsTr("Spotter");  color: textSecondary; font.pixelSize: 10; font.bold: true }
            Text { Layout.fillWidth: true; text: qsTr("Info"); color: textSecondary; font.pixelSize: 10; font.bold: true }
        }
    }

    // Spot list
    ListView {
        id: spotList
        anchors {
            top:    colHeader.bottom
            left:   parent.left
            right:  parent.right
            bottom: filterRow.top
            margins: 1
        }
        clip: true
        model: root.spotModel

        onCountChanged: if (count > 0) positionViewAtEnd()
        // A elenco pieno ogni spot nuovo toglie il piu' vecchio e il conteggio
        // non cambia: si scende in fondo a ogni riga inserita.
        Connections {
            target: root.spotModel
            function onRowsInserted() { spotList.positionViewAtEnd() }
        }

        delegate: Rectangle {
            width:  spotList.width
            // Mentre una riga viene tolta il delegato rivaluta i binding con
            // modelData gia' indefinito: si legge da qui, mai indefinito.
            readonly property var spot: modelData || ({})
            // Il filtro per modo nasconde la riga invece di ricostruire la lista.
            readonly property bool shown: (root.modeFilter === "" || spot["mode"] === root.modeFilter)
                                          && (!root.sotaOnly || !!spot["sotaRef"])
            visible: shown
            height: shown ? 22 : 0
            color: {
                if (rowMouse.containsMouse)
                    return Qt.rgba(secondaryCyan.r, secondaryCyan.g, secondaryCyan.b, 0.18)
                if (spot["sotaRef"])
                    return Qt.rgba(1, 0.65, 0.15, 0.14)
                var md = spot["mode"] || ""
                if (md === "FT8" || md === "FT4" || md === "FT2")
                    return Qt.rgba(0, 0.9, 0.5, 0.07)
                return index % 2 === 0 ? Qt.rgba(0,0,0,0.05) : Qt.rgba(0,0,0,0)
            }
            radius: 2

            MouseArea {
                id: rowMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor

                onDoubleClicked: {
                    var freqKhz = spot["frequency"] || 0
                    if (freqKhz > 0) {
                        var mode = spot["mode"] || ""
                        bridge.qsyTo(freqKhz * 1000.0, mode)
                    }
                }

                onClicked: {
                    var call = spot["dxCall"] || ""
                    if (call.length > 0) bridge.dxCall = call
                }
            }

            Row {
                anchors { fill: parent; leftMargin: 6 }
                spacing: 0

                Text {
                    width: 46
                    text: spot["time"] || ""
                    color: textSecondary; font.pixelSize: 10
                    elide: Text.ElideRight
                }
                Text {
                    width: 76
                    text: spot["dxCall"] || ""
                    color: accentGreen; font.pixelSize: 11; font.bold: true
                    elide: Text.ElideRight
                }
                Text {
                    width: 70
                    text: {
                        var f = spot["frequency"] || 0
                        return f > 0 ? f.toFixed(1) + " kHz" : ""
                    }
                    color: textPrimary; font.pixelSize: 10
                    elide: Text.ElideRight
                }
                Text {
                    width: 44
                    text: spot["band"] || ""
                    color: secondaryCyan; font.pixelSize: 10
                }
                Rectangle {
                    width: 48; height: 18; radius: 3
                    anchors.verticalCenter: parent.verticalCenter
                    color: {
                        var md = spot["mode"] || ""
                        if (md === "FT8") return Qt.rgba(0, 0.7, 1, 0.25)
                        if (md === "FT4") return Qt.rgba(0, 1, 0.6, 0.2)
                        if (md === "FT2") return Qt.rgba(1, 0.6, 0, 0.22)
                        if (md === "CW")  return Qt.rgba(1, 1, 0, 0.2)
                        if (md === "SSB") return Qt.rgba(0.8, 0.2, 0.8, 0.2)
                        return Qt.rgba(0.5, 0.5, 0.5, 0.15)
                    }
                    Text {
                        anchors.centerIn: parent
                        text: spot["mode"] || "?"
                        color: textPrimary; font.pixelSize: 9; font.bold: true
                    }
                }
                Text {
                    width: 70
                    text: spot["spotter"] || ""
                    color: textSecondary; font.pixelSize: 10
                    leftPadding: 4
                    elide: Text.ElideRight
                }
                Text {
                    width: Math.max(90, spotList.width - 358)
                    text: spot["comment"] || ""
                    color: textSecondary; font.pixelSize: 10
                    elide: Text.ElideRight
                }
            }

            ToolTip {
                id: spotTooltip
                visible: rowMouse.containsMouse
                delay: 500
                text: {
                    var c = (modelData && spot["dxCall"]) ? spot["dxCall"] : ""
                    var f = (modelData && spot["frequency"]) ? spot["frequency"] : 0
                    var sp = (modelData && spot["spotter"]) ? spot["spotter"] : ""
                    var summit = spot["sotaRef"] ? "\nSOTA: " + spot["sotaRef"] : ""
                    return c + " - " + f.toFixed(1) + " kHz\nSpotter: " + sp + summit +
                           "\nClick: set DX call\nDouble-click: QSY"
                }
                contentItem: Text {
                    text: spotTooltip.text || ""
                    color: "#ffffff"
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                }
                background: Rectangle {
                    color: root.glassTheme && root.glassTransparencySupported
                           ? Qt.rgba(root.bridge.themeManager.panelColor.r,
                                     root.bridge.themeManager.panelColor.g,
                                     root.bridge.themeManager.panelColor.b, 0.48)
                           : Qt.rgba(bgDeep.r, bgDeep.g, bgDeep.b, 0.95)
                    border.color: secondaryCyan; radius: 4
                }
            }
        }

        ScrollBar.vertical: ScrollBar {
            policy: ScrollBar.AsNeeded
            contentItem: Rectangle { radius: 2; color: Qt.rgba(secondaryCyan.r, secondaryCyan.g, secondaryCyan.b, 0.5) }
        }
    }

    // Bottom filter bar
    Rectangle {
        id: filterRow
        anchors { bottom: parent.bottom; left: parent.left; right: parent.right }
        height: 34
        color: Qt.rgba(0, 0, 0, 0.2)
        radius: 8
        // Square off the top corners.
        Rectangle { anchors.top: parent.top; width: parent.width; height: 8; color: parent.color }

        RowLayout {
            anchors { fill: parent; leftMargin: 8; rightMargin: 8 }
            spacing: 8

            Text { text: qsTr("Filter:"); color: textSecondary; font.pixelSize: 10 }

            Repeater {
                model: ["All", "FT8", "FT4", "FT2", "CW", "SSB"]
                delegate: Rectangle {
                    width: 34; height: 20; radius: 3
                    property bool active: modelData === "All" ? root.modeFilter === "" : root.modeFilter === modelData
                    color: active
                           ? Qt.rgba(secondaryCyan.r, secondaryCyan.g, secondaryCyan.b, 0.4)
                           : Qt.rgba(secondaryCyan.r, secondaryCyan.g, secondaryCyan.b, 0.1)
                    border.color: secondaryCyan; border.width: active ? 1 : 0
                    MouseArea {
                        anchors.fill: parent; hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.modeFilter = modelData === "All" ? "" : modelData
                    }
                    Text { anchors.centerIn: parent; text: modelData; color: textPrimary; font.pixelSize: 9 }
                }
            }

            CheckBox {
                text: "SOTA"
                checked: root.sotaOnly
                onToggled: root.sotaOnly = checked
                font.pixelSize: 10
            }

            Item { Layout.fillWidth: true }

            Rectangle {
                width: 60; height: 22; radius: 4
                color: clearMouse.containsMouse ? Qt.rgba(1,0.3,0.3,0.3) : Qt.rgba(0.5,0.5,0.5,0.1)
                border.color: Qt.rgba(1,0.4,0.4,0.5); border.width: 1
                MouseArea {
                    id: clearMouse; anchors.fill: parent; hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: if (bridge.dxCluster) bridge.dxCluster.clearSpots()
                }
                Text { anchors.centerIn: parent; text: qsTr("Clear"); color: textSecondary; font.pixelSize: 10 }
            }
        }
    }

    Rectangle {
        id: resizeHandle
        visible: !root.embedded
        enabled: !root.embedded
        width: 18
        height: 18
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 2
        radius: 3
        color: resizeHover.hovered || resizeDrag.active
               ? Qt.rgba(secondaryCyan.r, secondaryCyan.g, secondaryCyan.b, 0.18)
               : "transparent"
        border.color: resizeHover.hovered || resizeDrag.active ? secondaryCyan : "transparent"
        border.width: 1
        z: 20

        HoverHandler { id: resizeHover }
        DragHandler {
            id: resizeDrag
            target: null
            property real startWidth: 0
            property real startHeight: 0
            onActiveChanged: {
                if (active) {
                    startWidth = root.width
                    startHeight = root.height
                    root.z = 250
                } else {
                    root.saveGeometry()
                }
            }
            onTranslationChanged: {
                if (!active)
                    return
                root.width = Math.max(root.minPanelWidth, startWidth + translation.x)
                root.height = Math.max(root.minPanelHeight, startHeight + translation.y)
            }
        }
        Text {
            anchors.centerIn: parent
            text: "/"
            rotation: -45
            color: textSecondary
            font.pixelSize: 13
        }
    }

    property string modeFilter: ""
    property bool sotaOnly: false
}
