#!/usr/bin/env python3
"""Run Check.cpp with 32-bit size_t: the parsers fed lengths and counts that wrapped (MIT).

The host build (64-bit size_t) always runs. The 32-bit build is arm-none-eabi-g++ for a
Cortex-A/M-class 32-bit target in ARM state, no libc, run by qemu-arm (user mode) through
its own _start; --arm-cxx and --qemu name them. A 32-bit run is skipped with a notice, never
silently passed, when either is missing unless --require-32 is given.
"""
import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
INCLUDES = ['-I' + str(ROOT / 'lib'), '-I' + str(ROOT / 'lib/boost_pfr/include'), '-I' + str(ROOT / 'lib/magic_enum')]
COMMON = ['-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror', '-fdiagnostics-color=never', *INCLUDES]


def run(command):
    print('+', ' '.join(map(str, command)), flush=True)
    result = subprocess.run(command, capture_output=True, text=True)
    sys.stdout.write(result.stdout + result.stderr)
    return result.returncode


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cxx', default=os.environ.get('CXX', 'g++'))
    parser.add_argument('--arm-cxx', default=shutil.which('arm-none-eabi-g++'))
    parser.add_argument('--qemu', default=shutil.which('qemu-arm'))
    parser.add_argument('--require-32', action='store_true')
    parser.add_argument('--build-dir', type=Path, required=True)
    args = parser.parse_args()
    out = args.build_dir.resolve()
    out.mkdir(parents=True, exist_ok=True)
    source = HERE / 'Check.cpp'
    host = out / ('wire_bounds32_host' + ('.exe' if os.name == 'nt' else ''))
    if run([args.cxx, *COMMON, source, '-o', host]) or run([host]):
        return 1
    if not args.arm_cxx or not args.qemu:
        print('wire_bounds32: 32-bit run SKIPPED (needs arm-none-eabi-g++ and qemu-arm)')
        return 1 if args.require_32 else 0
    elf = out / 'wire_bounds32_arm.elf'
    if run([args.arm_cxx, *COMMON, '-march=armv7-a', '-marm', '-nostdlib', '-static',
            '-fno-exceptions', '-fno-rtti', '-fno-threadsafe-statics', source, '-o', elf, '-lgcc']):
        return 1
    if run([args.qemu, elf]):
        print('wire_bounds32: the 32-bit run FAILED')
        return 1
    print('wire_bounds32: host and 32-bit runs passed')
    return 0


if __name__ == '__main__':
    sys.exit(main())
