#!/usr/bin/env python3
"""Device-pushed values: subscribe.bin, push frames and pushes beside replies on one connection.

Builds and runs main.cpp (the endpoint and the wire), Stream.cpp (the TCP
Server, the push pump and the host's Subscriber on one connection) and
Watch.cpp (a watch by paths, each push decoded) and requires each one's exact
report; with --arm-cxx also
compiles it for Cortex-M7 (the device side builds without a heap) and holds
SubscriptionEndpoint::pump's frame to a ceiling. No board is used.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SOURCES = ['lib/telemetry/model/Adapter.cpp', 'lib/telemetry/abi/StructuredAbi.cpp',
           'lib/telemetry/encoded/ReadMany.cpp']
CHECKS = 47
STREAM_CHECKS = 21
WATCH_CHECKS = 36
STREAM_SOURCES = SOURCES + ['lib/integration/encoded/Dispatcher.cpp', 'lib/resource/protocol/Protocol.cpp']
PUMP_FRAME_CEILING = 320


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', required=True, type=Path)
    parser.add_argument('--cxx', default=os.environ.get('CXX', 'g++'))
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--arm-cxx', help='arm-none-eabi-g++ for the Cortex-M7 build of the device side')
    args = parser.parse_args()
    out = args.build_dir.resolve()
    if out == ROOT or (ROOT in out.parents and (ROOT / 'build') not in out.parents):
        parser.error('Use an output directory outside the checkout or under its ignored build/')
    out.mkdir(parents=True, exist_ok=True)
    compiler = Path(shutil.which(args.cxx) or args.cxx).absolute()
    environment = os.environ.copy()
    environment['PATH'] = str(compiler.parent) + os.pathsep + environment.get('PATH', '')
    environment.setdefault('UBSAN_OPTIONS', 'halt_on_error=1')
    report = {'compiler': str(compiler), 'sanitize': args.sanitize, 'completed': False}

    def run(command, label):
        started = time.monotonic()
        result = subprocess.run(list(map(str, command)), cwd=ROOT, env=environment, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, encoding='utf-8', errors='replace', timeout=600)
        (out / (label + '.log')).write_text(f'COMMAND {list(map(str, command))!r}\nEXIT {result.returncode}\n'
                                            f'SECONDS {time.monotonic() - started:.3f}\n{result.stdout}',
                                            encoding='utf-8')
        if result.returncode:
            raise RuntimeError(label + ' failed\n' + result.stdout[-6000:])
        print(label + ': pass', flush=True)
        return result.stdout

    try:
        common = ['-std=c++20', '-Wall', '-Wextra', '-Werror', '-pedantic-errors', '-fdiagnostics-color=never',
                  '-Ilib', '-Ilib/boost_pfr/include', '-Ilib/magic_enum']
        flags = [compiler, '-UNDEBUG', *common]
        flags += (['-O1', '-g', '-fno-omit-frame-pointer', '-fsanitize=address,undefined',
                   '-fno-sanitize-recover=all'] if args.sanitize else ['-O2'])
        program = out / ('push' + ('.exe' if os.name == 'nt' else ''))
        run([*flags, HERE / 'main.cpp', *SOURCES, '-o', program], 'build')
        text = run([program], 'execute')
        if f'Push: {CHECKS} checks, 0 failures' not in text:
            raise RuntimeError('The program did not report its checks:\n' + text)
        report['checks'] = CHECKS
        stream = out / ('push_stream' + ('.exe' if os.name == 'nt' else ''))
        run([*flags, HERE / 'Stream.cpp', *STREAM_SOURCES, '-o', stream], 'build-stream')
        text = run([stream], 'execute-stream')
        if f'Push stream: {STREAM_CHECKS} checks, 0 failures' not in text:
            raise RuntimeError('The stream program did not report its checks:\n' + text)
        report['stream_checks'] = STREAM_CHECKS
        watch = out / ('push_watch' + ('.exe' if os.name == 'nt' else ''))
        run([*flags, HERE / 'Watch.cpp', *SOURCES, '-o', watch], 'build-watch')
        text = run([watch], 'execute-watch')
        if f'Watch: {WATCH_CHECKS} checks, 0 failures' not in text:
            raise RuntimeError('The watch program did not report its checks:\n' + text)
        report['watch_checks'] = WATCH_CHECKS
        if args.arm_cxx:
            arm = Path(shutil.which(args.arm_cxx) or args.arm_cxx).absolute()
            frames = {}
            for optimization in ('O2', 'Os'):
                obj = out / f'push-{optimization}.o'
                run([arm, *common, '-mcpu=cortex-m7', '-mthumb', '-mfpu=fpv5-d16', '-mfloat-abi=hard',
                     '-fno-exceptions', '-fno-rtti', '-fstack-usage', '-' + optimization, '-c', HERE / 'main.cpp',
                     '-o', obj], 'arm-' + optimization)
                # pump() and the batched read it calls, if not inlined, add up.
                size = 0
                for line in obj.with_suffix('.su').read_text(encoding='utf-8').splitlines():
                    if re.search(r'SubscriptionEndpoint<Capacity>::(pump|readAll)\(.*Capacity = 32\]', line):
                        size += int(line.rsplit('\t', 2)[1])
                if size == 0:
                    raise RuntimeError(f'pump() not found in the stack usage at -{optimization}')
                if size > PUMP_FRAME_CEILING:
                    raise RuntimeError(f'pump() frame {size} B over {PUMP_FRAME_CEILING} B at -{optimization}')
                frames[optimization] = size
            report['arm_pump_frames'] = frames
            print(f'arm: pump() frames {frames}', flush=True)
            # The ready device server, a static object as firmware builds it:
            # no heap anywhere in it, and what it costs.
            obj = out / 'device-server-Os.o'
            run([arm, *common, '-mcpu=cortex-m7', '-mthumb', '-mfpu=fpv5-d16', '-mfloat-abi=hard',
                 '-fno-exceptions', '-fno-rtti', '-Os', '-ffunction-sections', '-fdata-sections', '-c',
                 HERE / 'DeviceServerArm.cpp', '-o', obj], 'arm-device-server')
            tools = arm.parent
            nm = tools / ('arm-none-eabi-nm' + arm.suffix)
            undefined = run([nm, '-u', '-C', obj], 'arm-device-server-symbols')
            heap = [line for line in undefined.splitlines()
                    if re.search(r'operator new|operator delete|\bmalloc\b|\bcalloc\b|\brealloc\b|\bfree\b', line)]
            if heap:
                raise RuntimeError('DeviceServer reaches the heap on Cortex-M7:\n' + '\n'.join(heap))
            sizes = run([tools / ('arm-none-eabi-size' + arm.suffix), obj], 'arm-device-server-size').splitlines()[-1].split()
            report['arm_device_server'] = {'text': int(sizes[0]), 'data': int(sizes[1]), 'bss': int(sizes[2])}
            print(f"arm: DeviceServer text {sizes[0]} B, data {sizes[1]} B, bss {sizes[2]} B, no heap", flush=True)
        report['completed'] = True
    except Exception as error:
        report['error'] = str(error)
        raise
    finally:
        (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(f'Push: {CHECKS} checks, stream {STREAM_CHECKS} checks, watch {WATCH_CHECKS} checks' +
          (', Cortex-M7 build' if args.arm_cxx else ''))


if __name__ == '__main__':
    main()
