#!/usr/bin/env python3
"""Exercise the experimental CW window in an isolated app, without CAT or TX."""
import json, os, secrets, struct, subprocess, tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[2]
qml = root / 'build/qml/decodium/Main.qml'
original = qml.read_text()
raw = (root / 'tests/fixtures/cw/multicw-5.s16le').read_bytes()
samples = list(struct.unpack('<%dh' % (len(raw) // 2), raw))
probe = '''
    Timer { interval: 8000; running: true; onTriggered: {
        mainWindow.showCwWindow(); cwProbe.start();
    }}
    Timer { id: cwProbe; interval: 1500; onTriggered: {
        var fail=[];
        if (!cwWindowLoader.item || !cwWindowLoader.item.visible) fail.push("window");
        bridge.cwInAscolto=true;
        multiCwModule.active=true;
        if (!multiCwModule.active) fail.push("enable");
        if (bridge.transmitting || bridge.tuning || bridge.catConnected) fail.push("radio");
        var raw=__DATA__;
        for (var i=0;i<raw.length;i+=1024)
            bridge.campioniRxCw(raw.slice(i, Math.min(raw.length, i+1024)));
        var tail=Array(12000).fill(0);
        for (var j=0;j<3;++j) bridge.campioniRxCw(tail);
        cwCheck.start();
        if (fail.length) console.log("[MULTICW-APP] FAIL " + fail.join(","));
    }}
    Timer { id: cwCheck; interval: 500; onTriggered: {
        var rows=multiCwModule.channels;
        var ok=rows.length===5 && rows[0].text.indexOf("CQ CQ CQ DE Q1TST")>=0
            && rows[4].text.indexOf("TEST SIGNAL")>=0;
        console.log("[MULTICW-APP] " + (ok ? "PASS" : "FAIL") + " channels=" + rows.length);
        multiCwModule.active=false; Qt.quit();
    }}
'''.replace('__DATA__', json.dumps(samples))
try:
    if original.count('GlassApplicationWindow {') != 1:
        raise RuntimeError('unexpected Main.qml')
    qml.write_text(original.replace('GlassApplicationWindow {', 'GlassApplicationWindow {' + probe, 1))
    with tempfile.TemporaryDirectory(prefix='decodium-multicw-app-') as tmp:
        env = os.environ.copy()
        env.update(DECODIUM_LAB_SETTINGS_DIR=tmp, DECODIUM_DISABLE_QML_CACHE='1',
                   DECODIUM_FORCE_STANDALONE_UDP='1', QT_QPA_PLATFORM='offscreen', QT_QUICK_BACKEND='software')
        cmd = [str(root/'build/decodium'), '--test-mode', '--rig-name', 'CW'+secrets.token_hex(4),
               '--lab-no-cat', '--lab-no-monitor', '--lab-quit-ms', '45000']
        run = subprocess.run(['sandbox-exec', '-p', '(version 1)(allow default)(deny network*)'] + cmd,
                             env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
        for line in run.stdout.splitlines():
            if '[MULTICW-APP]' in line: print(line)
        if run.returncode or '[MULTICW-APP] PASS' not in run.stdout or '[MULTICW-APP] FAIL' in run.stdout:
            print(run.stdout[-8000:]); raise SystemExit(1)
finally:
    qml.write_text(original)
