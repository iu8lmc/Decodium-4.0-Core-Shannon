import QtQuick

// Keep the controller's choice visible even while the OS port list catches up.
// Never select the first detected device on behalf of the operator.
QtObject {
    required property var controller
    readonly property string savedPort: controller && controller.serialPort || ""
    readonly property string savedPtt: controller && controller.pttPort || "CAT"
    readonly property bool serial: !!controller && controller.portType === "serial"
    readonly property var ports: portOptions(savedPort, false)
    readonly property var pttPorts: portOptions(savedPtt, true)
    readonly property bool sharedPtt: key(savedPtt) === "cat" || key(savedPtt) === key(savedPort)
    readonly property string method: controller ? String(controller.pttMethod || "").toUpperCase() : ""
    readonly property string handshake: controller ? String(controller.handshake || "Default").toLowerCase() : "default"
    readonly property bool dtrEnabled: serial && handshake !== "default" && !(sharedPtt && method === "DTR")
    readonly property bool rtsEnabled: serial && handshake !== "default" && handshake !== "hardware"
                                       && !(sharedPtt && method === "RTS")

    function key(value) {
        return String(value || "").trim().replace(/^\/dev\//, "").replace(/^\\\\\.\\/, "").toLowerCase()
    }

    function portOptions(saved, ptt) {
        const available = controller && controller.portList || []
        const list = ptt && serial ? ["CAT"] : []
        const seen = new Set()
        const wanted = key(saved)
        for (let i = 0; i < available.length; ++i) {
            const port = String(available[i]).trim()
            const name = key(port)
            if (!name || name === "cat" || name === "none" || seen.has(name))
                continue
            seen.add(name)
            list.push(name === wanted ? saved : port)
        }
        if (wanted && wanted !== "none" && wanted !== "cat" && !seen.has(wanted))
            list.push(saved)
        return list
    }

    function lineOwner(line) {
        if (line === "RTS" && handshake === "hardware")
            return "RTS/CTS"
        if (sharedPtt && method === line)
            return "PTT"
        return qsTr("Driver")
    }
}
