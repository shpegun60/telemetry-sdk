#!/usr/bin/env python3
"""The serial port and the list of the ports over a bench of ports of the check's own. MIT.

No port of the computer is opened, so it runs on any system; on Linux the computer's own port is
opened over a pseudo-terminal too. Some of it are programs that end while their port or their list
is in use, each a process of its own. What depends on the moment, the part "threads", may be run
several times; the rest takes a minute and is run once.
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--cobs-root', type=Path, required=True)
    parser.add_argument('--qt-prefix', type=Path, required=True)
    parser.add_argument('--cxx', default='g++')
    parser.add_argument('--cmake', default='cmake')
    parser.add_argument('--ninja', default='ninja')
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--runs', type=int, default=1, help='of the part "threads"; the others run once')
    args = parser.parse_args()
    out, cobs = args.build_dir.resolve(), args.cobs_root.resolve()
    for source in (ROOT, cobs):
        if out == source or source in out.parents or out in source.parents:
            parser.error('Use a dedicated build directory outside Telemetry and COBS sources')
    if out.exists() and any(out.iterdir()):
        parser.error('Use a fresh empty build directory; nothing is deleted')
    out.mkdir(parents=True, exist_ok=True)
    compiler = Path(shutil.which(args.cxx) or args.cxx).absolute()
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE='1',
               ASAN_OPTIONS='detect_leaks=1:halt_on_error=1',
               UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1')
    env['PATH'] = os.pathsep.join([str(compiler.parent), str(args.qt_prefix.resolve() / 'bin'), env.get('PATH', '')])
    report = dict(passed=False, hardware=False, checks=[])

    def run(name, command, timeout=900):
        result = subprocess.run(list(map(str, command)), env=env, cwd=out, text=True, encoding='utf-8',
                                errors='replace', stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        (out / (name + '.log')).write_text(result.stdout, encoding='utf-8')
        if result.returncode:
            raise RuntimeError(name + ' failed:\n' + result.stdout[-14000:])
        print(name + ': passed', flush=True)
        return result.stdout

    flags = '-Wall -Wextra -Werror'
    configure = [args.cmake, '-S', HERE, '-B', out / 'build', '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
                 '-DCMAKE_CXX_COMPILER=' + compiler.as_posix(),
                 '-DCMAKE_MAKE_PROGRAM=' + Path(shutil.which(args.ninja) or args.ninja).absolute().as_posix(),
                 '-DCMAKE_PREFIX_PATH=' + args.qt_prefix.resolve().as_posix(), '-DCOBS_ROOT=' + cobs.as_posix()]
    if args.sanitize:
        flags += ' -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer'
        configure += ['-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG',
                      '-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined']
    try:
        run('configure', configure + ['-DCMAKE_CXX_FLAGS=' + flags])
        run('build', [args.cmake, '--build', out / 'build', '-j', '2'])
        program = out / 'build' / ('serial_port.exe' if os.name == 'nt' else 'serial_port')
        for index in range(args.runs):
            # The first run is the whole of it.
            output = run('serial-port-%d' % (index + 1), [program] + (['threads'] if index else []), 600)
            found = re.findall(r'Serial port: (\d+) checks, 0 failures', output)
            if len(found) != 1 or int(found[0]) < (60 if index else 150):
                raise RuntimeError('Missing maintained nonzero check count: serial-port')
            report['checks'].append(int(found[0]))
        print('Serial port: %d checks' % report['checks'][0], flush=True)
        report['passed'] = True
    except BaseException as error:
        report['error'] = str(error)
        print(str(error), file=sys.stderr)
        raise
    finally:
        (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
