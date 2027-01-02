#!/usr/bin/env python3
"""Numbers that a program does not know: README.md. MIT.

With --sdk the program is built with another version's sources and only tells what
that version makes of the numbers.
"""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
CHECKS = 64


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--cobs-root', type=Path, required=True)
    parser.add_argument('--qt-prefix', type=Path, required=True)
    parser.add_argument('--sdk', type=Path, default=ROOT)
    parser.add_argument('--cxx', default='g++')
    parser.add_argument('--cmake', default='cmake')
    parser.add_argument('--ninja', default='ninja')
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--jobs', type=int, default=2)
    args = parser.parse_args()
    out, cobs, sdk = args.build_dir.resolve(), args.cobs_root.resolve(), args.sdk.resolve()
    for source in (ROOT, cobs, sdk):
        if out == source or source in out.parents or out in source.parents:
            parser.error('Use a dedicated build directory outside Telemetry and COBS sources')
    if out.exists() and any(out.iterdir()):
        parser.error('Use a fresh empty build directory; nothing is deleted')
    out.mkdir(parents=True, exist_ok=True)
    compiler = Path(shutil.which(args.cxx) or args.cxx).absolute()
    env = dict(os.environ, QT_QPA_PLATFORM='offscreen', ASAN_OPTIONS='detect_leaks=1:halt_on_error=1',
               UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1')
    env['PATH'] = os.pathsep.join([str(compiler.parent), str(args.qt_prefix.resolve() / 'bin'), env.get('PATH', '')])

    def run(name, command, timeout=900, fails=False):
        result = subprocess.run(list(map(str, command)), env=env, cwd=out, text=True, encoding='utf-8',
                                errors='replace', stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        (out / (name + '.log')).write_text(result.stdout, encoding='utf-8')
        if result.returncode and not fails:
            raise RuntimeError(name + ' failed:\n' + result.stdout[-8000:])
        return result.stdout

    flags = '-Wall -Wextra -Werror'
    configure = [args.cmake, '-S', HERE, '-B', out / 'build', '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
                 '-DCMAKE_CXX_COMPILER=' + compiler.as_posix(),
                 '-DCMAKE_MAKE_PROGRAM=' + Path(shutil.which(args.ninja) or args.ninja).absolute().as_posix(),
                 '-DCMAKE_PREFIX_PATH=' + args.qt_prefix.resolve().as_posix(), '-DCOBS_ROOT=' + cobs.as_posix(),
                 '-DTELEMETRY_ROOT=' + sdk.as_posix()]
    if args.sanitize:
        flags += ' -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer'
        configure += ['-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG',
                      '-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined']
    run('configure', configure + ['-DCMAKE_CXX_FLAGS=' + flags])
    run('build', [args.cmake, '--build', out / 'build', '-j', args.jobs])
    program = out / 'build' / ('unknown_numbers.exe' if os.name == 'nt' else 'unknown_numbers')
    if sdk != ROOT:
        print(run('numbers', [program, 9, 10], fails=True))
        return
    said = run('numbers', [program])
    found = re.findall(r'Unknown numbers: (\d+) checks, 0 failures', said)
    if len(found) != 1 or int(found[0]) < CHECKS:
        raise RuntimeError('Missing maintained check count')
    print(f'Unknown numbers: {found[0]} checks')


if __name__ == '__main__':
    main()
