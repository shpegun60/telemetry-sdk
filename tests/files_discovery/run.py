#!/usr/bin/env python3
"""The portable descriptor discovery: a real DeviceServer, heap trapped, and a Cortex-M7 object.

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
EXE = '.exe' if os.name == 'nt' else ''
# What a heap-free, exception-free client object may not reference.
FORBIDDEN_SYMBOLS = r'operator new|operator delete|\b(?:malloc|calloc|realloc|free)\b|__throw_|__cxa_'
# Measured with arm-none-eabi GCC 13.2.1 on 2026-12-13: O2 code 3448 / stack 200, Os 3190 / 216
# (code: every .text section of the object; stack: telemetry_discover's frame). Headroom kept.
BUDGETS = {'-O2': dict(code=4608, stack=320), '-Os': dict(code=4096, stack=320)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cxx', default=os.environ.get('CXX', 'g++'))
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--arm-cxx')
    args = parser.parse_args()
    output = args.build_dir.resolve()
    if output == ROOT or ROOT in output.parents:
        parser.error('Build directory must be outside the source checkout')
    output.mkdir(parents=True, exist_ok=True)
    compiler = shutil.which(args.cxx) or args.cxx
    flags = [compiler, '-std=c++20', '-O2', '-Wall', '-Wextra', '-Werror', '-pedantic-errors',
             '-Ilib', '-Ilib/boost_pfr/include', '-Ilib/magic_enum']
    if args.sanitize:
        flags += ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']
    commands = []

    def run(command, label, expected=0):
        command = list(map(str, command))
        result = subprocess.run(command, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, encoding='utf-8', errors='replace', timeout=300)
        (output / (label + '.log')).write_text(
            f'COMMAND {command!r}\nEXIT {result.returncode}\n{result.stdout}', encoding='utf-8')
        commands.append(dict(label=label, command=command, returncode=result.returncode))
        if result.returncode != expected:
            raise RuntimeError(f'{label} exited {result.returncode}, expected {expected}\n{result.stdout}')
        print(f'{label}: pass', flush=True)
        return result.stdout

    def closure(text):
        return [Path(part).resolve() for part in text.replace('\\\n', ' ').split()[1:] if Path(part).is_file()]

    run([compiler, '--version'], 'compiler')
    # The portable discovery alone: no Qt, no Telemetry umbrella, no client or device stack.
    portable = run(flags + ['-MM', HERE / 'Arm.cpp'], 'portable-dependencies')
    if re.search(r'(?:^|[/\\])(?:Qt\w*|integration[/\\](?:qt|tcp|dynamic)|client)[/\\]|Telemetry\.hpp', portable):
        raise RuntimeError('The portable discovery reaches Qt, a transport, a client or the Telemetry umbrella')
    sources = set(closure(portable)) | set(closure(run(flags + ['-MM', HERE / 'Discovery.cpp'], 'host-dependencies')))
    sources.update(path for path in HERE.iterdir() if path.is_file())

    def hashes():
        return {str(path.relative_to(ROOT) if path.is_relative_to(ROOT) else path):
                hashlib.sha256(path.read_bytes()).hexdigest() for path in sorted(sources) if path.is_file()}

    before = hashes()
    device = ROOT / 'lib/telemetry/DeviceSources.cpp'
    program = output / ('Discovery' + EXE)
    run(flags + [HERE / 'Discovery.cpp', device, '-o', program], 'build-Discovery')
    text = run([program], 'execute-Discovery')
    count = re.search(r'^Discovery: (\d+) checks, 0 failures$', text, re.M)
    if not count or int(count[1]) < 120:
        raise RuntimeError('Discovery: runtime check count is absent or below its floor')
    control = output / ('DiscoveryHeapControl' + EXE)
    run(flags + ['-DDISCOVERY_HEAP_CONTROL', HERE / 'Discovery.cpp', device, '-o', control], 'build-heap-control')
    if 'runtime heap allocation refused' not in run([control], 'execute-heap-control', expected=86):
        raise RuntimeError('The heap negative control did not reach the trap')
    summary = dict(passed=False, checks=int(count[1]), heap_control_exit=86, commands=commands)

    if args.arm_cxx:
        arm = shutil.which(args.arm_cxx) or args.arm_cxx
        tools = {name: arm.replace('g++', name) for name in ('nm', 'size')}
        run([arm, '--version'], 'arm-compiler')
        summary['arm'] = {}
        for level, budget in BUDGETS.items():
            stem = 'Arm' + level[1:]
            image = output / (stem + '.o')
            run([arm, '-std=c++20', level, '-Wall', '-Wextra', '-Werror', '-pedantic-errors', '-Ilib',
                 '-mcpu=cortex-m7', '-mthumb', '-fno-exceptions', '-fno-rtti', '-ffunction-sections',
                 '-fdata-sections', '-fstack-usage', '-c', HERE / 'Arm.cpp', '-o', image], 'arm-compile-' + stem)
            symbols = run([tools['nm'], '-uC', image], 'arm-symbols-' + stem)
            if re.search(FORBIDDEN_SYMBOLS, symbols):
                raise RuntimeError(f'{stem}: the object references allocation or exception support\n{symbols}')
            sizes = run([tools['size'], '-A', image], 'arm-size-' + stem)
            code = sum(int(match[1]) for match in re.finditer(r'^\.text\S*\s+(\d+)', sizes, re.M))
            usage = (output / (stem + '.su')).read_text()
            stack = max(int(match[1]) for match in re.finditer(r'telemetry_discover\S*\s+(\d+)', usage))
            if code > budget['code'] or stack > budget['stack']:
                raise RuntimeError(f'{stem}: code {code} / stack {stack} over budget {budget}')
            summary['arm'][level] = dict(code=code, stack=stack, budget=budget)
            print(f'{stem}: code {code} bytes, telemetry_discover stack {stack} bytes', flush=True)

    if hashes() != before:
        raise RuntimeError('Discovery source inputs changed during qualification')
    summary.update(passed=True, source_sha256=before)
    (output / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n', encoding='utf-8')
    print('Discovery checks passed:', summary['checks'], flush=True)


if __name__ == '__main__':
    main()
