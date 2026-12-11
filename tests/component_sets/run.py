#!/usr/bin/env python3
"""The device and host component sets: a device built from lib/telemetry/DeviceSources.cpp
alone, as a project without CMake builds it, and both sets from a relocated installed
package. No board, no network. Authors: Ruslan Kovtun (shpegun60), codexAi. MIT."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import time

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
EXE = '.exe' if os.name == 'nt' else ''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--cxx', default=os.environ.get('CXX', 'g++'))
    parser.add_argument('--cmake', default='cmake')
    parser.add_argument('--ninja', default='ninja')
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    out = args.build_dir.resolve()
    if out == ROOT or ROOT in out.parents:
        parser.error('Use an output directory outside the checkout')
    if out.exists() and any(out.iterdir()):
        parser.error('Use a fresh empty output directory; nothing is deleted')
    out.mkdir(parents=True, exist_ok=True)
    compiler = Path(shutil.which(args.cxx) or args.cxx).absolute()
    cmake = Path(shutil.which(args.cmake) or args.cmake).absolute()
    ninja = Path(shutil.which(args.ninja) or args.ninja).absolute()
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1:halt_on_error=1', UBSAN_OPTIONS='halt_on_error=1')
    env['PATH'] = str(compiler.parent) + os.pathsep + env.get('PATH', '')
    report = dict(passed=False, executions={})
    sanitize = ['-fsanitize=address,undefined', '-fno-omit-frame-pointer'] if args.sanitize else []

    def run(name, command, cwd=out):
        started = time.monotonic()
        result = subprocess.run(list(map(str, command)), env=env, cwd=cwd, text=True,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=900)
        (out / (name + '.log')).write_text(f'COMMAND {list(map(str, command))!r}\nEXIT {result.returncode}\n'
                                           f'SECONDS {time.monotonic() - started:.3f}\n{result.stdout}',
                                           encoding='utf-8')
        if result.returncode:
            raise RuntimeError(name + ' failed:\n' + result.stdout[-8000:])
        print(name + ': passed', flush=True)
        return result.stdout

    def counted(name, executable, pattern, floor):
        found = re.findall(pattern, run(name, [executable]))
        if len(found) != 1 or int(found[0]) < floor:
            raise RuntimeError(name + ': the program did not report its checks')
        report['executions'][name] = int(found[0])

    try:
        # Without CMake: the device's own source and DeviceSources.cpp, nothing else.
        flags = [compiler, '-std=c++20', '-Wall', '-Wextra', '-Werror', '-pedantic-errors', '-O2',
                 '-ffunction-sections', '-fdata-sections', *sanitize,
                 '-I' + str(ROOT / 'lib'), '-I' + str(ROOT / 'lib/boost_pfr/include'),
                 '-I' + str(ROOT / 'lib/magic_enum')]
        tree = out / ('device-from-one-source' + EXE)
        run('device-one-source-build', [*flags, HERE / 'Device.cpp', ROOT / 'lib/telemetry/DeviceSources.cpp',
                                        '-o', tree])
        counted('device-one-source', tree, r'Device set: (\d+) checks, 0 failures', 10)

        # The installed package, relocated: find_package(... COMPONENTS device host).
        common = ['-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_CXX_COMPILER=' + str(compiler),
                  '-DCMAKE_MAKE_PROGRAM=' + str(ninja)]
        if args.sanitize:
            common += ['-DCMAKE_CXX_FLAGS=' + ' '.join(sanitize),
                       '-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined']
        prefix = out / 'prefix'
        run('package-configure', [cmake, '-S', ROOT, '-B', out / 'package', *common,
                                  '-DTELEMETRY_COMPONENTS=device;host', '-DCMAKE_INSTALL_PREFIX=' + str(prefix)])
        run('package-install', [cmake, '--build', out / 'package', '--target', 'install', '-j2'])
        relocated = out / 'relocated-prefix'
        prefix.rename(relocated)
        consumer = out / 'consumer'
        consumer.mkdir()
        for name in ('Device.cpp', 'Host.cpp', 'CMakeLists.txt'):
            shutil.copy2(HERE / name, consumer / name)
        run('consumer-configure', [cmake, '-S', consumer, '-B', out / 'consumer-build', *common,
                                   '-DCMAKE_PREFIX_PATH=' + str(relocated)])
        run('consumer-build', [cmake, '--build', out / 'consumer-build', '-j2'])
        counted('device-set', out / 'consumer-build' / ('device_set' + EXE),
                r'Device set: (\d+) checks, 0 failures', 10)
        counted('host-set', out / 'consumer-build' / ('host_set' + EXE),
                r'Host set: (\d+) checks, 0 failures', 4)
        for header in ('telemetry/Device.hpp', 'telemetry/Host.hpp'):
            if not list(relocated.glob('include/*/' + header)):
                raise RuntimeError('Not installed: ' + header)
        report['passed'] = True
    except BaseException as error:
        report['error'] = str(error)
        raise
    finally:
        (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(f"Component sets: {report['executions']}")


if __name__ == '__main__':
    main()
