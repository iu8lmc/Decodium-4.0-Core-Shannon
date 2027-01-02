import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Layouts

Window {
    id: win
    signal releaseRequested()
    readonly property var receiver: (typeof packetModule !== "undefined") ? packetModule : null
    width: 900; height: 520; minimumWidth: 620; minimumHeight: 320
    title: qsTr("Packet / APRS receiver")
    color: "#0a111a"
    onClosing: function(event) {
        if (receiver) receiver.active = false
        releaseRequested()
    }
    Component.onDestruction: if (receiver) receiver.active = false

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 8
        RowLayout {
            Layout.fillWidth: true
            Switch {
                text: qsTr("Receive Packet / APRS")
                checked: !!win.receiver && win.receiver.active
                onToggled: if (win.receiver) win.receiver.active = checked
            }
            Label { text: qsTr("12 kHz audio · receive only"); color: "#9bb2c5"; Layout.fillWidth: true }
            Button { text: qsTr("Clear"); onClicked: if (win.receiver) win.receiver.clear() }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: "#9bb2c5"
            text: qsTr("AFSK 1200, FSK up to 4800 and BPSK up to 2400 baud. The shared 12 kHz audio input cannot carry 9600-baud signals.")
        }
        Label {
            visible: !!win.receiver && win.receiver.error.length > 0
            text: win.receiver ? win.receiver.error : ""
            color: "#ffb34e"
        }
        ListView {
            id: list
            Layout.fillWidth: true; Layout.fillHeight: true
            clip: true
            model: win.receiver ? win.receiver.frames : []
            spacing: 4
            ScrollBar.vertical: ScrollBar { }
            onCountChanged: if (count) positionViewAtEnd()
            delegate: Rectangle {
                required property var modelData
                width: list.width
                implicitHeight: content.implicitHeight + 12
                color: "#142432"; radius: 4
                Column {
                    id: content
                    anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
                    anchors.margins: 6; spacing: 3
                    Text {
                        width: parent.width
                        textFormat: Text.PlainText
                        text: modelData.time + "  " + modelData.source + " > " + modelData.destination
                              + (modelData.path ? " via " + modelData.path : "")
                              + "   " + modelData.modulation + " " + modelData.baud
                        color: "#43e4b0"; font.bold: true; elide: Text.ElideRight
                    }
                    Text {
                        width: parent.width
                        textFormat: Text.PlainText
                        text: modelData.information
                        color: "#d8e6ef"; wrapMode: Text.WrapAnywhere
                    }
                    Text {
                        visible: !!modelData.hasPosition
                        text: modelData.hasPosition ? qsTr("Position: %1, %2").arg(Number(modelData.latitude).toFixed(5)).arg(Number(modelData.longitude).toFixed(5)) : ""
                        color: "#95b9d1"
                    }
                }
            }
        }
    }
}
