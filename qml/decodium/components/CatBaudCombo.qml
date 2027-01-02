import QtQuick

// Keep Auto distinct from an explicit rate equal to today's model default.
DecoComboBox {
    id: control
    required property var controller
    readonly property bool supportsAuto: !!controller && controller.effectiveBaudRate !== undefined
    readonly property string autoLabel: supportsAuto && controller.baudRate === 0 && controller.effectiveBaudRate > 0
                                        ? qsTr("Auto (%1)").arg(controller.effectiveBaudRate)
                                        : qsTr("Auto")
    signal rateSelected()

    model: {
        const choices = supportsAuto ? [autoLabel] : []
        const rates = controller && controller.baudList ? controller.baudList : []
        for (let i = 0; i < rates.length; ++i)
            choices.push(String(rates[i]))
        return choices
    }
    currentIndex: {
        if (!controller)
            return -1
        if (supportsAuto && controller.baudRate === 0)
            return 0
        return model.indexOf(String(controller.baudRate))
    }
    displayText: currentIndex >= 0 && currentIndex < model.length ? model[currentIndex]
                 : (controller && controller.baudRate > 0 ? String(controller.baudRate) : "")
    onActivated: function(index) {
        if (!controller || index < 0 || index >= model.length)
            return
        const rate = supportsAuto && index === 0 ? 0 : Number(model[index])
        if (isFinite(rate) && rate >= 0 && controller.baudRate !== rate) {
            controller.baudRate = rate
            rateSelected()
        }
    }
}
