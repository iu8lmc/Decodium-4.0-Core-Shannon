#!/usr/bin/env python3
"""Exercise the actual asynchronous QSO cache on temporary logbooks with QtCore."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
bridge = root / 'src/bridge'
source = (bridge / 'DecodiumBridgeQsoCache.cpp').read_text()
body = source[source.index('int         DecodiumBridge::qsoCount()'):]
body = body.replace('decodiumBridgeCountAdifRecords(', 'countAdifRecordsLightweight(')
body = body.replace('decodiumBridgeLogbookLog(', 'bridgeLog(')
flags = shlex.split(subprocess.check_output(
    ['pkg-config', '--cflags', '--libs', 'Qt6Core'], text=True))
with tempfile.TemporaryDirectory(prefix='decodium-qso-append-') as tmp:
    path = Path(tmp)
    (path / 'bridge_refactor_qso_cache.inc').write_text(body)
    subprocess.run([*shlex.split(os.environ.get('CXX', 'c++')), '-std=c++17',
                    '-DTEST_QSO_APPEND', '-I'+tmp, '-I'+str(bridge), '-I'+str(root / 'src/core'),
                    root / 'tests/bridge_refactor_qso_cache_harness.cpp',
                    bridge / 'DecodiumQsoSnapshot.cpp', bridge / 'AdifDocumentInternal.cpp',
                    bridge / 'AdifExportSanitizer.cpp', root / 'src/core/helper_functions.cpp',
                    *flags, '-o', path / 'test'], check=True)
    subprocess.run([path / 'test'], check=True)
