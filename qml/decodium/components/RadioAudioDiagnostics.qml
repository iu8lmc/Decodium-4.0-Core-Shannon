import QtQuick
import QtQuick.Controls

Column {
    id: root
    required property var bridge
    property color textColor: "white"
    property color accentColor: "cyan"
    property var audioSnapshot: ({})
    property string audioState: "starting"
    property double silentSinceMs: 0
    property double distortedSinceMs: 0
    property double monitoringSeenSinceMs: 0
    readonly property color healthColor: audioStateColor()
    spacing: 6

    function refreshAudioDiagnostics() {
        if (!bridge || typeof bridge.audioInputDiagnostics !== "function") {
            audioState = "unavailable"
            audioSnapshot = ({})
            return
        }

        var snapshot = bridge.audioInputDiagnostics()
        var now = Date.now()
        audioSnapshot = snapshot

        if (!snapshot.monitoring) {
            monitoringSeenSinceMs = 0
            silentSinceMs = 0
            distortedSinceMs = 0
            audioState = "off"
            return
        }
        if (monitoringSeenSinceMs <= 0)
            monitoringSeenSinceMs = now

        if (snapshot.paused) {
            silentSinceMs = 0
            distortedSinceMs = 0
            audioState = "paused"
            return
        }

        var captureAgeMs = Number(snapshot.captureAgeMs)
        if (captureAgeMs < 0)
            captureAgeMs = now - monitoringSeenSinceMs

        if (!snapshot.captureActive || !snapshot.samplesFresh) {
            silentSinceMs = 0
            distortedSinceMs = 0
            audioState = captureAgeMs < 5000 ? "starting"
                                              : (snapshot.captureActive ? "noSamples" : "noSource")
            return
        }

        var rms = Number(snapshot.rms || 0)
        var peak = Number(snapshot.peak || 0)
        var samples = Number(snapshot.samples || 0)
        var clippedSamples = Number(snapshot.clippedSamples || 0)
        var hasPcmMetrics = !!snapshot.metricsAvailable
        var isSilent = false
        var isDistorted = false

        if (hasPcmMetrics) {
            isSilent = rms <= 0.00003 && peak <= 0.0001
            const clipped = samples >= 64 && clippedSamples * 100 >= samples * 35 && rms >= 0.30
            const squareLike = samples >= 64 && rms >= 0.08 && peak >= 0.08 && peak / Math.max(rms, 1e-9) <= 1.12
            const overdriven = peak >= 0.98 && rms >= 0.35
            isDistorted = clipped || squareLike || overdriven
        } else if (snapshot.legacySource) {
            // The legacy backend exposes its receive meter rather than raw PCM
            // clip counters. A zero reading is only a low-level indication;
            // it cannot prove that the input waveform itself is silent.
            isSilent = Number(snapshot.legacyLevel || 0) <= 0.0001
        }

        if (isSilent) {
            if (silentSinceMs <= 0)
                silentSinceMs = now
        } else {
            silentSinceMs = 0
        }
        if (isDistorted) {
            if (distortedSinceMs <= 0)
                distortedSinceMs = now
        } else {
            distortedSinceMs = 0
        }

        if (distortedSinceMs > 0 && now - distortedSinceMs >= 3000)
            audioState = "distorted"
        else if (silentSinceMs > 0 && now - silentSinceMs >= 8000)
            audioState = hasPcmMetrics ? "silent" : "legacySilent"
        else
            audioState = hasPcmMetrics ? "healthy" : "activeLimited"
    }

    function audioStateColor() {
        if (audioState === "distorted" || audioState === "noSource" || audioState === "noSamples")
            return "#ff7474"
        if (audioState === "silent" || audioState === "legacySilent")
            return "#ffbf69"
        if (audioState === "healthy" || audioState === "activeLimited")
            return "#67d391"
        return accentColor
    }

    function audioStateTitle() {
        switch (audioState) {
        case "off": return qsTranslate("RadioAudioDiagnostics", "RX audio monitoring is off")
        case "paused": return qsTranslate("RadioAudioDiagnostics", "RX audio check paused during TX or TUNE")
        case "starting": return qsTranslate("RadioAudioDiagnostics", "Waiting for RX audio…")
        case "noSource": return qsTranslate("RadioAudioDiagnostics", "No RX audio source is active")
        case "noSamples": return qsTranslate("RadioAudioDiagnostics", "No RX audio samples received")
        case "silent": return qsTranslate("RadioAudioDiagnostics", "RX stream is present, but its audio level is near zero")
        case "legacySilent": return qsTranslate("RadioAudioDiagnostics", "RX meter is near zero; waveform level is unavailable")
        case "distorted": return qsTranslate("RadioAudioDiagnostics", "RX audio appears clipped or overdriven")
        case "healthy": return qsTranslate("RadioAudioDiagnostics", "RX audio samples are arriving")
        case "activeLimited": return qsTranslate("RadioAudioDiagnostics", "RX audio is arriving; detailed clip metrics are unavailable")
        default: return qsTranslate("RadioAudioDiagnostics", "RX audio diagnostics are unavailable")
        }
    }

    function audioStateAdvice() {
        var device = String(audioSnapshot.device || "").trim()
        var inputLabel = device.length ? qsTranslate("RadioAudioDiagnostics", "Selected input: %1").arg(device) : ""
        switch (audioState) {
        case "off": return qsTranslate("RadioAudioDiagnostics", "Turn on MON to check the receive input.")
        case "paused": return qsTranslate("RadioAudioDiagnostics", "The receive check resumes when TX or TUNE ends.")
        case "starting": return qsTranslate("RadioAudioDiagnostics", "Waiting up to 5 seconds for the selected input to deliver samples.")
        case "noSource": return qsTranslate("RadioAudioDiagnostics", "Check the selected audio device, system audio permissions, radio RX audio routing, and TCI RX audio if used.") + (inputLabel.length ? "\n" + inputLabel : "")
        case "noSamples": return qsTranslate("RadioAudioDiagnostics", "No PCM callback arrived after capture started. Check MON, the selected input, device connection, radio USB/ACC audio routing, and TCI receiver selection if used.") + (inputLabel.length ? "\n" + inputLabel : "")
        case "silent": return qsTranslate("RadioAudioDiagnostics", "A quiet band or idle virtual cable can be normal. Check with a known signal; if the level stays flat, check mute, radio RX audio routing, and operating-system input gain. Capture is left running.")
        case "legacySilent": return qsTranslate("RadioAudioDiagnostics", "A quiet band can be normal. Check the RX level with a known signal, then check radio routing and input gain if it remains at zero.")
        case "distorted": return qsTranslate("RadioAudioDiagnostics", "Lower the radio AF/USB audio or operating-system input gain. Recheck the RX meter and clipping; this concerns receive audio level, not RF transmit power.")
        case "healthy":
            if (audioSnapshot.metricsAvailable)
                return qsTranslate("RadioAudioDiagnostics", "RMS %1 · peak %2. A quiet decode band alone does not indicate an audio fault.")
                        .arg(Number(audioSnapshot.rms || 0).toFixed(5))
                        .arg(Number(audioSnapshot.peak || 0).toFixed(4))
            return qsTranslate("RadioAudioDiagnostics", "A receive input stream is active. A quiet decode band alone does not indicate an audio fault.")
        case "activeLimited": return qsTranslate("RadioAudioDiagnostics", "Samples are present, but this RX path does not expose PCM clipping metrics.")
        default: return qsTranslate("RadioAudioDiagnostics", "Check the RX input and enable MON to view live audio health.")
        }
    }

    Timer {
        interval: 1000
        repeat: true
        running: !!root.bridge
        onTriggered: root.refreshAudioDiagnostics()
    }
    Component.onCompleted: refreshAudioDiagnostics()

    Connections {
        target: root.bridge
        ignoreUnknownSignals: true
        function onMonitoringChanged() { root.refreshAudioDiagnostics() }
        function onTransmittingChanged() { root.refreshAudioDiagnostics() }
        function onTuningChanged() { root.refreshAudioDiagnostics() }
    }

    Rectangle {
        id: audioHealthCard
        objectName: "rxAudioHealthCard"
        width: root.width
        implicitHeight: audioHealthContent.implicitHeight + 20
        radius: 5
        color: Qt.rgba(root.healthColor.r, root.healthColor.g, root.healthColor.b, 0.07)
        border.color: Qt.rgba(root.healthColor.r, root.healthColor.g, root.healthColor.b, 0.48)
        Column {
            id: audioHealthContent
            anchors.fill: parent
            anchors.margins: 10
            spacing: 4
            Text {
                objectName: "rxAudioHealthTitle"
                width: parent.width
                text: root.audioStateTitle()
                color: root.healthColor
                font.pixelSize: 12
                font.bold: true
                wrapMode: Text.Wrap
            }
            Text {
                objectName: "rxAudioHealthAdvice"
                width: parent.width
                text: root.audioStateAdvice()
                color: root.textColor
                font.pixelSize: 11
                wrapMode: Text.Wrap
            }
        }
    }

    Button {
        id: radioAudioHelpButton
        objectName: "radioAudioHelpButton"
        text: qsTranslate("SettingsTab1", "Radio and audio troubleshooting")
        onClicked: radioAudioHelp.visible = !radioAudioHelp.visible
    }
    Rectangle {
        id: radioAudioHelp
        objectName: "radioAudioHelp"
        property bool isTci: !!bridge && !!bridge.catManager && (bridge.catBackend === "tci" || String(bridge.catManager.portType).toLowerCase() === "tci")
        visible: false
        width: root.width
        implicitHeight: radioAudioHelpText.implicitHeight + 24
        radius: 5
        color: Qt.rgba(root.accentColor.r, root.accentColor.g, root.accentColor.b, 0.06)
        border.color: Qt.rgba(root.accentColor.r, root.accentColor.g, root.accentColor.b, 0.35)
        Text {
            id: radioAudioHelpText
            objectName: "radioAudioHelpText"
            anchors {
                left: parent.left
                right: parent.right
                top: parent.top
                margins: 10
            }
            color: root.textColor
            font.pixelSize: 12
            wrapMode: Text.Wrap
            text: {
                if (!bridge)
                    return qsTranslate("SettingsTab1", "Diagnostics are not available.");
                var lines = [];
                lines.push(bridge.catConnected ? qsTranslate("SettingsTab1", "1. Radio connection: connected. This does not prove audio is arriving.") : qsTranslate("SettingsTab1", "1. Radio connection: not connected. Check the backend, address or port, then connect."));
                if (radioAudioHelp.isTci) {
                    lines.push(bridge.catManager.tciAudioEnabled ? qsTranslate("SettingsTab1", "2. TCI audio: enabled. Check that the TCI server and selected RX1/RX2 match the receiver in use.") : qsTranslate("SettingsTab1", "2. TCI audio: disabled. Enable RX/TX via TCI if the radio should supply audio over TCI."));
                    lines.push(qsTranslate("SettingsTab1", "3. Check TCI Host:Port and TCI RX gain below. Match the address and port to the server configuration."));
                    if (bridge.catManager.tciPort !== undefined && bridge.catManager.rigName !== undefined) {
                        lines.push(qsTranslate("RadioAudioDiagnostics", "Configured TCI: %1 · receiver: %2").arg(String(bridge.catManager.tciPort || "—")).arg(String(bridge.catManager.rigName || "—")));
                    }
                } else {
                    lines.push(qsTranslate("SettingsTab1", "2. Audio source: check the input device and operating-system audio permissions in Audio settings."));
                }
                lines.push((radioAudioHelp.isTci ? "4. " : "3. ") + (bridge.monitoring ? qsTranslate("RadioAudioDiagnostics", "MON is on. Check whether the RX level and waterfall respond to a signal; a quiet band alone does not indicate a fault.") : qsTranslate("RadioAudioDiagnostics", "MON is off. Turn on MON to receive and check the RX level and waterfall.")));
                lines.push(qsTranslate("SettingsTab1", "These checks read the current state; they do not change radio or audio settings."));
                return lines.join("\n\n");
            }
        }
    }
}
