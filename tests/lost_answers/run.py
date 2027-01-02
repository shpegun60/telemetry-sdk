#!/usr/bin/env python3
"""Answers that a serial line loses: asked after, asked again, and never twice without need. MIT.

Builds one program that holds the Qt client, a serial line in memory and a device, and runs its parts
side by side, for most of each is waiting. No port of the computer is opened but one of TCP on 127.0.0.1.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
# Each with the least number of checks it has to report.
PARTS = {'field': 390, 'many': 390, 'batch': 390, 'list': 380, 'size': 380, 'piece': 380, 'files': 400,
         'rates': 4, 'silence': 20, 'slow': 200, 'changes': 90, 'lease': 12, 'enduring': 6, 'retries': 60}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--cobs-root', type=Path, required=True)
    parser.add_argument('--qt-prefix', type=Path, required=True)
    parser.add_argument('--cxx', default='g++')
    parser.add_argument('--cmake', default='cmake')
    parser.add_argument('--ninja', default='ninja')
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--jobs', type=int, default=2)
    parser.add_argument('--side-by-side', type=int, default=4, help='how many parts run at a time')
    args = parser.parse_args()
    out, cobs = args.build_dir.resolve(), args.cobs_root.resolve()
    for source in (ROOT, cobs):
        if out == source or source in out.parents or out in source.parents:
            parser.error('Use a dedicated build directory outside Telemetry and COBS sources')
    if out.exists() and any(out.iterdir()):
        parser.error('Use a fresh empty build directory; nothing is deleted')
    out.mkdir(parents=True, exist_ok=True)
    compiler = Path(shutil.which(args.cxx) or args.cxx).absolute()
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE='1', QT_QPA_PLATFORM='offscreen',
               ASAN_OPTIONS='detect_leaks=1:halt_on_error=1',
               UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1')
    env['PATH'] = os.pathsep.join([str(compiler.parent), str(args.qt_prefix.resolve() / 'bin'), env.get('PATH', '')])
    report = dict(passed=False, hardware=False, checks={})

    def run(name, command, timeout=900):
        result = subprocess.run(list(map(str, command)), env=env, cwd=out, text=True, encoding='utf-8',
                                errors='replace', stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        (out / (name + '.log')).write_text(result.stdout, encoding='utf-8')
        if result.returncode:
            raise RuntimeError(name + ' failed:\n' + result.stdout[-8000:])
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
        run('build', [args.cmake, '--build', out / 'build', '-j', args.jobs])
        program = out / 'build' / ('lost_answers.exe' if os.name == 'nt' else 'lost_answers')

        def part(name):
            found = re.findall(r'Lost answers: (\d+) checks, 0 failures', run(name, [program, name], 300))
            if len(found) != 1 or int(found[0]) < PARTS[name]:
                raise RuntimeError('Missing maintained check count: ' + name)
            return name, int(found[0])

        with ThreadPoolExecutor(max_workers=max(1, args.side_by_side)) as pool:
            report['checks'] = dict(pool.map(part, PARTS))
        print('Lost answers: %d checks' % sum(report['checks'].values()), flush=True)
        report['passed'] = True
    except BaseException as error:
        report['error'] = str(error)
        print(str(error), file=sys.stderr)
        raise
    finally:
        (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
