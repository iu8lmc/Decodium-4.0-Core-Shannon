#!/usr/bin/env python3
"""Compare the original snapshot builder and today's implementation by their output."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
bridge = root / 'src/bridge'
baseline = subprocess.check_output(
    ['git', 'show', 'v1.0.737:src/bridge/DecodiumBridge.cpp'], cwd=root, text=True)


def function(signature):
    start = baseline.index(signature)
    return baseline[start:baseline.index('\n}', start) + 2]


original = '\n'.join([
    function('static QVariantMap qsoMapFromAdifRecord('),
    function('static QVariantMap qsoStatsFromRows(').removeprefix('static '),
    function('static QString exportRecordFingerprint(').removeprefix('static '),
    function('static QsoLogSnapshot buildQsoLogSnapshot(').removeprefix('static '),
])
current = (bridge / 'DecodiumQsoSnapshot.cpp').read_text()
flags = shlex.split(subprocess.check_output(
    ['pkg-config', '--cflags', '--libs', 'Qt6Core'], text=True))
compiler = shlex.split(os.environ.get('CXX', 'c++'))
with tempfile.TemporaryDirectory(prefix='decodium-qsosnapshot-ab-') as tmp:
    path = Path(tmp)
    outputs = []
    legacy = subprocess.check_output(
        ['git', 'show', 'v1.0.1032:src/bridge/DecodiumBridgeQsoCacheInternal.h'], cwd=root, text=True)
    for source in (original, current):
        header = path / 'DecodiumBridgeQsoCacheInternal.h'
        if source == original:
            header.write_text(legacy)
        else:
            header.unlink()
        (path / 'bridge_refactor_under_test.inc').write_text(source)
        subprocess.run([*compiler, '-std=c++17', '-I'+tmp, '-I'+str(bridge),
                        *(['-DQSO_LEGACY_ROWS'] if source == original else []),
                        '-I'+str(root / 'src/core'), root / 'tests/bridge_refactor_qsosnapshot_harness.cpp',
                        bridge / 'AdifDocumentInternal.cpp', bridge / 'AdifExportSanitizer.cpp',
                        *flags, '-o', path / 'test'], check=True)
        outputs.append(subprocess.check_output([path / 'test'], text=True))
    expected = ['rows|2|K2XYZ|K1ABC', 'stats|2|2|7000|K1ABC', 'export|1|1', 'missing|0|0']
    if outputs[0] != outputs[1] or outputs[0].splitlines()[:4] != expected:
        raise RuntimeError('snapshot mismatch '+repr(outputs))
    print(outputs[0], end='')
