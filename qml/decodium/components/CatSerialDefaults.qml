import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

GridLayout {
    id: panel
    required property var controller
    required property color textColor
    required property color accent
    signal defaultsRestored()

    readonly property string summary: controller && controller.serialDefaultsSummary || ""
    readonly property string warning: controller && controller.baudRateWarning || ""
    readonly property bool canReset: !!controller && typeof controller.resetSerialDefaults === "function"
    visible: !!controller && controller.portType === "serial" && controller.rigName !== "None"
             && (summary.length > 0 || warning.length > 0 || canReset)
    columns: width < 410 ? 1 : 2
    columnSpacing: 12
    rowSpacing: 4
    Layout.fillWidth: true
    Layout.preferredWidth: 0

    ColumnLayout {
        Layout.fillWidth: true
        Layout.preferredWidth: 0
        spacing: 3
        Text {
            Layout.fillWidth: true
            visible: text.length > 0
            text: panel.summary
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: panel.textColor
            font.pixelSize: 12
        }
        Text {
            Layout.fillWidth: true
            visible: text.length > 0
            text: panel.warning
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: "#ffb45b"
            font.pixelSize: 12
        }
    }
    Button {
        id: restore
        visible: panel.canReset
        enabled: panel.canReset && !panel.controller.connecting
        text: qsTr("Restore serial defaults")
        implicitHeight: 32
        horizontalPadding: 12
        onClicked: {
            panel.controller.resetSerialDefaults()
            panel.defaultsRestored()
        }
        background: Rectangle {
            color: restore.hovered ? Qt.rgba(panel.accent.r, panel.accent.g, panel.accent.b, 0.14) : "transparent"
            border.color: panel.accent
            radius: 4
        }
        contentItem: Text {
            text: restore.text
            color: panel.accent
            font.pixelSize: 12
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }
}
