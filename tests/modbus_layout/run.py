#!/usr/bin/env python3
"""Modbus maps decided at compile time: the layout, the lookups and the build refusals.

Builds Producer.cpp, whose Model carries every kind of Field Modbus maps, and
runs it: the maps it prints - automatic; scoped, pinned, scaled, low word first
and unit 7; read-only; read-only values as holding registers; locked; unlocked;
the Commands and Services alone - must be exactly the layout below, which
follows doc/ModbusMap.md (calls after every Field), and every address of
every run must find its run. Negative.cpp must build with CASE=0 and fail for
each other CASE with its own refusal. No board, no network.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SOURCES = ['lib/telemetry/model/Adapter.cpp', 'lib/telemetry/abi/StructuredAbi.cpp']

EXPECTED = """\
map automatic words=0 unit=0 largest=14 runs=17
  coil 0x0000 1 power/Relay rw auto served=0 scale=1
  discrete 0x0000 1 power/Alarm r auto served=0 scale=1
  input 0x0000 2 power/metrology/Voltage r auto served=0 scale=1
  input 0x0002 2 power/metrology/Current r auto served=0 scale=1
  input 0x0004 4 power/metrology/Energy r auto served=0 scale=1
  input 0x0008 1 adc/Tiny r auto served=0 scale=1
  input 0x0009 2 control/Reset#status r auto served=0 scale=1
  input 0x000b 2 control/Scale#response r auto served=0 scale=1
  input 0x000d 2 control/Scale#status r auto served=0 scale=1
  holding 0x0000 8 adc/Config rw auto served=0 scale=1
  holding 0x0008 4 adc/Taps rw auto served=0 scale=1
  holding 0x000c 4 adc/Counter rw auto served=0 scale=1
  holding 0x0010 1 adc/State rw auto served=0 scale=1
  holding 0x0011 1 adc/Level rw auto served=0 scale=1
  holding 0x0012 1 control/Reset#call rw auto served=0 scale=1
  holding 0x0013 3 control/Scale#request rw auto served=0 scale=1
  holding 0x0016 1 control/Scale#call rw auto served=0 scale=1
map shaped words=1 unit=7 largest=14 runs=6
  coil 0x0000 1 power/Relay rw auto served=0 scale=1
  discrete 0x0000 1 power/Alarm r auto served=0 scale=1
  input 0x3000 2 power/metrology/Voltage r pin served=0 scale=1
  input 0x3002 1 power/metrology/Current r auto served=4 scale=0.01
  holding 0x0010 4 adc/Taps rw pin served=0 scale=1
  holding 0x0014 8 adc/Config rw auto served=0 scale=1
map readOnly words=0 unit=0 largest=14 runs=11
  discrete 0x0000 1 power/Relay r auto served=0 scale=1
  discrete 0x0001 1 power/Alarm r auto served=0 scale=1
  input 0x0000 2 power/metrology/Voltage r auto served=0 scale=1
  input 0x0002 2 power/metrology/Current r auto served=0 scale=1
  input 0x0004 4 power/metrology/Energy r auto served=0 scale=1
  input 0x0008 8 adc/Config r auto served=0 scale=1
  input 0x0010 4 adc/Taps r auto served=0 scale=1
  input 0x0014 4 adc/Counter r auto served=0 scale=1
  input 0x0018 1 adc/State r auto served=0 scale=1
  input 0x0019 1 adc/Level r auto served=0 scale=1
  input 0x001a 1 adc/Tiny r auto served=0 scale=1
map asHolding words=0 unit=0 largest=14 runs=17
  coil 0x0000 1 power/Relay rw auto served=0 scale=1
  discrete 0x0000 1 power/Alarm r auto served=0 scale=1
  holding 0x0000 2 power/metrology/Voltage r auto served=0 scale=1
  holding 0x0002 2 power/metrology/Current r auto served=0 scale=1
  holding 0x0004 4 power/metrology/Energy r auto served=0 scale=1
  holding 0x0008 8 adc/Config rw auto served=0 scale=1
  holding 0x0010 4 adc/Taps rw auto served=0 scale=1
  holding 0x0014 4 adc/Counter rw auto served=0 scale=1
  holding 0x0018 1 adc/State rw auto served=0 scale=1
  holding 0x0019 1 adc/Level rw auto served=0 scale=1
  holding 0x001a 1 adc/Tiny r auto served=0 scale=1
  holding 0x001b 1 control/Reset#call rw auto served=0 scale=1
  holding 0x001c 2 control/Reset#status r auto served=0 scale=1
  holding 0x001e 3 control/Scale#request rw auto served=0 scale=1
  holding 0x0021 1 control/Scale#call rw auto served=0 scale=1
  holding 0x0022 2 control/Scale#response r auto served=0 scale=1
  holding 0x0024 2 control/Scale#status r auto served=0 scale=1
map locked words=0 unit=0 largest=14 runs=17
  coil 0x0000 1 power/Relay rw auto served=0 scale=1
  discrete 0x0000 1 power/Alarm r auto served=0 scale=1
  input 0x0000 4 power/metrology/Energy r lock served=0 scale=1
  input 0x3000 2 power/metrology/Voltage r pin served=0 scale=1
  input 0x3002 2 power/metrology/Current r auto served=0 scale=1
  input 0x3004 1 adc/Tiny r auto served=0 scale=1
  input 0x3005 2 control/Reset#status r auto served=0 scale=1
  input 0x3007 2 control/Scale#response r auto served=0 scale=1
  input 0x3009 2 control/Scale#status r auto served=0 scale=1
  holding 0x0100 8 adc/Config rw lock served=0 scale=1
  holding 0x0203 4 adc/Taps rw auto served=0 scale=1
  holding 0x0207 4 adc/Counter rw auto served=0 scale=1
  holding 0x020b 1 adc/State rw auto served=0 scale=1
  holding 0x020c 1 adc/Level rw auto served=0 scale=1
  holding 0x020d 1 control/Reset#call rw auto served=0 scale=1
  holding 0x020e 3 control/Scale#request rw auto served=0 scale=1
  holding 0x0211 1 control/Scale#call rw auto served=0 scale=1
map unlocked words=0 unit=0 largest=14 runs=17
  coil 0x0000 1 power/Relay rw auto served=0 scale=1
  discrete 0x0000 1 power/Alarm r auto served=0 scale=1
  input 0x0000 2 power/metrology/Voltage r auto served=0 scale=1
  input 0x0002 2 power/metrology/Current r auto served=0 scale=1
  input 0x0004 4 power/metrology/Energy r auto served=0 scale=1
  input 0x0008 1 adc/Tiny r auto served=0 scale=1
  input 0x0009 2 control/Reset#status r auto served=0 scale=1
  input 0x000b 2 control/Scale#response r auto served=0 scale=1
  input 0x000d 2 control/Scale#status r auto served=0 scale=1
  holding 0x0000 8 adc/Config rw auto served=0 scale=1
  holding 0x0008 4 adc/Taps rw auto served=0 scale=1
  holding 0x000c 4 adc/Counter rw auto served=0 scale=1
  holding 0x0010 1 adc/State rw auto served=0 scale=1
  holding 0x0011 1 adc/Level rw auto served=0 scale=1
  holding 0x0012 1 control/Reset#call rw auto served=0 scale=1
  holding 0x0013 3 control/Scale#request rw auto served=0 scale=1
  holding 0x0016 1 control/Scale#call rw auto served=0 scale=1
map calls words=0 unit=0 largest=0 runs=6
  input 0x4000 2 control/Scale#response r pin served=0 scale=1
  input 0x4002 2 control/Scale#status r pin served=0 scale=1
  input 0x4004 2 control/Reset#status r auto served=0 scale=1
  holding 0x4000 3 control/Scale#request rw pin served=0 scale=1
  holding 0x4003 1 control/Scale#call rw pin served=0 scale=1
  holding 0x4004 1 control/Reset#call rw auto served=0 scale=1
lookups ok
"""

REFUSALS = {
    1: 'pathNamesNothing', 2: 'pinNamesMember', 3: 'scaleNamesMember', 4: 'pinsOverlap',
    5: 'mapPastLastAddress', 6: 'scaleOnNonNumber', 7: 'scaleOnNonNumber', 8: 'scaleNotPositive',
    9: 'scaleNotPositive', 10: 'optionWrittenTwice', 11: 'optionWrittenTwice', 12: 'optionOutsideScope',
    13: 'addressOutOfRange', 14: 'pathNamesNothing', 15: 'pathNamesNothing', 16: 'optionWrittenTwice',
    17: 'lockOverlaps', 18: 'lockOverlaps', 19: 'lockLineEmpty', 20: 'lockLineEmpty', 21: 'optionWrittenTwice',
    22: 'scaleOnCall', 23: 'optionOutsideScope', 24: 'mapPastLastAddress', 25: 'pinsOverlap',
    26: 'pathNamesNothing', 27: 'vendorNotAscii', 28: 'vendorNotAscii', 29: 'optionWrittenTwice',
}


def flags(compiler, sanitize):
    result = [compiler, '-std=c++20', '-Wall', '-Wextra', '-Werror', '-pedantic-errors',
              '-fdiagnostics-color=never', '-I' + str(ROOT / 'lib'),
              '-I' + str(ROOT / 'lib/boost_pfr/include'), '-I' + str(ROOT / 'lib/magic_enum')]
    if sanitize:
        result += ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-g']
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cxx', default=os.environ.get('CXX', 'g++'))
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    compiler = shutil.which(args.cxx) or args.cxx
    out = args.build_dir.resolve()
    out.mkdir(parents=True, exist_ok=True)

    program = out / ('producer.exe' if os.name == 'nt' else 'producer')
    build = subprocess.run(flags(compiler, args.sanitize) + [str(HERE / 'Producer.cpp')] +
                           [str(ROOT / s) for s in SOURCES] + ['-o', str(program)],
                           capture_output=True, text=True)
    if build.returncode:
        sys.exit('Producer.cpp failed to build:\n' + build.stderr[-6000:])
    ran = subprocess.run([str(program)], capture_output=True, text=True)
    printed = ran.stdout.replace('\r\n', '\n')
    if ran.returncode or printed != EXPECTED:
        expected, got = EXPECTED.splitlines(), printed.splitlines()
        for i in range(max(len(expected), len(got))):
            a = expected[i] if i < len(expected) else '<none>'
            b = got[i] if i < len(got) else '<none>'
            if a != b:
                print(f'line {i + 1}: expected {a!r}\n         got      {b!r}')
                break
        sys.exit('the maps differ from the layout of doc/ModbusMap.md' + (ran.stderr and '\n' + ran.stderr))
    maps = sum(line.startswith('map ') for line in EXPECTED.splitlines())
    runs = sum(line.startswith('  ') for line in EXPECTED.splitlines())
    print(f'layout: {maps} maps, {runs} runs as expected; every address finds its run')

    accepted = subprocess.run(flags(compiler, False) + ['-fsyntax-only', '-DCASE=0', str(HERE / 'Negative.cpp')],
                              capture_output=True, text=True)
    if accepted.returncode:
        sys.exit('CASE=0 must build:\n' + accepted.stderr[-4000:])
    for case, refusal in REFUSALS.items():
        result = subprocess.run(flags(compiler, False) + ['-fsyntax-only', f'-DCASE={case}', str(HERE / 'Negative.cpp')],
                                capture_output=True, text=True)
        if result.returncode == 0:
            sys.exit(f'CASE={case} built; it must be refused with {refusal}')
        if not re.search(refusal, result.stderr):
            sys.exit(f'CASE={case} was refused without {refusal}:\n' + result.stderr[-3000:])
        print(f'refused-{case}: {refusal}')
    maps = sum(line.startswith('map ') for line in EXPECTED.splitlines())
    print(f'Modbus layout: {maps} maps as designed, {len(REFUSALS)} build refusals')


if __name__ == '__main__':
    main()
