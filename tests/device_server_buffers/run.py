#!/usr/bin/env python3
"""DeviceServer buffers against its Model: exactly the bytes needed compile and
serve, one byte less does not compile, .partOfModel = true says it is meant;
and a list of values to push goes in pieces that the receive buffer takes.

Each refusal must name the option and show the bytes given and needed, on every
compiler asked for. --arm-cxx compiles the same cases for Cortex-M7, --msvc
checks the refusals with cl.exe. No board, no Qt.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
EXE = '.exe' if os.name == 'nt' else ''
# case: rx needed and for what, tx needed and for what. A frame is its 32-byte
# header and the largest payload. Pushes add nothing to it, as long as 36 bytes are there.
CASES = {
    1: ((292, 'FieldWrite'), (292, 'FieldRead')),
    2: ((42, 'SmallestBatch'), (292, 'FieldRead')),
    3: ((232, 'Command'), (46, 'SmallestBatch')),
    4: ((232, 'ServiceRequest'), (46, 'SmallestBatch')),
    5: ((42, 'SmallestBatch'), (232, 'ServiceReply')),
    6: ((42, 'SmallestBatch'), (46, 'SmallestBatch')),
    7: ((42, 'SmallestBatch'), (46, 'SmallestBatch')),
}
# One byte less, and still served: the reply is not the one that fills the
# buffer (a Field written, a Service whose reply is one byte), or the largest
# request is not the one of this direction.
STILL_SERVED = {(1, 'tx'), (2, 'rx'), (3, 'tx'), (4, 'tx'), (5, 'rx'), (7, 'rx'), (7, 'tx')}
OFFERED = 30
ARM = ['-mcpu=cortex-m7', '-mthumb', '-mfpu=fpv5-d16', '-mfloat-abi=hard', '-fno-exceptions', '-fno-rtti']


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cxx', default=os.environ.get('CXX', 'g++'))
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--arm-cxx')
    parser.add_argument('--msvc', help='cl.exe in a prepared environment: the refusals only')
    args = parser.parse_args()
    out = args.build_dir.resolve()
    if out == ROOT or (ROOT in out.parents and (ROOT / 'build') not in out.parents):
        parser.error('Use an output directory outside the checkout or under its ignored build/')
    out.mkdir(parents=True, exist_ok=True)
    compiler = Path(shutil.which(args.cxx) or args.cxx).absolute()
    environment = dict(os.environ, UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1')
    environment['PATH'] = str(compiler.parent) + os.pathsep + environment.get('PATH', '')
    count = dict(built=0, refused=0, ran=0)

    def run(command, label, shows=None):
        command = list(map(str, command))
        result = subprocess.run(command, cwd=ROOT, env=environment, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, encoding='utf-8', errors='replace', timeout=300)
        (out / (label + '.log')).write_text(f'COMMAND {command!r}\nEXIT {result.returncode}\n{result.stdout}',
                                            encoding='utf-8')
        if shows is None:
            if result.returncode:
                raise RuntimeError(f'{label} failed\n{result.stdout[-6000:]}')
            return
        if result.returncode == 0:
            raise RuntimeError(f'{label}: a buffer one byte too small compiled')
        for text in shows:
            if re.search(text, result.stdout) is None:
                raise RuntimeError(f'{label}: the refusal does not show {text!r}\n{result.stdout[-6000:]}')
        count['refused'] += 1

    includes = ['-Ilib', '-Ilib/boost_pfr/include', '-Ilib/magic_enum']
    strict = ['-std=c++20', '-Wall', '-Wextra', '-Werror', '-pedantic-errors', '-fdiagnostics-color=never']
    options = ['-O1', '-g', '-fno-omit-frame-pointer', '-fsanitize=address,undefined',
               '-fno-sanitize-recover=all'] if args.sanitize else ['-O0']
    host = [compiler, *strict, *includes, *options]
    # The device's own sources, compiled once.
    device = out / 'device.o'
    run([*host, '-c', ROOT / 'lib/telemetry/DeviceSources.cpp', '-o', device], 'device')

    def case(number, rx, tx, served=True, part=False):
        return [f'-DBUFFERS_CASE={number}', f'-DBUFFERS_RX={rx}', f'-DBUFFERS_TX={tx}',
                f'-DBUFFERS_SERVED={int(served)}', *(['-DBUFFERS_PART'] if part else [])]

    compilers = [('host', [*host, '-fsyntax-only'])]
    if args.arm_cxx:
        compilers.append(('arm', [shutil.which(args.arm_cxx) or args.arm_cxx, *strict, *includes, *ARM, '-Os',
                                  '-fsyntax-only']))
    if args.msvc:
        compilers.append(('msvc', [args.msvc, '/nologo', '/std:c++20', '/permissive-', '/Zc:__cplusplus',
                                   '/Zc:preprocessor', '/EHsc', '/Zs',
                                   *(option.replace('-I', '/I') for option in includes)]))
    source = HERE / 'Buffers.cpp'

    def builds(number, rx, tx, served, part, label):
        program = out / (label + EXE)
        run([*host, *case(number, rx, tx, served, part), source, device, '-o', program], label)
        run([program], label + '-run')
        count['built'] += 1
        count['ran'] += 1

    for number, ((rx, asks_rx), (tx, asks_tx)) in CASES.items():
        builds(number, rx, tx, True, False, f'case{number}-exact')
        for name, less_rx, less_tx, given, needed, asks in (('rx', rx - 1, tx, rx - 1, rx, asks_rx),
                                                            ('tx', rx, tx - 1, tx - 1, tx, asks_tx)):
            buffer = 'RxBytes' if name == 'rx' else 'TxBytes'
            shows = (rf'DeviceServerOptions::{name}Bytes is too small', r'\.partOfModel = true',
                     rf'{buffer}<{given}(?:U?L*)?, ?{needed}(?:U?L*)?, ?[^>]*{asks}')
            for label, command in compilers:
                run([*command, *case(number, less_rx, less_tx), source], f'case{number}-{name}-{label}', shows)
            served = (number, name) in STILL_SERVED
            builds(number, less_rx, less_tx, served, True, f'case{number}-{name}-part')
        if number == 7:
            builds(number, 36, tx, True, True, 'case7-least')
            for label, command in compilers:
                run([*command, *case(number, 35, tx, part=True), source], f'case7-less-{label}',
                    ('Pushes need 36 bytes of rxBytes',))
        if args.arm_cxx:
            run([*compilers[1][1], *case(number, rx, tx), source], f'case{number}-exact-arm')
            count['built'] += 1
        print(f'case {number}: rx {rx} for {asks_rx}, tx {tx} for {asks_tx}: pass', flush=True)
    offered = out / ('offered' + EXE)
    run([*host, HERE / 'Offered.cpp', device, '-o', offered], 'offered')
    run([offered], 'offered-run')
    if f'Offered: {OFFERED} checks, 0 failures' not in (out / 'offered-run.log').read_text(encoding='utf-8'):
        raise RuntimeError('offered-run did not report its checks')
    print(f'subscribe.bin: {OFFERED} checks: pass', flush=True)
    print(f"DeviceServer buffers: {count['refused']} refusals, {count['built']} builds, {count['ran']} runs, "
          f"{', '.join(label for label, _ in compilers)}")


if __name__ == '__main__':
    main()
