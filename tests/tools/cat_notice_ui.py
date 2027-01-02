#!/usr/bin/env python3
"""Exercise the actual dashboard notice with a detached CAT window and a full-size Settings popup."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
src = (root / 'qml/decodium/Main.qml').read_text()
props = src[src.index("    property string warningDialogTitle:"):src.index("    property bool txPanelDockHighlighted:")]
body = src[src.index("    function openWarningDialog("):src.index("    // Info Dialog", src.index("    function openWarningDialog("))]
qml = '''
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtTest
Item {
    Dashboard {}
    component Dashboard: ApplicationWindow {
    id: mainWindow
    width: 900; height: 600; visible: true
    property bool applicationClosing: false
    property int retries: 0
    property int clicks: 0
    property color secondaryCyan: "cyan"
    property color accentOrange: "orange"
    property color textPrimary: "white"
    property color textSecondary: "silver"
    property color glassBorder: "grey"
    property color bgMedium: "black"
    function glassDialogSurface(a) { return "#252530" }
    function openSettingsTab(i) { settingsFloatingWindow.show() }
    QtObject {
        id: bridge
        property bool transmitting: false
        property bool tuning: false
        property var catManager: ({ connecting: false })
        function retryRigConnection() { ++mainWindow.retries }
    }
    Window {
        id: rigFloatingWindow
        flags: Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
        width: 450; height: 400
        Button { id: cancel; text: "Cancel"; onClicked: ++mainWindow.clicks }
    }
    Window {
        id: settingsFloatingWindow
        transientParent: mainWindow
        width: 800; height: 560
        Dialog {
            id: settings; modal: true; width: 800; height: 560
            Button { id: field; text: "Edit"; onClicked: ++mainWindow.clicks }
        }
    }
    @PROPS@
    @BODY@
    TestCase {
        name: "CatNotice"
        when: windowShown
        function checkHost(expected) {
            tryCompare(warningDialog, "opened", true)
            compare(warningDialog.parent, expected.contentItem)
            compare(warningDialog.title, mainWindow.warningDialogTitle)
            compare(warningDialog.contentItem.Window.window, expected)
            compare(warningDialog.modal, false)
            compare(warningDialog.dim, false)
            compare(warningDialog.focus, false)
            verify(warningDialog.height <= expected.height, warningDialog.height + " > " + expected.height)
            verify(warningDialog.width <= expected.width)
            verify(warningDialog.contentItem.visible)
        }
        function button(label) {
            for (let i=0; i<warningDialog.footer.count; ++i) {
                let b=warningDialog.footer.itemAt(i)
                if (b.text === label) return b
            }
            fail("Missing " + label)
        }
        function cleanup() {
            warningDialog.close()
            warningDialog.clearConnectionError()
            settings.close()
            settingsFloatingWindow.hide()
            rigFloatingWindow.hide()
        }
        function test_followWindows() {
            mainWindow.openWarningDialog("Radio","No response","details",true,true)
            checkHost(mainWindow)
            rigFloatingWindow.show()
            checkHost(rigFloatingWindow)
            wait(100)
            let top = warningDialog.y
            mouseDrag(warningDialog.header, 40, 20, 0, 40, Qt.LeftButton)
            verify(warningDialog.y > top)
            mouseClick(cancel)
            compare(mainWindow.clicks,1)
            settingsFloatingWindow.show()
            settings.open()
            tryCompare(settings, "opened", true)
            checkHost(settingsFloatingWindow)
            mouseClick(field)
            compare(mainWindow.clicks,2)
            mouseClick(button("Close"))
            tryCompare(warningDialog,"visible", false)
            verify(settings.opened)
            mainWindow.openWarningDialog("TCI","Offline","",false,true)
            checkHost(settingsFloatingWindow)
            settings.close()
            settingsFloatingWindow.hide()
            checkHost(rigFloatingWindow)
            rigFloatingWindow.hide()
            checkHost(mainWindow)
            mouseClick(button("OK"))
            tryCompare(warningDialog,"visible",false)
        }
        function test_repeatAndDetails() {
            rigFloatingWindow.show()
            let detail = "timeout ".repeat(600)
            mainWindow.openWarningDialog("Radio","failed ".repeat(300),detail,true,true)
            mainWindow.warningDialogDetailsVisible = true
            wait(100)
            checkHost(rigFloatingWindow)
            mainWindow.openWarningDialog("Radio","failed ".repeat(300),detail,true,true)
            verify(mainWindow.warningDialogDetailsVisible)
            mouseClick(button("Close"))
            tryCompare(warningDialog,"visible",false)
            mainWindow.openWarningDialog("Radio","failed ".repeat(300),detail,true,true)
            verify(!warningDialog.visible)
            mainWindow.openWarningDialog("OmniRig","Changed","",true,true)
            checkHost(rigFloatingWindow)
            bridge.transmitting = true
            verify(!button("Retry").enabled)
            bridge.transmitting = false
            mouseClick(button("Retry"))
            compare(mainWindow.retries,1)
            mainWindow.openWarningDialog("Radio","Failed","",false,true)
            warningDialog.clearConnectionError()
            verify(!warningDialog.visible)
            mainWindow.openWarningDialog("Other","Important","")
            warningDialog.clearConnectionError()
            verify(warningDialog.visible)
        }
    }
}
}
'''.replace('@PROPS@', props).replace('@BODY@', body)

runner = os.environ.get('QMLTESTRUNNER') or shutil.which('qmltestrunner') or 'qmltestrunner'
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp, 'tst_notice.qml')
    path.write_text(qml)
    for style in ('Basic', 'Material'):
        env = dict(os.environ, HOME=tmp, QT_QPA_PLATFORM='offscreen',
                   QT_QUICK_BACKEND='software', QT_QUICK_CONTROLS_STYLE=style)
        result = subprocess.run([runner, '-input', str(path)], env=env,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        print(result.stdout)
        result.check_returncode()
        assert not any(problem in result.stdout for problem in
                       ("TypeError:", "ReferenceError:", "Binding loop", "Unable to assign"))
