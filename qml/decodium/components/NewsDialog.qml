import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// IU8LMC — Notizie DX da hamhub.cloud: contest, DXpedition, associazioni.
//
// Legge `news` (DecodiumNews). Ogni notizia ha fonte, data e un link che si
// apre nel browser. Senza rete mostra l'ultimo elenco salvato sul PC.
Dialog {
    id: newsDialog
    modal: false
    title: qsTr("Notizie DX")
    // The Loader has no size; use the application window's overlay instead.
    parent: Overlay.overlay
    anchors.centerIn: Overlay.overlay
    width: Overlay.overlay ? Math.max(0, Math.min(640, Overlay.overlay.width - 40)) : 640
    height: Overlay.overlay ? Math.max(0, Math.min(560, Overlay.overlay.height - 60)) : 560
    standardButtons: Dialog.Close

    property string filter: "all"

    readonly property var filteredItems: {
        var all = news.items || []
        if (filter === "all") return all
        var out = []
        for (var i = 0; i < all.length; ++i)
            if (all[i].category === filter) out.push(all[i])
        return out
    }

    function categoryLabel(c) {
        switch (c) {
        case "DXpedition": return qsTr("DXpedition")
        case "Contest": return qsTr("Contest")
        case "Associazioni": return qsTr("Associazioni")
        default: return qsTr("Avvisi")
        }
    }

    header: RowLayout {
        spacing: 8
        Layout.margins: 12
        Repeater {
            model: ["all", "DXpedition", "Contest", "Associazioni"]
            delegate: Button {
                required property string modelData
                text: modelData === "all" ? qsTr("Tutte") : newsDialog.categoryLabel(modelData)
                flat: true
                highlighted: newsDialog.filter === modelData
                onClicked: newsDialog.filter = modelData
            }
        }
        Item { Layout.fillWidth: true }
        BusyIndicator {
            running: news.busy
            visible: news.busy
            implicitWidth: 22
            implicitHeight: 22
        }
    }

    contentItem: ColumnLayout {
        spacing: 8

        Label {
            Layout.fillWidth: true
            visible: news.errorText.length > 0
            text: news.errorText
            wrapMode: Text.WordWrap
            font.pixelSize: 12
            opacity: 0.8
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 6
            model: newsDialog.filteredItems
            boundsBehavior: Flickable.StopAtBounds

            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: Rectangle {
                required property var modelData
                width: list.width - 12
                implicitHeight: col.implicitHeight + 16
                radius: 6
                color: Qt.rgba(0, 0, 0, 0.18)
                border.width: 1
                border.color: Qt.rgba(1, 1, 1, 0.08)

                ColumnLayout {
                    id: col
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 8
                    spacing: 3

                    RowLayout {
                        Layout.fillWidth: true
                        Label {
                            text: modelData.source
                            font.pixelSize: 11
                            font.bold: true
                            opacity: 0.75
                        }
                        Label {
                            text: modelData.date
                            font.pixelSize: 11
                            opacity: 0.6
                        }
                        Item { Layout.fillWidth: true }
                        Label {
                            text: newsDialog.categoryLabel(modelData.category)
                            font.pixelSize: 11
                            opacity: 0.6
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: modelData.title
                        wrapMode: Text.WordWrap
                        font.pixelSize: 14
                        font.bold: true
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: modelData.summary.length > 0
                        text: modelData.summary
                        wrapMode: Text.WordWrap
                        font.pixelSize: 12
                        opacity: 0.85
                    }
                    Label {
                        visible: modelData.url.length > 0
                        text: qsTr("Apri la fonte")
                        font.pixelSize: 12
                        color: Material.accent
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: news.openLink(modelData.url)
                        }
                    }
                }
            }

            Label {
                anchors.centerIn: parent
                visible: list.count === 0 && !news.busy
                text: qsTr("Nessuna notizia da mostrare.")
                opacity: 0.6
            }
        }

        Label {
            Layout.fillWidth: true
            visible: news.lastUpdated.length > 0
            text: qsTr("Aggiornato: %1").arg(news.lastUpdated.replace("T", " ").substring(0, 16))
            font.pixelSize: 11
            opacity: 0.5
        }
    }
}
