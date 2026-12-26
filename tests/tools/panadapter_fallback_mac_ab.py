#!/usr/bin/env python3
"""Compare a simulated shader failure with and without a following row on macOS.

Uses the current CMake Makefiles build for common objects and links isolated test
executables. Neither source files nor normal application settings are changed.
"""
import argparse
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
REF = 'bef46fb950bcaf0d98252d0f2a851368ecf3872a'


def run(cmd, cwd=ROOT, **kwargs):
    return subprocess.run(cmd, cwd=cwd, check=True, text=True, **kwargs)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--baseline', default=REF)
    parser.add_argument('--build', type=Path, default=ROOT / 'build')
    args = parser.parse_args()
    if sys.platform != 'darwin':
        raise SystemExit('This lab requires macOS and the Metal renderer.')
    build = args.build.resolve()
    target = build / 'CMakeFiles/decodium_qml.dir'
    flags = dict(line.strip().split(' = ', 1) for line in (target / 'flags.make').read_text().splitlines() if ' = ' in line)
    compile_flags = sum((shlex.split(flags[key]) for key in ('CXX_DEFINES', 'CXX_INCLUDES', 'CXX_FLAGS')), [])
    env = dict(os.environ, PYTHONPATH=str(ROOT / 'tests/tools'))
    source_path = 'src/ui/PanadapterItem.cpp'
    needle = '    m_wfWriteRow++;\n}'
    injection = ('    m_wfWriteRow++;\n'
                 '    if (gpuRawRowPath && m_wfWriteRow == 8) { '
                 'm_shaderWaterfallBlocked = true; qWarning("[TEST-FALLBACK] forced GPU failure"); }\n}')
    baseline = run(['git', 'show', args.baseline + ':' + source_path], stdout=subprocess.PIPE).stdout
    candidate = (ROOT / source_path).read_text()
    with tempfile.TemporaryDirectory(prefix='decodium-pan-fallback-') as name:
        temp = Path(name)
        security = (ROOT / 'src/security/SecureSettings.cpp').read_text()
        marker = 'bool available () const override\n    {'
        if security.count(marker) != 1:
            raise RuntimeError('Test keychain isolation marker changed')
        security_file = temp / 'SecureSettings.cpp'
        security_file.write_text(security.replace(marker, marker + ' return false;', 1))
        security_obj = temp / 'security.o'
        common = ['c++', *compile_flags, '-include', 'wsjtx_config.h']
        run([*common, '-I' + str(ROOT / 'src/security'), '-c', str(security_file), '-o', str(security_obj)], cwd=build, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        binaries = {}
        for label, src in [('before', baseline), ('after', candidate)]:
            if src.count(needle) != 1:
                raise RuntimeError('Fallback injection marker changed')
            cpp = temp / ('pan-' + label + '.cpp')
            cpp.write_text(src.replace(needle, injection, 1))
            obj = temp / ('pan-' + label + '.o')
            run([*common, '-I' + str(ROOT / 'src/ui'), '-c', str(cpp), '-o', str(obj)], cwd=build, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            cmd = shlex.split((target / 'link.txt').read_text())
            executable = temp / ('decodium-' + label)
            cmd[cmd.index('-o') + 1] = str(executable)
            cmd.insert(cmd.index('libwsjt_qt.a'), str(security_obj))
            old = 'CMakeFiles/decodium_qml.dir/src/ui/PanadapterItem.cpp.o'
            cmd[cmd.index(old)] = str(obj)
            run(cmd, cwd=build, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            run(['codesign', '--force', '-s', '-', str(executable)], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            binaries[label] = executable
        lab = (ROOT / 'tests/tools/panadapter_render_lab.py').read_text()
        qml = (ROOT / 'tests/tools/panadapter_render_lab.qml').read_text()
        if 'property int panelWidth: 1200' not in qml:
            raise RuntimeError('Test viewport marker changed')
        qml = qml.replace('property int panelWidth: 1200', 'property int panelWidth: 1024', 1)
        for stop in (8, 34):
            runner = temp / ('runner' + str(stop) + '.py')
            qml_file = runner.with_suffix('.qml')
            if stop == 8:
                lab_case = lab.replace('expected_frames = 153 if args.wrap else 34', 'expected_frames = 8').replace('result["inputFrames"] < 20', 'result["inputFrames"] < 8')
                qml_case = qml.replace('lab.inputFrame === (Stimulus.wrap ? 152 : 34)', 'lab.inputFrame === 8')
                if lab_case == lab or qml_case == qml:
                    raise RuntimeError('Test stop markers changed')
            else:
                lab_case, qml_case = lab, qml
            runner.write_text(lab_case)
            qml_file.write_text(qml_case)
            out_before, out_after = temp / ('out-a-' + str(stop)), temp / ('out-b-' + str(stop))
            common_args = [sys.executable, str(runner), '--graphics', 'metal', '--capture']
            for label, out in [('before', out_before), ('after', out_after)]:
                cmd = [*common_args, '--binary', str(binaries[label]), '--output', str(out)]
                if label == 'after':
                    cmd += ['--reference', str(out_before / 'result.json')]
                result = run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                if '[TEST-FALLBACK] forced GPU failure' not in (out / 'stdout.log').read_text(errors='replace'):
                    raise RuntimeError('The simulated GPU failure did not occur')
                if label == 'after' and 'A/B: 5 identical screenshots' not in result.stdout:
                    raise RuntimeError('Screenshot comparison did not execute')
            print('Metal fallback after', stop, 'frames: 5 identical screenshots', flush=True)


if __name__ == '__main__':
    main()
