#!/usr/bin/env python3
"""Exercise Packet window and its audio signal in an isolated macOS app."""
import json, os, secrets, struct, subprocess, tempfile
from pathlib import Path
root = Path(__file__).resolve().parents[2]
qml = root / 'build/qml/decodium/Main.qml'
original = qml.read_text()
fixture = root / 'tests/fixtures/packet/aprs-1200.s16le'
raw_bytes = fixture.read_bytes()
encoded = list(struct.unpack('<%dh' % (len(raw_bytes) // 2), raw_bytes))
probe = '''
    Timer { interval: 8000; running: true; repeat: false; onTriggered: {
        mainWindow.openPacketWindow(); packetProbe.start();
    }}
    Timer { id: packetProbe; interval: 1500; repeat: false; onTriggered: {
        var fail=[];
        if (!packetWindowLoader.item || !packetWindowLoader.item.visible) fail.push("window");
        packetModule.active=true;
        if (!packetModule.active) fail.push("enable");
        if (bridge.transmitting || bridge.tuning || bridge.catConnected) fail.push("radio");
        var raw=__DATA__;
        for (var i=0;i<raw.length;i+=1024) {
            bridge.campioniRxCw(raw.slice(i, Math.min(raw.length, i+1024)));
        }
        var rows=packetModule.frames;
        if(rows.length!==5) fail.push("frames="+rows.length);
        else if(rows[0].source!=="Q1TST-9" || !rows[0].hasPosition)fail.push("first");
        packetModule.active=false;
        if(packetModule.active)fail.push("disable");
        console.log("[PACKET-APP] "+(fail.length?"FAIL "+fail.join(","):"PASS frames=5 position=ok tx=off cat=off"));
        Qt.quit();
    }}
'''.replace('__DATA__', json.dumps(encoded))
try:
    if original.count('GlassApplicationWindow {') != 1:
        raise RuntimeError('unexpected Main.qml')
    qml.write_text(original.replace('GlassApplicationWindow {', 'GlassApplicationWindow {' + probe, 1))
    with tempfile.TemporaryDirectory(prefix='decodium-packet-app-') as tmp:
        env = os.environ.copy()
        env.update(DECODIUM_LAB_SETTINGS_DIR=tmp, DECODIUM_DISABLE_QML_CACHE='1',
                   DECODIUM_FORCE_STANDALONE_UDP='1', QT_QPA_PLATFORM='offscreen', QT_QUICK_BACKEND='software')
        cmd = [str(root/'build/decodium'), '--test-mode', '--rig-name', 'Packet'+secrets.token_hex(4),
               '--lab-no-cat', '--lab-no-monitor', '--lab-quit-ms', '45000']
        run = subprocess.run(['sandbox-exec', '-p', '(version 1)(allow default)(deny network*)'] + cmd,
                             env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
        for line in run.stdout.splitlines():
            if '[PACKET-APP]' in line: print(line)
        if run.returncode or '[PACKET-APP] PASS' not in run.stdout:
            print(run.stdout[-8000:]); raise SystemExit(1)
finally:
    qml.write_text(original)
