import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

RowLayout {
    id: root

    property string currentMode: "CW"
    property bool integratedLayout: false
    property Item waterfall: null
    readonly property var modeCodes: ["FT8", "FT4", "FT2", "CW", "RTTY", "JTTY", "SSTV"]
    signal modeRequested(string mode)
    signal layoutRequested(bool integrated)

    Layout.fillWidth: true
    implicitHeight: 38
    spacing: 8

    component WorkspaceCombo: ComboBox {
        Layout.preferredWidth: 112
        Layout.preferredHeight: 32
        implicitHeight: 32
        font.pixelSize: 12
    }

    Label {
        text: qsTr("Mode")
        opacity: 0.75
    }
    WorkspaceCombo {
        objectName: "workspaceModeCombo"
        model: root.modeCodes
        currentIndex: Math.max(0, root.modeCodes.indexOf(root.currentMode))
        onActivated: (index) => {
            const requestedMode = root.modeCodes[index]
            if (requestedMode && requestedMode !== root.currentMode)
                root.modeRequested(requestedMode)
        }
        Accessible.name: qsTr("Operating mode")
    }

    Item { Layout.fillWidth: true }

    WaterfallControlsButton {
        objectName: "workspaceShowWaterfallControls"
        waterfall: root.waterfall
        Layout.preferredHeight: 32
        Layout.minimumWidth: 24
        font.pixelSize: 12
    }

    Label {
        text: qsTr("View")
        opacity: 0.75
    }
    WorkspaceCombo {
        id: layoutCombo
        objectName: "workspaceLayoutCombo"
        model: [qsTr("Integrated"), qsTr("Separate windows")]
        displayText: currentIndex === 1 ? qsTr("Separate") : currentText
        // Material reserves 40 px for the arrow, clipping "Integrated".
        rightPadding: mirrored ? 0 : 28
        // Keep the full descriptions readable when the compact selector opens.
        popup.width: 190
        popup.x: layoutCombo.mirrored ? 0 : layoutCombo.width - layoutCombo.popup.width
        currentIndex: root.integratedLayout ? 0 : 1
        onActivated: (index) => root.layoutRequested(index === 0)
        Accessible.name: qsTr("Workspace layout")
    }
}
