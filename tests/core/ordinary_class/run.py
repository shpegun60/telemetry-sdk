#!/usr/bin/env python3
"""A class that knows nothing of telemetry, bound as it is.

Builds Shapes.hpp's Model four ways - exceptions on and off, its functions
without noexcept and with it - against library sources built with the
defaults, and requires every binding to answer: a setter that returns nothing
with Applied. An exception that leaves a bound function must end the program.
Negative.cpp holds what stays refused, by its message and the way out it
names, and what is refused only where noexcept is asked for. With --arm-cxx
the same programs are linked for Cortex-M7. No board is used. MIT.
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
CHECKS = 129
SWITCH = '-DTELEMETRY_REQUIRE_NOEXCEPT='
# Name, how the class is written, what the build says.
BUILDS = {
    'exceptions, as written': [SWITCH + '0'],
    'exceptions, noexcept': ['-DSHAPE=noexcept'],
    'no exceptions, as written': ['-fno-exceptions'],
    'no exceptions, noexcept': ['-fno-exceptions', '-DSHAPE=noexcept'],
}
BIND = 'bind a function or lambda that '
ALWAYS = {
    1: 'Field setter must return telemetry::WriteResult, or void for always Applied: ' + BIND + 'turns any other answer',
    2: 'Field setter must accept the exact getter type by value or const reference: ' + BIND + 'takes it and converts',
    3: "A variable Field's check must return telemetry::WriteResult: Applied lets the write go on",
    4: 'A Command returns telemetry::CommandResult, or void for always Executed: ' + BIND + 'turns any other answer',
    5: 'Endpoint method cannot be called on this owner: a const owner takes const methods only',
    6: 'pointers and other references are unsupported: ' + BIND + 'returns the value',
    7: 'Use one request structure instead of multiple parameters',
    8: 'Command request must be an aggregate struct or void: put a single value in a struct of its own',
    9: 'A guard needs lock() and unlock(): put a guard with other names in a small struct',
    10: 'Field getter must take no arguments: ' + BIND + 'calls it with them',
    11: 'Rvalue-qualified owner methods are unsupported: ' + BIND + 'calls the method',
    12: 'Volatile owner methods are unsupported: ' + BIND + 'calls the method',
    13: 'Service response must be an aggregate struct or void: put a single value in a struct of its own',
}
# Clang stops at the binding's own words, GCC goes on to the endpoint's.
WAY_OUT = r': write noexcept after (the|its|their) parameters, or set TELEMETRY_REQUIRE_NOEXCEPT to 0'
WORD = r'(Structured endpoints|Endpoint method|Endpoint callable) must be noexcept[^:]*' + WAY_OUT
WHERE_ASKED = {**{case: WORD for case in [*range(20, 31), 32]},
               31: r'A guard needs lock\(\) and unlock\(\), both noexcept' + WAY_OUT}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', required=True, type=Path)
    parser.add_argument('--cxx', default=os.environ.get('CXX', 'g++'))
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--arm-cxx', help='arm-none-eabi-g++: link the programs for Cortex-M7')
    args = parser.parse_args()
    out = args.build_dir.resolve()
    if out == ROOT or (ROOT in out.parents and (ROOT / 'build') not in out.parents):
        parser.error('Use an output directory outside the checkout or under its ignored build/')
    out.mkdir(parents=True, exist_ok=True)
    compiler = Path(shutil.which(args.cxx) or args.cxx).absolute()
    environment = dict(os.environ)
    environment['PATH'] = str(compiler.parent) + os.pathsep + environment.get('PATH', '')
    environment.setdefault('UBSAN_OPTIONS', 'halt_on_error=1')
    report = {'compiler': str(compiler), 'sanitize': args.sanitize, 'builds': {}, 'refusals': {}, 'arm': {},
              'completed': False}

    def run(label, command, expected=0):
        command = list(map(str, command))
        result = subprocess.run(command, cwd=ROOT, env=environment, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, encoding='utf-8', errors='replace', timeout=600)
        name = re.sub(r'[^a-z0-9]+', '-', label.lower())
        (out / (name + '.log')).write_text(f'COMMAND {command!r}\nEXIT {result.returncode}\n{result.stdout}',
                                           encoding='utf-8')
        if (result.returncode == 0) != (expected == 0) or expected > 1 and result.returncode != expected:
            raise RuntimeError(f'{label}: exit {result.returncode}\n{result.stdout[-6000:]}')
        return result.stdout

    common = ['-std=c++20', '-Wall', '-Wextra', '-Werror', '-pedantic-errors', '-fdiagnostics-color=never',
              '-fmessage-length=0', '-Ilib', '-Ilib/boost_pfr/include', '-Ilib/magic_enum']
    flags = [compiler, '-UNDEBUG', *common]
    flags += (['-O1', '-g', '-fno-omit-frame-pointer', '-fsanitize=address,undefined',
               '-fno-sanitize-recover=all'] if args.sanitize else ['-O2'])
    try:
        library = out / 'library.o'
        run('library', [*flags, '-c', 'lib/telemetry/DeviceSources.cpp', '-o', library])
        for name, extra in BUILDS.items():
            program = out / (re.sub(r'[^a-z]+', '-', name) + ('.exe' if os.name == 'nt' else ''))
            run('build ' + name, [*flags, *extra, HERE / 'main.cpp', library, '-o', program])
            output = run('execute ' + name, [program])
            if f'Ordinary class: {CHECKS} checks, 0 failures' not in output:
                raise RuntimeError(f'{name}: the program did not report its checks\n{output}')
            if extra == [SWITCH + '0']:
                for how in ('native', 'encoded', 'command'):
                    if 'terminated' not in run('an exception leaves, ' + how, [program, how], expected=3):
                        raise RuntimeError(f'{name}: an exception left a {how} call without ending the program')
            report['builds'][name] = CHECKS
            print(f'{name}: {CHECKS} checks', flush=True)

        negative = [compiler, *common, '-fsyntax-only', HERE / 'Negative.cpp']

        def refused(label, case, message, extra):
            text = run(f'refused {case} {label}', [*negative, f'-DCASE={case}', *extra], expected=1)
            if not re.search(message, text):
                raise RuntimeError(f'CASE {case}, {label}: refused without its message {message!r}\n{text[-4000:]}')

        for label, extra in (('exceptions', []), ('no exceptions', ['-fno-exceptions'])):
            run('accepted, ' + label, [*negative, '-DCASE=0', *extra])
            for case, message in ALWAYS.items():
                refused(label, case, re.escape(message), extra)
        # The word is asked for with exceptions on, or when the switch says so.
        for case, message in WHERE_ASKED.items():
            refused('exceptions', case, message, [])
            refused('no exceptions, asked', case, message, ['-fno-exceptions', SWITCH + '1'])
            run(f'accepted {case}, no exceptions', [*negative, f'-DCASE={case}', '-fno-exceptions'])
            run(f'accepted {case}, not asked', [*negative, f'-DCASE={case}', SWITCH + '0'])
        refused('a switch of 2', 0, 'TELEMETRY_REQUIRE_NOEXCEPT must be 0 or 1', [SWITCH + '2'])
        report['refusals'] = {**ALWAYS, **WHERE_ASKED}
        print(f'{len(ALWAYS)} refusals always, {len(WHERE_ASKED)} only where noexcept is asked for', flush=True)

        if args.arm_cxx:
            arm = Path(shutil.which(args.arm_cxx) or args.arm_cxx).absolute()
            if run('arm target', [arm, '-dumpmachine']).strip() != 'arm-none-eabi':
                raise RuntimeError('Not an arm-none-eabi compiler: ' + str(arm))
            size = arm.with_name(arm.name.replace('g++', 'size'))
            target = [arm, *common, '-mcpu=cortex-m7', '-mthumb', '-mfpu=fpv5-d16', '-mfloat-abi=hard', '-fno-rtti',
                      '-ffunction-sections', '-fdata-sections', '-Os']
            for name, extra in BUILDS.items():
                image = out / ('arm-' + re.sub(r'[^a-z]+', '-', name) + '.elf')
                run('arm ' + name, [*target, *extra, HERE / 'main.cpp', 'lib/telemetry/DeviceSources.cpp',
                                    '--specs=nano.specs', '--specs=nosys.specs', '-Wl,--gc-sections',
                                    '-Wl,--no-warnings', '-o', image])
                fields = run('arm size ' + name, [size, image]).splitlines()[1].split()
                report['arm'][name] = dict(zip(('text', 'data', 'bss'), map(int, fields[:3])))
            # Where nothing can be thrown the word changes no byte.
            if report['arm']['no exceptions, as written'] != report['arm']['no exceptions, noexcept']:
                raise RuntimeError('noexcept changes the Cortex-M7 image without exceptions: ' + str(report['arm']))
            print('Cortex-M7: ' + ', '.join(f"{name} {size['text']}" for name, size in report['arm'].items()), flush=True)
        report['completed'] = True
    except Exception as error:
        report['error'] = str(error)
        raise
    finally:
        (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(f'Ordinary class: {len(BUILDS)} builds, {CHECKS} checks each, {len(ALWAYS) + len(WHERE_ASKED)} refusals')


if __name__ == '__main__':
    main()
