import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: pane
    required property var historyModel
    required property var technologies
    required property string monoFamily
    required property color ink
    required property color muted
    required property color surface
    required property color header
    required property color accent
    required property color positive
    required property color warning
    property string selectedTechnology: ""
    readonly property int count: history.count
    spacing: 0

    function selectTechnology(name) {
        selectedTechnology = name
        historyModel.setFilterFixedString(name)
        history.positionViewAtBeginning()
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.leftMargin: 12
        Layout.rightMargin: 12
        Layout.bottomMargin: 6
        spacing: 5
        Text {
            text: qsTr("Storico") + "  " + history.count
            color: pane.accent
            font.pixelSize: 13
            font.bold: true
            Layout.fillWidth: true
        }
        Repeater {
            model: [""].concat(pane.technologies)
            delegate: Button {
                required property string modelData
                objectName: "historyFilter" + modelData
                readonly property bool selected: pane.selectedTechnology === modelData
                Layout.preferredHeight: 27
                Layout.preferredWidth: modelData === "" ? 54 : 91
                topInset: 0
                bottomInset: 0
                padding: 0
                onClicked: pane.selectTechnology(modelData)
                text: modelData || qsTr("Tutte")
                background: Rectangle {
                    radius: 5
                    color: parent.selected ? pane.accent : pane.surface
                    border.color: parent.hovered || parent.activeFocus ? pane.accent : "transparent"
                }
                contentItem: Text {
                    text: parent.text
                    color: parent.selected ? pane.surface : pane.ink
                    font.pixelSize: 12
                    font.bold: parent.selected
                    verticalAlignment: Text.AlignVCenter
                    horizontalAlignment: Text.AlignHCenter
                }
            }
        }
    }

    component HistoryRow: Rectangle {
        id: line
        required property var cells
        property bool heading: false
        property color rxColor: pane.muted
        height: 30
        Row {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 12
            // Leave all remaining space for the actual message.
            readonly property var widths: [78, 99, width - 484, 92, 54, 46, 61, 54]
            Repeater {
                model: line.cells
                delegate: Text {
                    required property int index
                    required property string modelData
                    readonly property bool numeric: !line.heading && (index === 0 || (index >= 3 && index <= 6))
                    objectName: line.heading ? "" : "primeHistoryCell" + index
                    width: parent.widths[index]
                    height: parent.height
                    rightPadding: index === 0 ? 10 : 0
                    leftPadding: numeric && index !== 0 ? 6 : 0
                    text: modelData
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    // An empty font family can select widely spaced digits on macOS.
                    font.family: numeric || index === 2 ? pane.monoFamily : Qt.application.font.family
                    font.letterSpacing: 0
                    font.pixelSize: 12
                    fontSizeMode: numeric ? Text.HorizontalFit : Text.FixedSize
                    minimumPixelSize: 10
                    font.bold: line.heading || index === 2
                    verticalAlignment: Text.AlignVCenter
                    horizontalAlignment: index < 3 ? Text.AlignLeft : Text.AlignRight
                    color: line.heading || index === 1 ? pane.accent
                           : index === 3 && line.cells[1] === "PrimeSNR" ? pane.warning
                           : index === 7 ? line.rxColor : pane.ink
                    HoverHandler { id: hover }
                    ToolTip.visible: hover.hovered && (truncated || index === 7 || index === 3)
                    ToolTip.text: index === 7
                        ? qsTr("FT8 · In RX = testo visualizzato. Base = già presente prima dei recuperi. N/D = nessuna corrispondenza per testo e slot. FT4 e FT2 non sono inclusi nei conteggi RX.")
                        : index === 3 ? qsTr("PrimeSNR mostra il rapporto prima e dopo la correzione, in dB.")
                        : text.replace(/&/g, "&amp;").replace(/</g, "&lt;")
                }
            }
        }
    }

    HistoryRow {
        Layout.fillWidth: true
        Layout.preferredHeight: 30
        heading: true
        color: pane.header
        cells: ["UTC", qsTr("Tecnologia"), qsTr("Modo / Messaggio"), "SNR dB", "DT s", "Hz", qsTr("Qualità"), "RX"]
    }
    ListView {
        id: history
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 30
        clip: true
        model: pane.historyModel
        ScrollBar.vertical: ScrollBar {}
        delegate: HistoryRow {
            required property int index
            required property string technology
            required property string slotUtc
            required property string decodedText
            required property int ftMode
            required property bool isCombined
            required property int signalDb
            required property int previousDb
            required property real offsetSec
            required property int audioHz
            required property real score
            required property int rxState
            width: ListView.view.width
            color: index % 2 ? "transparent" : pane.surface
            rxColor: rxState === 2 ? pane.positive : pane.muted
            cells: [slotUtc, technology,
                    (isCombined ? "2×  " : "") + "[FT" + ftMode + "] " + decodedText,
                    technology === "PrimeSNR" ? previousDb + " → " + signalDb : String(signalDb),
                    Math.abs(offsetSec) < 0.005 ? "0.00" : offsetSec.toFixed(2),
                    String(audioHz), score < 0 ? "—" : score.toFixed(3),
                    ftMode !== 8 ? "—" : rxState === 0 ? qsTr("N/D")
                    : rxState === 1 && technology !== "PrimeSNR" ? qsTr("Base") : qsTr("In RX")]
        }
        Text {
            anchors.centerIn: parent
            visible: history.count === 0
            text: pane.selectedTechnology
                  ? qsTr("Nessun evento per %1 nello storico").arg(pane.selectedTechnology)
                  : qsTr("In attesa di aggiunte o correzioni PrimeSNR")
            color: pane.muted
            font.pixelSize: 13
        }
    }
}
