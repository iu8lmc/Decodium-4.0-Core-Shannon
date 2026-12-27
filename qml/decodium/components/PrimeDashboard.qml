import QtQuick
import QtQuick.Layouts
import QtQuick.Controls

ColumnLayout {
    id: panel
    required property var stats
    required property color ink
    required property color muted
    required property color accent
    required property color surface
    required property color positive
    property string selectedTechnology: ""
    signal technologyRequested(string technology)
    spacing: 4
    readonly property var names: ["PrimeSync", "PrimeSIC", "PrimeLens", "PrimeCooler", "PrimeSNR"]
    readonly property var titles: [qsTr("Tecnologia"), qsTr("Tentativi"), qsTr("Esito"), qsTr("Aggiunte"), qsTr("Unici RX"), qsTr("CPU ms")]
    readonly property var cards: [
        [qsTr("TESTI RX UNICI"), String(stats.visibleCount), qsTr("%1 slot con messaggi").arg(stats.frames)],
        [qsTr("SNR MEDIO"), stats.visibleCount ? Number(stats.mean).toFixed(1) + " dB" : "—",
         stats.visibleCount ? qsTr("Minimo %1 dB").arg(stats.minimum) : qsTr("In attesa di RX")],
        [qsTr("RECUPERI UNICI"), String(stats.extra), qsTr("Dopo i filtri FT8")],
        [qsTr("INCREMENTO INTERNO"), stats.base ? "+" + (100*stats.extra/stats.base).toFixed(2) + "%" : "—",
         qsTr("Su %1 testi di base").arg(stats.base)]
    ]
    function cell(row, col) {
        if (row < 0) return titles[col]
        const metric = stats.rows[row]
        if (col === 0) return names[row]
        if (col === 1) return String(metric.tries)
        if (col === 2) {
            switch (row) {
            case 0: return metric.actions === 1 ? qsTr("1 passaggio") : qsTr("%1 passaggi").arg(metric.actions)
            case 1: return metric.actions === 1 ? qsTr("1 sottrazione") : qsTr("%1 sottrazioni").arg(metric.actions)
            case 4: return metric.added === 1 ? qsTr("1 correzione") : qsTr("%1 correzioni").arg(metric.added)
            default: return metric.actions === 1 ? qsTr("1 decodifica") : qsTr("%1 decodifiche").arg(metric.actions)
            }
        }
        if (col === 5) return Number(metric.ms).toFixed(1)
        if (row === 4) return "—"
        return String(col === 3 ? metric.added : metric.uniqueCount)
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Repeater {
            model: 4
            delegate: Rectangle {
                required property int index
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Layout.preferredHeight: 82
                color: panel.surface
                radius: 7
                Column {
                    anchors.left: parent.left
                    anchors.leftMargin: 12
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 2
                    Text { text: panel.cards[index][0]; color: panel.muted; font.pixelSize: 10; font.bold: true }
                    Text {
                        text: panel.cards[index][1]
                        color: index === 2 ? panel.positive : index === 3 ? panel.accent : panel.ink
                        font.pixelSize: 23
                        font.bold: true
                    }
                    Text { text: panel.cards[index][2]; color: panel.muted; font.pixelSize: 11 }
                }
            }
        }
    }
    Column {
        Layout.fillWidth: true
        Repeater {
            model: 6
            delegate: Rectangle {
                id: metricRow
                required property int index
                readonly property int rowNumber: index - 1
                width: parent.width
                height: 27
                radius: 4
                color: index % 2 ? panel.surface : "transparent"
                border.color: rowNumber >= 0 && panel.selectedTechnology === panel.names[rowNumber]
                              ? panel.accent : "transparent"
                HoverHandler { enabled: metricRow.rowNumber >= 0; cursorShape: Qt.PointingHandCursor }
                TapHandler {
                    enabled: metricRow.rowNumber >= 0
                    onTapped: panel.technologyRequested(panel.names[metricRow.rowNumber])
                }
                Row {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    Repeater {
                        model: 6
                        delegate: Text {
                            required property int index
                            width: parent.width * [0.19, 0.13, 0.23, 0.15, 0.14, 0.16][index]
                            height: parent.height
                            text: panel.cell(metricRow.rowNumber,index)
                            textFormat: Text.PlainText
                            verticalAlignment: Text.AlignVCenter
                            horizontalAlignment: index === 0 ? Text.AlignLeft : Text.AlignRight
                            color: metricRow.index === 0 ? panel.muted : index === 4 && Number(text)>0 ? panel.positive : panel.ink
                            font.pixelSize: 12
                            font.bold: index === 0 || metricRow.index === 0
                            elide: Text.ElideRight
                        }
                    }
                }
            }
        }
    }
    function rejectionSummary(i) {
        const m = stats.rows[i]
        return names[i] + (i === 2 ? qsTr("   Stop auto %1").arg(m.extraTries || 0) : "") + qsTr("   OSD/CRC %1   Stallo %2   Evidenza insufficiente %3   Altri stop %4   Escluse dopo decodifica %5")
            .arg(m.osd || 0).arg(m.stalled || 0).arg(m.support || 0).arg(m.other || 0)
            .arg(Math.max(0, (m.actions || 0) - (m.added || 0)))
    }
    function secondary(i) {
        const m = stats.rows[i]
        return String(m.extraHits || 0) + "/" + String(m.extraTries || 0)
    }
    Text {
        Layout.fillWidth: true
        font.pixelSize: 11
        color: panel.accent
        wrapMode: Text.WordWrap
        text: qsTr("Esiti / tentativi     Combine 3  %1      SIC 4.2  %2      Cooler 2  %3")
            .arg(panel.secondary(0)).arg(panel.secondary(1)).arg(panel.secondary(3))
    }
    Text {
        Layout.fillWidth: true
        color: panel.muted
        font.pixelSize: 11
        wrapMode: Text.WordWrap
        text: panel.rejectionSummary(2) + "\n" + panel.rejectionSummary(3)
    }
    Text {
        Layout.fillWidth: true
        color: panel.muted
        font.pixelSize: 11
        wrapMode: Text.WordWrap
        text: qsTr("Unici RX: stesso testo contato una volta per slot UTC, esclusi i testi già presenti prima dei recuperi. L’incremento usa la base dello stesso slot, senza una seconda decodifica indipendente. Le righe possono sovrapporsi. CPU cumulativa, con tempi inclusivi.")
    }
}
