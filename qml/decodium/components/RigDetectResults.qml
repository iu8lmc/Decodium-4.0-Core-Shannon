/* Esito del rilevamento automatico della radio — riquadro condiviso.
 *
 * Usato da tre punti: la sezione CAT delle impostazioni, la finestra Rig
 * Control e la proposta al primo avvio. Il rilevamento e' PASSIVO: legge solo
 * cio' che il sistema gia' sa (identita' USB delle porte, nomi delle schede
 * audio), non apre porte e non invia comandi, quindi e' innocuo anche a CAT
 * connesso e in trasmissione.
 */
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: root

    property color accentGreen:   bridge.themeManager.accentColor
    property color textPrimary:   bridge.themeManager.textPrimary
    property color textSecondary: bridge.themeManager.textSecondary
    property color glassBorder:   bridge.themeManager.glassBorder
    property color bgDeep:        bridge.themeManager.bgDeep

    property var candidates: []
    property int detectionRequest: 0
    readonly property bool detecting: detectionRequest > 0
    readonly property bool catConnected: !!bridge.catConnected || !!(bridge.catManager && bridge.catManager.connected)
    readonly property bool catConnecting: !!(bridge.catManager && bridge.catManager.connecting)
    readonly property bool canConfigureRadio: !detecting && !catConnected && !catConnecting && !!bridge.catManager
                                              && (!bridge.catBackend || bridge.catBackend === "hamlib")
    // Testo che precede l'elenco: al primo avvio spiega perche' compare da solo.
    property string introText: ""
    // La scansione passiva non deve contraddire una CAT gia' attiva. Questo
    // stato viene impostato dal chiamante per distinguere "nessuna radio
    // visibile al sistema" da "radio gia' collegata tramite CAT".
    property bool activeCatConnected: false
    property string activeCatLabel: ""
    property string emptyStateText: ""
    // Emesso dopo che l'utente ha applicato una proposta, o ha chiuso senza
    // applicare: serve al primo avvio per non riproporsi piu'.
    signal dismissed()
    signal detectionReady(var results)

    parent: Overlay.overlay
    anchors.centerIn: Overlay.overlay
    width: parent ? Math.max(0, Math.min(560, parent.width - 24)) : 560
    height: parent ? Math.max(0, Math.min(440, parent.height - 24)) : 440
    modal: false
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    onAboutToHide: root.detectionRequest = 0
    onClosed: root.dismissed()

    // Esegue il rilevamento e mostra l'esito.
    function detectAndOpen(intro) {
        root.introText = intro || ""
        root.activeCatConnected = false
        root.activeCatLabel = ""
        root.emptyStateText = ""
        root.candidates = []
        root.detectionRequest = bridge.requestRigDetection()
        root.open()
    }

    Connections {
        target: bridge
        function onRigDetectionFinished(requestId, candidates) {
            if (!root.detecting || requestId !== root.detectionRequest)
                return
            root.detectionRequest = 0
            root.candidates = candidates || []
            root.detectionReady(root.candidates)
        }
    }

    // A USB chip may be common to several radios. Only an explicit model
    // identity can replace a rig, and it must resolve in this Hamlib build.
    function matchedRig(candidate) {
        const cat = bridge.catManager
        if (!canConfigureRadio || !candidate || candidate.exactModel !== true || !candidate.rigToken)
            return ""
        const list = cat.rigList || []
        const normalize = function(name) { return String(name || "").toLowerCase().replace(/[-_\s]/g, "") }
        const label = normalize(candidate.rigLabel)
        const token = normalize(candidate.rigToken)
        const matches = []
        for (let i = 0; i < list.length; ++i) {
            const name = String(list[i]).trim()
            const normalized = normalize(name)
            if (normalized === label)
                return name
            if (normalized === token || normalize(name.replace(/^\S+\s+/, "")) === token)
                matches.push(name)
        }
        return matches.length === 1 ? matches[0] : ""
    }

    function usePortOnly(candidate) {
        var cat = bridge.catManager
        if (!canConfigureRadio || !candidate || !candidate.catPort)
            return
        cat.serialPort = candidate.catPort
        if (cat.refreshPorts)
            cat.refreshPorts()
    }

    function applyCandidate(candidate, withAudio) {
        var rig = matchedRig(candidate)
        if (!rig || !candidate.catPort)
            return
        // Model selection restores the serial history for the selected port.
        // A passive scan cannot measure the current baud rate.
        usePortOnly(candidate)
        bridge.catManager.rigName = rig
        if (withAudio) {
            if (candidate.audioInput)
                bridge.audioInputDevice = candidate.audioInput
            if (candidate.audioOutput)
                bridge.audioOutputDevice = candidate.audioOutput
        }
    }

    background: Rectangle {
        color: bridge && bridge.themeManager && bridge.themeManager.isGlassTheme
               && bridge.themeManager.glassTransparencySupported
               ? Qt.rgba(bridge.themeManager.panelColor.r,
                         bridge.themeManager.panelColor.g,
                         bridge.themeManager.panelColor.b, 0.58)
               : root.bgDeep
        border.color: root.accentGreen
        border.width: 1
        radius: 8
    }

    contentItem: ColumnLayout {
        spacing: 10

        Text {
            text: qsTr("Detected radios")
            color: root.accentGreen
            font.pixelSize: 15
            font.bold: true
        }

        Text {
            Layout.fillWidth: true
            visible: root.introText.length > 0
            wrapMode: Text.Wrap
            color: root.textPrimary
            font.pixelSize: 12
            text: root.introText
        }

        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: root.textSecondary
            font.pixelSize: 11
            text: {
                if (root.catConnected || root.activeCatConnected)
                    return root.activeCatConnected && root.emptyStateText.length > 0
                           ? root.emptyStateText
                           : qsTr("CAT is already connected. Disconnect before applying changes.")
                if (root.catConnecting)
                    return qsTr("CAT is connecting. Wait for it to finish or cancel the connection before applying changes.")
                if (root.detecting)
                    return qsTr("Detecting radios…")
                if (root.candidates.length > 0)
                    return qsTr("Nothing has been changed yet. Check the proposal, then apply it.")
                return root.emptyStateText || qsTr("No serial device was found. Is the radio on and the USB cable connected?")
            }
        }

        ListView {
            id: candidateList
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 8
            model: root.candidates
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: Rectangle {
                id: card
                required property var modelData
                readonly property string rig: root.matchedRig(modelData)
                readonly property bool canApply: root.canConfigureRadio && !!modelData.catPort
                                                 && (!!rig || bridge.catManager.portType === "serial"
                                                     || bridge.catManager.rigName === "None")
                width: Math.max(0, candidateList.width - 12)
                height: cardColumn.implicitHeight + 20
                color: Qt.rgba(1, 1, 1, 0.05)
                border.color: card.modelData.confidence >= 70 ? root.accentGreen : root.glassBorder
                border.width: 1
                radius: 6

                ColumnLayout {
                    id: cardColumn
                    x: 10
                    y: 10
                    width: Math.max(0, parent.width - 20)
                    spacing: 4

                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            Layout.fillWidth: true
                            text: card.modelData.rigLabel
                            color: root.textPrimary
                            font.pixelSize: 13
                            font.bold: true
                            elide: Text.ElideRight
                        }
                        Text {
                            text: qsTr("confidence %1%").arg(card.modelData.confidence)
                            color: card.modelData.confidence >= 70 ? root.accentGreen : root.textSecondary
                            font.pixelSize: 11
                        }
                    }

                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: root.textPrimary
                        font.pixelSize: 11
                        text: {
                            var line = qsTr("CAT port: %1").arg(card.modelData.catPort)
                            var others = card.modelData.otherPorts || []
                            if (others.length > 0)
                                line += qsTr(" (other ports of the same device: %1)").arg(others.join(", "))
                            return line
                        }
                    }

                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: card.rig ? root.textSecondary : "#ffb45b"
                        font.pixelSize: 11
                        visible: !root.catConnecting && !root.catConnected
                        text: !card.canApply ? qsTr("Choose a Hamlib serial radio in CAT settings to use this port.")
                              : card.rig ? qsTr("Apply %1 and its port. Check the baud rate in CAT settings.").arg(card.rig)
                                         : qsTr("Model unconfirmed. Only the port will change. Select the radio in CAT settings.")
                    }

                    Text {
                        Layout.fillWidth: true
                        visible: !!card.rig && (!!card.modelData.audioInput || !!card.modelData.audioOutput)
                        wrapMode: Text.Wrap
                        color: root.textPrimary
                        font.pixelSize: 11
                        text: qsTr("Audio: in %1 / out %2")
                                .arg(card.modelData.audioInput || qsTr("not found"))
                                .arg(card.modelData.audioOutput || qsTr("not found"))
                    }

                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: root.textSecondary
                        font.pixelSize: 10
                        text: card.modelData.evidence
                    }

                    Button {
                        id: applyButton
                        Layout.alignment: Qt.AlignRight
                        implicitHeight: 30
                        text: card.rig ? qsTr("Apply") : qsTr("Use port only")
                        visible: card.canApply
                        onClicked: {
                            if (card.rig)
                                root.applyCandidate(card.modelData, audioCheck.checked)
                            else
                                root.usePortOnly(card.modelData)
                            root.close()
                        }
                        background: Rectangle {
                            color: applyButton.hovered
                                   ? Qt.rgba(root.accentGreen.r, root.accentGreen.g, root.accentGreen.b, 0.25)
                                   : Qt.rgba(1, 1, 1, 0.07)
                            border.color: root.accentGreen
                            radius: 4
                        }
                        contentItem: Text {
                            text: applyButton.text
                            color: root.accentGreen
                            font.pixelSize: 11
                            font.bold: true
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }
            }
        }

        GridLayout {
            Layout.fillWidth: true
            columns: width < 500 ? 2 : 3
            CheckBox {
                id: audioCheck
                Layout.fillWidth: true
                Layout.columnSpan: parent.columns === 2 ? 2 : 1
                Layout.preferredWidth: 0
                enabled: root.canConfigureRadio && root.candidates.length > 0
                checked: true
                text: qsTr("Set audio for identified models")
                contentItem: Text {
                    leftPadding: audioCheck.indicator.width + 6
                    text: audioCheck.text
                    wrapMode: Text.Wrap
                    color: root.textPrimary
                    font.pixelSize: 11
                    verticalAlignment: Text.AlignVCenter
                }
                indicator: Rectangle {
                    implicitWidth: 16; implicitHeight: 16; radius: 3
                    x: audioCheck.leftPadding
                    y: (audioCheck.height - height) / 2
                    color: audioCheck.checked ? root.accentGreen : Qt.rgba(1, 1, 1, 0.07)
                    border.color: root.accentGreen
                    Text {
                        anchors.centerIn: parent
                        text: "✓"
                        color: root.bgDeep
                        font.pixelSize: 11
                        visible: audioCheck.checked
                    }
                }
            }
            Button {
                id: setupButton
                implicitHeight: 30
                text: root.candidates.length > 0 ? qsTr("CAT settings") : qsTr("Open setup")
                onClicked: {
                    root.close()
                    if (bridge && bridge.openSetupSettings)
                        bridge.openSetupSettings(root.candidates.length > 0 ? 1 : 0)
                }
                background: Rectangle {
                    color: setupButton.hovered ? Qt.rgba(root.accentGreen.r, root.accentGreen.g, root.accentGreen.b, 0.18) : Qt.rgba(1, 1, 1, 0.05)
                    border.color: root.accentGreen
                    radius: 4
                }
                contentItem: Text {
                    text: setupButton.text
                    color: root.accentGreen
                    font.pixelSize: 11
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
            Button {
                id: closeButton
                implicitHeight: 30
                text: qsTr("Close")
                onClicked: root.close()
                background: Rectangle {
                    color: closeButton.hovered ? Qt.rgba(1, 1, 1, 0.12) : Qt.rgba(1, 1, 1, 0.07)
                    border.color: root.glassBorder
                    radius: 4
                }
                contentItem: Text {
                    text: closeButton.text
                    color: root.textPrimary
                    font.pixelSize: 11
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
    }
}
