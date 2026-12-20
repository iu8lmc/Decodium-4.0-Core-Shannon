#!/usr/bin/env python3
"""Exercise FT2-Link performance settings in an isolated application instance.

The laboratory overrides only the QML mode/access gate. Production bridge
properties, mode-change handler and panel docking functions remain in use.
No CAT connection, monitoring or transmission is enabled.
"""
import argparse
import json
import os
from pathlib import Path
import secrets
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
p = argparse.ArgumentParser()
p.add_argument('--binary', type=Path, default=root / 'build/decodium')
p.add_argument('--qml', type=Path, default=root / 'build/qml/decodium/Main.qml')
p.add_argument('--log', type=Path, required=True)
a = p.parse_args()
qml = a.qml.resolve()
original = qml.read_text()
marker = 'GlassApplicationWindow {'
mode_binding = 'readonly property bool ft2LinkModeActive: bridge && String(bridge.mode || "").toUpperCase() === "FT2-LINK"'
gate = 'if (bridge && !bridge.ft2LinkAccessUnlocked) {'
if any(original.count(s) != 1 for s in (marker, mode_binding, gate)):
    raise RuntimeError('Unexpected QML layout')
probe = '''
 Timer { interval: 6000; running: true; repeat: false; onTriggered: searchDefaults.start() }
 Timer { id: searchDefaults; interval: 400; repeat: true; property int phase: 0; property int index: 0; property var results: []; property var combos: [[false,false],[false,true],[true,false],[true,true]]
  onTriggered: {
   const pair = combos[index];
   if (phase === 0) {
    bridge.deepSearchEnabled = pair[0]; bridge.lowCpuModeEnabled = pair[1];
    mainWindow.ft2LinkModeActive = true;
   } else if (phase === 1) {
    results.push({step:'open', index:index, deep:bridge.deepSearchEnabled, low:bridge.lowCpuModeEnabled});
    mainWindow.popFt2LinkPanel();
   } else if (phase === 2) {
    results.push({step:'pop', index:index, deep:bridge.deepSearchEnabled, low:bridge.lowCpuModeEnabled});
    mainWindow.dockFt2LinkPanel();
   } else if (phase === 3) {
    results.push({step:'dock', index:index, deep:bridge.deepSearchEnabled, low:bridge.lowCpuModeEnabled});
    mainWindow.ft2LinkModeActive = false;
   } else {
    results.push({step:'closed', index:index, deep:bridge.deepSearchEnabled, low:bridge.lowCpuModeEnabled});
    index++; phase = -1;
    if (index === combos.length) {
     console.log('[FT2-SEARCH-DEFAULTS] ' + JSON.stringify(results)); stop(); Qt.quit(); return;
    }
   }
   phase++;
  }
 }
'''
try:
    with tempfile.TemporaryDirectory(prefix='decodium-ft2-search-') as tmp:
        rig = 'Ft2Search' + secrets.token_hex(5)
        ini = Path(tmp) / 'Decodium' / 'Decodium3.ini'
        ini.parent.mkdir(parents=True)
        ini.write_text('[General]\nLowCpuMode=false\nlowCpuModeEnabled=false\n[' + rig + ']\n_ProfileSettingsInitialized=true\n')
        patched = original.replace(mode_binding, 'property bool ft2LinkModeActive: false', 1).replace(gate, 'if (false) {', 1)
        qml.write_text(patched.replace(marker, marker + probe, 1))
        env = os.environ.copy()
        env.update(DECODIUM_LAB_SETTINGS_DIR=tmp, DECODIUM_DISABLE_QML_CACHE='1', DECODIUM_FORCE_STANDALONE_UDP='1')
        cmd = [str(a.binary.resolve()), '--test-mode', '--rig-name', rig, '--lab-no-cat', '--lab-no-monitor', '--lab-callsign', 'IU8LMC', '--lab-grid', 'JM75', '--lab-mode', 'FT8', '--lab-quit-ms', '45000']
        result = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=60)
        a.log.write_text(result.stdout)
        lines = [line.split('[FT2-SEARCH-DEFAULTS] ', 1)[1] for line in result.stdout.splitlines() if '[FT2-SEARCH-DEFAULTS] ' in line]
        if result.returncode or len(lines) != 1 or '[LAB] CAT auto-connect disabled' not in result.stdout:
            raise RuntimeError(result.stdout[-10000:])
        rows = json.loads(lines[0])
        combos = [(False, False), (False, True), (True, False), (True, True)]
        for row in rows:
            expected = combos[row['index']] if row['step'] == 'closed' else (True, False)
            if (row['deep'], row['low']) != expected:
                raise RuntimeError('Unexpected settings: ' + repr(row) + ' expected ' + repr(expected))
        if len(rows) != 16:
            raise RuntimeError('Incomplete run: ' + repr(rows))
        print(json.dumps(rows))
finally:
    qml.write_text(original)
