#!/usr/bin/env python3
"""Build the isolated FT2 replay helper against an existing CMake build.

The sample-based clock is used only in this test executable.  The source tree
and the original application binary are not modified.
"""
import argparse
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--source', required=True, type=Path)
    parser.add_argument('--build', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    source, build, output = (path.resolve() for path in (args.source, args.build, args.output))
    target = Path('CMakeFiles/decodium_rx_terminal.dir')
    flags_path = build / target / 'flags.make'
    link_path = build / target / 'link.txt'
    if not flags_path.is_file() or not link_path.is_file():
        parser.error('build the decodium_rx_terminal target first (Makefile generator required)')

    flags = dict(line.strip().split(' = ', 1) for line in flags_path.read_text().splitlines()
                 if ' = ' in line)
    compiler = ['c++']
    for key in ('CXX_DEFINES', 'CXX_INCLUDES', 'CXX_FLAGS'):
        compiler += shlex.split(flags[key])
    compiler += ['-include', 'wsjtx_config.h', '-I' + str(source)]

    original = (source / 'Detector/FtxApStorico.cpp').read_text()
    old = ('long long adesso_ms ()\n{\n  using namespace std::chrono;\n'
           '  return duration_cast<milliseconds> (steady_clock::now ().time_since_epoch ()).count ();\n}')
    new = 'long long adesso_ms ()\n{\n  return decodium_lab_clock.load (std::memory_order_relaxed);\n}'
    if original.count(old) != 1:
        raise RuntimeError('the history clock no longer matches the expected source')
    clock = ('static std::atomic<long long> decodium_lab_clock {0};\n'
             'extern "C" void decodium_lab_set_clock(long long v) '
             '{ decodium_lab_clock.store(v, std::memory_order_relaxed); }\n\n'
             'namespace decodium::apstorico')
    modified = original.replace('namespace decodium::apstorico', clock, 1).replace(old, new, 1)

    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='ft2-replay-build-') as tmp:
        tmp = Path(tmp)
        history = tmp / 'history.cpp'
        history.write_text(modified)
        history_obj, helper_obj = tmp / 'history.o', tmp / 'helper.o'
        subprocess.run(compiler + ['-c', str(history), '-o', str(history_obj)], cwd=build, check=True)
        subprocess.run(compiler + ['-DDECODIUM_FT2_LAB_SAMPLE_CLOCK', '-c',
                                   str(HERE / 'ft2_ordered_replay.cpp'), '-o', str(helper_obj)],
                       cwd=build, check=True)
        link = shlex.split(link_path.read_text())
        link[link.index('-o') + 1] = str(output)
        main_obj = str(target / 'utils/decodium_rx.cpp.o')
        link[link.index(main_obj)] = str(helper_obj)
        link.insert(link.index('libwsjt_qt.a'), str(history_obj))
        subprocess.run(link, cwd=build, check=True)
    if sys.platform == 'darwin':
        subprocess.run(['codesign', '--force', '-s', '-', str(output)], check=True)


if __name__ == '__main__':
    main()
