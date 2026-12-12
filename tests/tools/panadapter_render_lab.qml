import QtQuick
import QtQuick.Window
import Decodium 1.0
import "Stimulus.js" as Stimulus

Window {
    id: lab
    width: panelWidth
    height: panelHeight
    visible: true
    title: "Decodium panadapter test"

    property int inputFrame: 0
    property int panelWidth: 1200
    property int panelHeight: Stimulus.wrap ? 240 : 640
    property int overlayFrame: 0
    property int checkpoints: 0
    property int rejectedPcmFrames: 0
    property int phase: 0
    property var captureViews: ({})

    PanadapterItem {
        id: panadapter
        width: lab.panelWidth
        height: lab.panelHeight
        enabled: false
        running: true
        minDb: -125
        maxDb: -35
        autoRange: false
        spectrumHeight: 160
        startFreq: 200
        bandwidth: 2800
        zoomFactor: 1.0
        panHz: 0
        rxFreq: 1500
        txFreq: 1750
    }

    function feedFrame() {
        const index = inputFrame % Stimulus.frames.length
        ++inputFrame
        if (Stimulus.pcm) {
            if (!panadapter.addPcmFrame(Stimulus.frames[index], Stimulus.frames[index].length,
                                        200, 3000, 200, 3000, inputFrame))
                ++rejectedPcmFrames
        } else {
            panadapter.addSpectrumData(Stimulus.frames[index], -125, -35, 200, 3000)
        }
    }

    function capture(name) {
        captureViews[name] = {width: panadapter.width, height: panadapter.height,
                              zoom: panadapter.zoomFactor, panHz: panadapter.panHz}
        if (!panadapter.grabToImage(function(result) {
            if (!result.saveToFile(Stimulus.output + "/" + name + ".png")) {
                console.error("[VISUAL-LAB-ERROR] cannot save " + name)
                Qt.exit(2)
                return
            }
            ++checkpoints
            phaseTimer.restart()
        })) {
            console.error("[VISUAL-LAB-ERROR] cannot capture " + name)
            Qt.exit(2)
        }
    }

    function finish() {
        console.log("[VISUAL-LAB] " + JSON.stringify({
            inputFrames: inputFrame, overlayFrames: overlayFrame, checkpoints: checkpoints,
            rejectedPcmFrames: rejectedPcmFrames, graphicsApi: panadapter.GraphicsInfo.api,
            captureViews: captureViews,
            diagnosticPath: bridge.diagnosticLogPath(),
            cat: bridge.catConnected, tx: bridge.transmitting, monitoring: bridge.monitoring
        }))
        Qt.quit()
    }

    Timer {
        interval: Stimulus.capture && Stimulus.pcm ? 160 : 70
        repeat: true
        running: false
        id: inputTimer
        onTriggered: {
            lab.feedFrame()
            if (Stimulus.capture && lab.inputFrame === (Stimulus.wrap ? 152 : 34)) {
                stop()
                phaseTimer.start()
            }
        }
    }

    Timer {
        interval: 22
        repeat: true
        running: inputTimer.running && !Stimulus.capture
        onTriggered: {
            ++lab.overlayFrame
            panadapter.labelSpacing = 3 + lab.overlayFrame % 2
        }
    }

    Timer {
        id: phaseTimer
        interval: 250
        repeat: false
        onTriggered: {
            switch (lab.phase++) {
            case 0:
                lab.capture("received")
                break
            case 1:
                panadapter.rxFreq += 200
                phaseTimer.restart()
                break
            case 2:
                lab.capture("cursor")
                break
            case 3:
                panadapter.paletteIndex = 5
                panadapter.blackLevel = 24
                panadapter.colorGain = 61
                panadapter.zoomFactor = 1.75
                panadapter.panHz = 80
                phaseTimer.restart()
                break
            case 4:
                lab.capture("palette-zoom")
                break
            case 5:
                lab.panelWidth = 1040
                lab.panelHeight = 544
                phaseTimer.restart()
                break
            case 6:
                lab.capture("resize")
                break
            case 7:
                panadapter.resetWaterfall()
                phaseTimer.restart()
                break
            case 8:
                lab.capture("reset")
                break
            case 9:
                if (!Stimulus.wrap) {
                    lab.finish()
                    break
                }
                panadapter.visible = false
                phaseTimer.restart()
                break
            case 10:
                panadapter.visible = true
                phaseTimer.restart()
                break
            case 11:
                lab.capture("restored")
                break
            case 12:
                // Place one deterministic row after reset and scene-graph reattachment.
                lab.feedFrame()
                phaseTimer.restart()
                break
            case 13:
                lab.capture("first-new-row")
                break
            default:
                lab.finish()
            }
        }
    }

    Timer {
        interval: 1800
        running: true
        onTriggered: inputTimer.start()
    }

    Timer {
        interval: Stimulus.durationMs
        running: !Stimulus.capture
        onTriggered: {
            inputTimer.stop()
            lab.finish()
        }
    }
}
