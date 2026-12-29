#!/usr/bin/env python3
"""Exercise the classic Signal RX delegates and settings with Qt Quick Test."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

base = Path(__file__).resolve().parents[2] / "qml/decodium"
main = (base / "Main.qml").read_text(encoding="utf-8")
settings = (base / "components/SettingsTab4.qml").read_text(encoding="utf-8")


def fragment(source, start, end):
    first = source.index(start)
    return source[first:source.index(end, first + len(start))]


def checkbox(column):
    pos = settings.index(f'checked: dialog.boolSetting("uiSignalRxShow{column}Column"')
    return settings[settings.rindex("CheckBox {", 0, pos):settings.index("\n        }", pos) + 10]


qml = r'''
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtTest

Item {
    id: mainWindow
    width: 950
    height: 800
    property real fs: 1
    property color primaryBlue: "blue"
    property color secondaryCyan: "cyan"
    property color textPrimary: "white"
    property color textSecondary: "silver"
    property color accentOrange: "orange"
    property color glassBorder: "grey"
    property color bgMedium: "black"
    property color bgDeep: "black"
    property string decodedTextFontFamily: Qt.platform.os === "osx" ? "Menlo" : "monospace"
    property int decodedTextFontPixelSize: 13
    property int decodedTextHeaderPixelSize: 12
    property bool windowStateRestoreInProgress: false
    property bool showDxccInfo: true
    property int saves: 0
    function scheduleSave() { ++saves }
    function boostedDecodeTextColor(color) { return color }
    function fsCellColor(entry, id) { return "white" }
    function isLocalDistanceEntry(entry) { return entry.isTx }
    function dxccDisplayText(entry) { return entry.dxCountry }
    function getDxccColor(entry) { return "white" }
    function lotwMarkerColor() { return "orange" }
    function messageElideMode(message) { return Text.ElideRight }

    QtObject {
        id: bridge
        property string mode: "FT8"
        property var saved: ({})
        signal settingValueChanged(string key, var value)
        function getSetting(key, fallback) {
            return key in saved ? saved[key] : fallback
        }
        function setSetting(key, value) {
            // Mimic C++ getSetting(): only the explicit signal refreshes the UI.
            saved[key] = value
            settingValueChanged(key, value)
        }
    }
    QtObject {
        id: dialog
        readonly property var appBridge: bridge
        function boolSetting(key, fallback) { return mainWindow.settingBool(key, fallback) }
    }
    QtObject {
        id: decodePanel
        function formatUtcForDisplay(t) { return t }
        function distanceText(entry) { return entry.dxDistance + "km" }
        function decodeEntryBold(entry) { return false }
        function decodeEntryStrikeout(entry) { return false }
    }
    QtObject {
        id: rxFrequencyList
        property int follows: 0
        function forceTailFollow() { ++follows }
    }
    QtObject {
        id: rxFrequencyFloatingList
        property int follows: 0
        function forceTailFollow() { ++follows }
    }
    @HELPERS@
    @PROPERTIES@
    Connections {
        target: bridge
        function onSettingValueChanged(key, value) {
            if (false) {}
            @HANDLERS@
        }
    }
    Row {
        id: displaySettingsScroll
        readonly property var bridge: dialog.appBridge
        x: 15; y: 210; spacing: 20
        @SYNC@
        @CHECKBOXES@
    }

    @COLUMNS@

    readonly property var sample: ({ formattedTime: "10:49:00", time: "104900",
        db: "-12", dt: "-0.6", freq: "1402", dxDistance: 1234, dxBearing: 278,
        mode: bridge.mode, dxCountry: "Malta", drift: "2", message: "CQ 9H1SR JM75", isLotw: true, isTx: false })
    component Panel: Column {
        required property int panelInset
        property alias header: hdr
        property alias row: dataRow
        SignalRxHeader { id: hdr; width: parent.width; height: Layout.preferredHeight; inset: parent.panelInset }
        SignalRxCells {
            id: dataRow
            x: hdr.inset
            width: parent.width - 2 * hdr.inset - 8
            height: hdr.geometry.stacked ? 48 : 24
            geometry: hdr.geometry
            entry: mainWindow.sample
        }
    }
    Panel { id: dock; x: 15; y: 15; width: 400; panelInset: 6 }
    Panel { id: floating; x: 450; y: 15; width: 450; panelInset: 8 }

    TestCase {
        name: "SignalRxColumns"
        when: windowShown
        function init() {
            bridge.mode = "FT8"
            mainWindow.showDxccInfo = true
            bridge.saved = ({ uiFullSpectrumColumns: "untouched" })
            rxColumns.reset()
            rxColumns.newestFirst = false
            mainWindow.saves = 0
            wait(10)
        }

        function openMenu(panel, column) {
            let item = findChild(panel.header, "rxHeading_" + column)
            verify(item !== null, "Missing " + column)
            mouseClick(item, item.width / 2, item.height / 2, Qt.RightButton)
            let menu = findChild(panel.header, "signalRxColumnMenu")
            verify(menu !== null)
            tryCompare(menu, "opened", true)
            compare(menu.targetId, column)
            return menu
        }
        function choice(menu, name) {
            for (let i = 0; i < menu.count; ++i) {
                let item = menu.itemAt(i)
                if (item.objectName === "rxToggle_" + name ||
                    (item.text && item.text.indexOf(name) >= 0)) return item
            }
            fail("Missing menu choice " + name)
        }
        function select(panel, column, option) {
            let menu = openMenu(panel, column)
            let item = choice(menu, option)
            verify(item.enabled)
            mouseClick(item, item.width / 2, item.height / 2)
            tryCompare(menu, "visible", false)
        }

        // Test actual delegate bounds, including the second line and badge.
        function checkLayout(panel, expected, stacked) {
            compare(panel.header.geometry.stacked, stacked)
            compare(rxColumns.visibleIds.join(","), expected)
            let edges = [0, 0]
            for (let id of rxColumns.defaults) {
                const shown = expected.split(",").indexOf(id) !== -1
                let h = findChild(panel.header, "rxHeading_" + id)
                let f = findChild(panel.row, "rxField_" + id)
                compare(!!h, shown, "Header " + id)
                compare(!!f, shown, "Row " + id)
            }
            for (let id of expected.split(",")) {
                let h = findChild(panel.header, "rxHeading_" + id)
                let f = findChild(panel.row, "rxField_" + id)
                const line = stacked && id === "msg" ? 1 : 0
                compare(h.parent.width, f.parent.width)
                compare(h.parent.x, f.parent.x)
                compare(f.parent.y, line * f.parent.height)
                compare(h.parent.y, line * h.parent.height)
                verify(f.parent.x >= edges[line], "Columns overlap at " + id)
                edges[line] = f.parent.x + f.parent.width
                verify(edges[line] <= panel.row.width, "Column beyond panel " + id)
                verify(f.width > 0 && h.width > 0 && f.text.length > 0)
                verify(!h.truncated && !f.truncated, "Clipped sample in column " + id)
                if (id === "msg") {
                    verify(f.x > 0, "LoTW badge has no reserved width")
                    compare(f.text, mainWindow.sample.message)
                }
            }
        }
        function test_columns() {
            for (let panel of [dock, floating])
                checkLayout(panel, "utc,db,dt,freq,msg,dist,az", false)
            let menu = openMenu(dock, "msg")
            verify(!choice(menu, "Hide this column").enabled)
            verify(!choice(menu, "msg").enabled)
            menu.close()
            tryCompare(menu, "visible", false)
            select(dock, "db", "Hide this column")
            checkLayout(floating, "utc,dt,freq,msg,dist,az", false)
            select(floating, "utc", "db")
            select(dock, "freq", "Move left")
            checkLayout(floating, "utc,db,freq,dt,msg,dist,az", false)
            select(floating, "freq", "Move right")
            checkLayout(dock, "utc,db,dt,freq,msg,dist,az", false)
        }

        function test_persistence() {
            select(dock, "db", "Hide this column")
            select(dock, "freq", "Move left")
            select(floating, "msg", "Newest on top")
            compare(bridge.saved.uiSignalRxNewestFirst, true)
            compare(rxFrequencyList.follows, 1)
            compare(rxFrequencyFloatingList.follows, 1)
            let utc = findChild(dock.header, "rxHeading_utc")
            const beforeWidth = utc.width
            mouseDrag(utc, utc.width - 1, utc.height / 2, 20, 0, Qt.LeftButton)
            let saved = JSON.parse(bridge.saved.uiSignalRxColumns)
            compare(utc.width, beforeWidth + 20)
            compare(saved.widths.utc, utc.width)
            verify(saved.hidden.indexOf("db") !== -1)
            compare(saved.order.indexOf("freq"), 2)
            verify(mainWindow.saves >= 4)
            compare(bridge.saved.uiFullSpectrumColumns, "untouched")
            rxColumns.order = rxColumns.defaults
            rxColumns.hidden = ["dxcc"]
            rxColumns.widths = ({})
            rxColumns.newestFirst = false
            rxColumns.load()
            compare(rxColumns.newestFirst, true)
            compare(rxColumns.widths.utc, saved.widths.utc)
            checkLayout(dock, "utc,freq,dt,msg,dist,az", false)
            select(dock, "msg", "Reset columns")
            checkLayout(floating, "utc,db,dt,freq,msg,dist,az", false)
            compare(Object.keys(rxColumns.widths).length, 0)
        }

        function test_dragAndPartialSettings() {
            const utc = findChild(dock.header, "rxHeading_utc")
            const freq = findChild(dock.header, "rxHeading_freq")
            const dx = freq.parent.x + freq.width / 2 - utc.parent.x - utc.width / 2
            mouseDrag(utc, utc.width / 2, utc.height / 2, dx, 0, Qt.LeftButton)
            checkLayout(floating, "db,dt,freq,utc,msg,dist,az", false)
            compare(JSON.parse(bridge.saved.uiSignalRxColumns).order.indexOf("utc"), 3)
            bridge.saved.uiSignalRxColumns = JSON.stringify({
                order: ["freq", "bad", "freq", "db"], hidden: ["msg", "freq", "bad", "db", "dxcc"],
                widths: {freq: -1, utc: 80}
            })
            rxColumns.load()
            checkLayout(dock, "freq,utc,dt,msg,dist,az", false)
            compare(rxColumns.widths.utc, 80)
            verify(!("freq" in rxColumns.widths))
        }

        function test_displaySettings() {
            for (let i = 0; i < 3; ++i) {
                let key = ["Freq", "Dist", "Az"][i]
                let checkbox = [rxShowFreq, rxShowDist, rxShowAz][i]
                compare(checkbox.checked, true)
                mouseClick(checkbox)
                compare(bridge.saved["uiSignalRxShow" + key + "Column"], false)
                verify(!findChild(dock.header, "rxHeading_" + key.toLowerCase()))
                verify(!findChild(floating.row, "rxField_" + key.toLowerCase()))
                select(floating, "msg", key.toLowerCase())
                compare(bridge.saved["uiSignalRxShow" + key + "Column"], true)
                compare(checkbox.checked, true)
                verify(findChild(dock.row, "rxField_" + key.toLowerCase()) !== null)
                select(dock, "msg", key.toLowerCase())
                compare(checkbox.checked, false)
                mouseClick(checkbox)
                verify(findChild(floating.row, "rxField_" + key.toLowerCase()) !== null)
            }
        }

        function test_wsprAndSmallPanels() {
            bridge.mode = "WSPR"
            select(dock, "dt", "dxcc")
            const all = "utc,db,dt,freq,drift,msg,dist,dxcc,az"
            checkLayout(dock, all, true)
            checkLayout(floating, all, false)
            mainWindow.showDxccInfo = false
            checkLayout(floating, "utc,db,dt,freq,drift,msg,dist,az", false)
            bridge.mode = "FT8"
            checkLayout(dock, "utc,db,dt,freq,msg,dist,az", false)
        }
    }
}
'''
qml = (qml.replace("@HELPERS@", fragment(main, "    function safeBridgeSetting(", "    function safeWindowState(")
                   + fragment(main, "    function formatBearingDegrees(", "    function normalizedCallToken(")
                   + fragment(main, "    function fsColMeta(", "    readonly property var fsVisibleColumns:")
                   + fragment(main, "    Component {\n        id: fsLotwBadgeComponent", "    function fsColWidth(")
                   + fragment(main, "    function fsCellText(", "    component FullSpectrumCellText:")
                   + fragment(main, "    function fsCellBold(", "\n    }") + "\n    }")
       .replace("@PROPERTIES@", fragment(main, "    property bool signalRxShowFreqColumn:", "    property bool displayDistanceInMiles:"))
       .replace("@HANDLERS@", fragment(main, 'else if (key === "uiSignalRxShowFreqColumn")', 'else if (key === "Miles")'))
       .replace("@SYNC@", fragment(settings, "    function boolSetting(", "    function setBoolSettingIfChanged(")
                + fragment(settings, "    Connections {\n        target: displaySettingsScroll.bridge", "    GridLayout {"))
       .replace("@CHECKBOXES@", "\n".join(checkbox(k) for k in ("Freq", "Dist", "Az")))
       .replace("@COLUMNS@", fragment(main, "// BEGIN Signal RX columns", "// END Signal RX columns")))

runner = os.environ.get("QMLTESTRUNNER") or shutil.which("qmltestrunner") or "qmltestrunner"
with tempfile.TemporaryDirectory(prefix="signal-rx-columns-") as tmp:
    path = Path(tmp, "tst_signalrx.qml")
    path.write_text(qml, encoding="utf-8")
    shutil.copy(base / "components/LotwBadge.qml", tmp)
    for style in ("Basic", "Material"):
        env = dict(os.environ, HOME=tmp, XDG_CONFIG_HOME=tmp, QT_QPA_PLATFORM="offscreen",
                   QT_QUICK_BACKEND="software", QT_QUICK_CONTROLS_STYLE=style)
        result = subprocess.run([runner, "-input", str(path)], env=env, text=True, timeout=45,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        print(style, result.stdout, sep="\n")
        result.check_returncode()
        for error in ("TypeError:", "ReferenceError:", "Binding loop", "Unable to assign"):
            if error in result.stdout:
                raise RuntimeError(error)
