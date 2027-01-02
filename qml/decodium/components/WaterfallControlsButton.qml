import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T

// Each header follows its own waterfall, including while a Loader is empty.
T.AbstractButton {
    id: button

    required property Item waterfall
    property color accentColor: "#00d4ff"
    readonly property bool expanded: !!waterfall && waterfall.controlsExpanded

    visible: !!waterfall && waterfall.showControls && (!expanded || waterfall.controlsOverflow)
    text: expanded ? qsTranslate("Waterfall", "Hide waterfall controls")
                   : qsTranslate("Waterfall", "Show waterfall controls")
    Accessible.name: text
    hoverEnabled: true
    font.pixelSize: 11
    font.bold: true
    implicitHeight: 20
    implicitWidth: Math.ceil(caption.advanceWidth) + 16
    onClicked: if (waterfall) waterfall.setControlsExpanded(!expanded)

    TextMetrics {
        id: caption
        font: button.font
        text: button.text
    }

    background: Rectangle {
        radius: 4
        color: Qt.rgba(button.accentColor.r, button.accentColor.g, button.accentColor.b,
                       button.down ? 0.30 : button.hovered ? 0.18 : 0.06)
        border.color: button.accentColor
        border.width: button.visualFocus ? 2 : 1
    }
    contentItem: Text {
        text: button.width < button.implicitWidth ? (button.expanded ? "▴" : "☰") : button.text
        color: button.accentColor
        font: button.font
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    ToolTip.visible: hovered && width < implicitWidth
    ToolTip.delay: 450
    ToolTip.text: text
}
