pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Templates as T

Item {
    id: root
    required property var panel
    readonly property bool popupOpen: menu.visible
    readonly property var tabs: [
        [0, qsTr("Chat"), "chat"], [5, qsTr("Mail"), "mail"],
        [2, qsTr("Send file"), "file"], [11, qsTr("Received"), "rx"],
        [4, qsTr("Broadcast"), "broadcast"], [3, qsTr("BBS"), "bbs"],
        [1, qsTr("Forms"), "form"], [7, qsTr("Contacts"), "person"],
        [12, qsTr("Logbook"), "log"], [10, qsTr("Statistics"), "stats"],
        [6, qsTr("Station setup"), "controls"], [9, qsTr("Paths"), "path"],
        [15, qsTr("Frequencies"), "wave"], [17, qsTr("Satellite"), "sat"],
        [8, qsTr("Cluster"), "station"], [14, qsTr("Presets"), "chat"],
        [13, qsTr("Database"), "db"], [16, qsTr("Blocked calls"), "block"]
    ]
    readonly property int count: Math.min(10, Math.max(1, Math.floor((width - 124) / 116)))
    readonly property var selected: tabs.find(function(t) { return t[0] === panel.toolPageIndex })
    readonly property bool secondary: tabs.indexOf(selected) >= count
    implicitHeight: panel.roomy ? 44 : 36

    Connections {
        target: root.panel
        function onPoppedOutChanged() { menu.close() }
    }

    function unread(page) {
        if (page === 11) return panel.receivedFileUnreadCount
        if (page === 3) return panel.bulletinUnreadCount
        if (page === 5 && panel.ft2LinkAdapter) return panel.ft2LinkAdapter.mailboxUnreadCount
        return 0
    }

    component Tab: T.Button {
        id: tab
        required property var entry
        property bool inMenu: false
        property bool more: false
        readonly property int page: entry[0]
        readonly property bool current: more ? root.secondary : page === root.panel.toolPageIndex
        readonly property bool marked: more
            ? root.tabs.slice(root.count).some(function(t) { return root.unread(t[0]) > 0 })
            : root.unread(page) > 0
        objectName: more ? "ft2Tools" : "ft2Page" + page
        implicitHeight: root.height
        implicitWidth: more ? 124 : 116
        text: entry[1]
        Accessible.name: text + (marked ? qsTr(", unread") : "")
        hoverEnabled: true
        onClicked: {
            if (more) {
                menu.open()
            } else {
                menu.close()
                root.panel.openToolPage(page)
            }
        }
        background: Rectangle {
            radius: 5
            color: tab.current ? "#103846" : (tab.hovered ? "#1b3144" : "transparent")
            border.color: tab.visualFocus ? root.panel.cyan : "transparent"
            Rectangle {
                visible: tab.current && !tab.inMenu
                anchors.bottom: parent.bottom
                width: parent.width
                height: 2
                color: root.panel.cyan
            }
        }
        contentItem: RowLayout {
            spacing: 6
            FT2LinkIcon {
                name: tab.entry[2]
                ink: title.color
                Layout.leftMargin: tab.inMenu ? 12 : 9
            }
            Text {
                id: title
                Layout.fillWidth: true
                Layout.rightMargin: tab.marked ? 0 : 4
                elide: Text.ElideRight
                font.pixelSize: root.panel.roomy ? 14 : 13
                font.weight: Font.DemiBold
                color: tab.current ? root.panel.cyan : (tab.hovered ? "white" : "#c2cfde")
                text: tab.text
            }
            Rectangle {
                visible: tab.marked
                Layout.rightMargin: 5
                implicitWidth: 7
                implicitHeight: 7
                radius: 4
                color: root.panel.amber
            }
        }
        ToolTip.visible: hovered && (title.truncated || marked)
        ToolTip.delay: 450
        ToolTip.text: text + (marked ? qsTr(" • Unread") : "")
    }

    Row {
        anchors.fill: parent
        Repeater {
            model: root.count
            Tab {
                required property int index
                entry: root.tabs[index]
            }
        }
        Tab {
            id: tools
            more: true
            entry: [-1, qsTr("More"), "tools"]
        }
    }

    Popup {
        id: menu
        x: Math.max(0, tools.x + tools.width - width)
        y: root.height + 4
        margins: 6
        padding: 8
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle { radius: 10; color: "#102030"; border.color: "#37546b" }
        contentItem: Grid {
            columns: 3
            spacing: 2
            Repeater {
                model: root.tabs.length - root.count
                Tab {
                    required property int index
                    entry: root.tabs[root.count + index]
                    inMenu: true
                    implicitWidth: 158
                    implicitHeight: 38
                }
            }
        }
    }
}
