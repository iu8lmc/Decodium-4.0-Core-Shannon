import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

RowLayout {
    id: root

    property string currentMode: "CW"
    property bool integratedLayout: false
    readonly property var modeCodes: ["FT8", "FT4", "FT2", "CW", "RTTY", "JTTY", "SSTV"]
    signal modeRequested(string mode)
    signal layoutRequested(bool integrated)

    Layout.fillWidth: true
    implicitHeight: 38
    spacing: 8

    Label {
        text: qsTr("Mode")
        opacity: 0.75
    }
    ComboBox {
        id: modeCombo
        Layout.preferredWidth: 112
        Layout.preferredHeight: 32
        implicitHeight: 32
        model: root.modeCodes
        font.pixelSize: 12
        currentIndex: Math.max(0, root.modeCodes.indexOf(root.currentMode))
        onActivated: (index) => {
            const requestedMode = root.modeCodes[index]
            if (requestedMode && requestedMode !== root.currentMode)
                root.modeRequested(requestedMode)
        }
        Accessible.name: qsTr("Operating mode")
    }

    Item { Layout.fillWidth: true }

    Label {
        text: qsTr("View")
        opacity: 0.75
    }
    ComboBox {
        id: layoutCombo
        Layout.preferredWidth: 190
        model: [qsTr("Integrated"), qsTr("Separate windows")]
        currentIndex: root.integratedLayout ? 0 : 1
        onActivated: (index) => root.layoutRequested(index === 0)
        Accessible.name: qsTr("Workspace layout")
    }
}
