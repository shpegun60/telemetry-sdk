#!/usr/bin/env python3
"""Fields bound straight to variables: host checks, refusals and Cortex-M7 code.

Builds and runs main.cpp (reads, writes, hooks, guards, paths, encoded
dispatch, descriptor bytes) and requires its exact report; compiles
Negative.cpp with CASE=0, which must build, and with every refused CASE,
each of which must fail with its own message; with --arm-cxx, compiles
Arm.cpp for Cortex-M7 at -O2 and -Os and requires each member read by path
to disassemble to the same instructions and relocations as the direct load,
a setting's write as the same check written by hand, and a control pair that
differs to be told apart. No board is used.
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
ROOT = HERE.parents[2]
SOURCES = ['lib/telemetry/model/Adapter.cpp', 'lib/telemetry/abi/StructuredAbi.cpp']
CHECKS = 45
REFUSALS = {
    1: 'A Field binds a variable that outlives it, not a temporary value',
    2: 'A Field cannot bind a volatile variable',
    3: 'A check or a notification needs a variable that can be written',
    4: 'A check or a notification needs a variable that can be written',
    5: "A variable Field's check must return telemetry::WriteResult",
    6: "A variable Field's check must accept the variable's type",
    7: "A variable Field's notification must return void",
    8: 'Structured endpoints must be noexcept',
    9: 'A guard needs lock\\(\\) and unlock\\(\\), both noexcept',
    10: r'(?:no matching|no viable|constraints not satisfied).*\bguarded\b',
    11: r'setting\(\) needs a variable that can be written',
    12: r'setting<low, high>\(\): low is greater than high',
    13: 'boundDoesNotFitType',
    14: r'setting\(\) takes a number or an array of numbers',
    15: r'A setting\(\) has its range already',
    16: r'A setting\(\) already has its check, the range',
    17: 'A Field binds a variable that outlives it, not a temporary value',
    18: r'setting<low, high, getter, setter>\(\): the range comes first',
    19: r'Field setter must return telemetry::WriteResult, or void for always Applied',
    20: r'setting\(\) takes a number or an array of numbers',
    21: r'A setting\(\) has its range already',
    22: r'a Field with a setter checks in it',
    23: r'setting<low, high>\(\): low is greater than high',
}
PAIRS = [('rate_direct', 'rate_variable'), ('rate_direct', 'rate_getter'),
         ('gain_direct', 'gain_variable'), ('sequence_direct', 'sequence_variable'),
         ('offset_direct', 'offset_variable'), ('gain_by_hand', 'gain_setting'),
         ('speed_by_hand', 'speed_setting')]
CONTROL = ('rate_direct', 'sequence_direct')


def body(disassembly, name):
    """Instructions and relocations of one function, without addresses or comments."""
    match = re.search(rf'^[0-9a-f]+ <{re.escape(name)}>:\n(.*?)(?=^[0-9a-f]+ <|^Disassembly of section |\Z)',
                      disassembly, re.M | re.S)
    if match is None:
        raise RuntimeError('Missing ARM root: ' + name)
    result = []
    for line in match[1].splitlines():
        relocation = re.match(r'\s*[0-9a-f]+:\s+(R_ARM_\S+)\s+(\S+)', line)
        if relocation:
            target = relocation[2]
            result.append(('reloc', relocation[1], '$self' if name in target else target))
            continue
        instruction = re.match(r'\s*[0-9a-f]+:\s+(?:[0-9a-f]{4,8}\s+)+([a-z][a-z0-9.]*)\s*(.*)', line)
        if instruction:
            operands = re.split(r'\s*[;@]', instruction[2], maxsplit=1)[0].strip()
            operands = re.sub(r'\b[0-9a-f]+ <[^>]*>', '<target>', operands)
            result.append((instruction[1].removesuffix('.w').removesuffix('.n'), operands))
    if not result:
        raise RuntimeError('Empty ARM root: ' + name)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', required=True, type=Path)
    parser.add_argument('--cxx', default=os.environ.get('CXX', 'g++'))
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--arm-cxx', help='arm-none-eabi-g++ for the Cortex-M7 code comparison')
    args = parser.parse_args()
    out = args.build_dir.resolve()
    if out == ROOT or (ROOT in out.parents and (ROOT / 'build') not in out.parents):
        parser.error('Use an output directory outside the checkout or under its ignored build/')
    out.mkdir(parents=True, exist_ok=True)
    compiler = Path(shutil.which(args.cxx) or args.cxx).absolute()
    report = {'compiler': str(compiler), 'sanitize': args.sanitize, 'refusals': {}, 'arm': {},
              'completed': False}
    environment = os.environ.copy()
    environment['PATH'] = str(compiler.parent) + os.pathsep + environment.get('PATH', '')
    environment.setdefault('UBSAN_OPTIONS', 'halt_on_error=1')

    def run(command, label, expect_failure=False):
        started = time.monotonic()
        result = subprocess.run(list(map(str, command)), cwd=ROOT, env=environment,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                encoding='utf-8', errors='replace', timeout=600)
        (out / (label + '.log')).write_text(
            f'COMMAND {list(map(str, command))!r}\nEXIT {result.returncode}\n'
            f'SECONDS {time.monotonic() - started:.3f}\n{result.stdout}', encoding='utf-8')
        if bool(result.returncode) != expect_failure:
            raise RuntimeError(label + (' compiled, but must be refused\n' if expect_failure else ' failed\n') +
                               result.stdout[-6000:])
        print(label + ': pass', flush=True)
        return result.stdout

    try:
        common = ['-std=c++20', '-Wall', '-Wextra', '-Werror', '-pedantic-errors', '-fdiagnostics-color=never',
                  '-Ilib', '-Ilib/boost_pfr/include', '-Ilib/magic_enum']
        flags = [compiler, '-UNDEBUG', *common]
        flags += (['-O1', '-g', '-fno-omit-frame-pointer', '-fsanitize=address,undefined',
                   '-fno-sanitize-recover=all'] if args.sanitize else ['-O2'])
        program = out / ('field_variables' + ('.exe' if os.name == 'nt' else ''))
        run([*flags, HERE / 'main.cpp', *SOURCES, '-o', program], 'build')
        output = run([program], 'execute')
        if f'Field variables: {CHECKS} checks, 0 failures' not in output:
            raise RuntimeError('The program did not report its checks:\n' + output)
        report['checks'] = CHECKS
        # Without the attributes the client is shown no range; the device keeps it all the same.
        bare = out / ('field_variables_bare' + ('.exe' if os.name == 'nt' else ''))
        run([*flags, '-DTELEMETRY_VALUE_LIMITS=0', HERE / 'main.cpp', *SOURCES, '-o', bare], 'build-bare')
        if f'Field variables: {CHECKS} checks, 0 failures' not in run([bare], 'execute-bare'):
            raise RuntimeError('The program without value limits did not report its checks')

        run([compiler, *common, '-DCASE=0', '-fsyntax-only', HERE / 'Negative.cpp'], 'accepted')
        for case, message in REFUSALS.items():
            text = run([compiler, *common, f'-DCASE={case}', '-fsyntax-only', HERE / 'Negative.cpp'],
                       f'refused-{case}', expect_failure=True)
            if not re.search(message, text):
                raise RuntimeError(f'CASE {case} was refused without its message {message!r}:\n{text[-4000:]}')
            report['refusals'][case] = message

        if args.arm_cxx:
            arm = Path(shutil.which(args.arm_cxx) or args.arm_cxx).absolute()
            objdump = arm.with_name(arm.name.replace('g++', 'objdump'))
            target = run([arm, '-dumpmachine'], 'arm-target').strip()
            if target != 'arm-none-eabi':
                raise RuntimeError('Not an arm-none-eabi compiler: ' + target)
            arm_flags = [arm, *common, '-mcpu=cortex-m7', '-mthumb', '-mfpu=fpv5-d16', '-mfloat-abi=hard',
                         '-fno-exceptions', '-fno-rtti', '-ffunction-sections', '-c']
            for optimization in ('O2', 'Os'):
                obj = out / f'Arm-{optimization}.o'
                run([*arm_flags, '-' + optimization, HERE / 'Arm.cpp', '-o', obj], 'arm-' + optimization)
                disassembly = run([objdump, '-dr', obj], 'arm-objdump-' + optimization)
                for direct, through in PAIRS:
                    if body(disassembly, direct) != body(disassembly, through):
                        raise RuntimeError(f'-{optimization}: {through} is not the code of {direct}:\n'
                                           f'{body(disassembly, direct)}\n{body(disassembly, through)}')
                if body(disassembly, CONTROL[0]) == body(disassembly, CONTROL[1]):
                    raise RuntimeError(f'-{optimization}: the control pair {CONTROL} was not told apart')
                report['arm'][optimization] = {direct + '=' + through: len(body(disassembly, direct))
                                               for direct, through in PAIRS}
                print(f'arm-{optimization}: {len(PAIRS)} pairs the same code, the control told apart', flush=True)
        report['completed'] = True
    except Exception as error:
        report['error'] = str(error)
        raise
    finally:
        (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(f"Field variables: {CHECKS} checks, {len(REFUSALS)} refusals" +
          (f", Cortex-M7 code at {', '.join(report['arm'])}" if report['arm'] else ''))


if __name__ == '__main__':
    main()
