#!/usr/bin/env python3
"""Every image of this example for the real processor, and what my_device/README.md says. MIT.

Builds the example, its ReadMany variant, MyDevice.hpp three ways - as it is, with
a setter that waits, and with the lines of the page in it - the showcase, and the two
images of measure/. None may hold an allocator, and each says how much flash it leaves:
with less than LEAST_LEFT the check fails, before the linker would. Then it makes each
mistake of the page's table and looks for the words the page promises in what the
compiler says. No board, programmer or port is touched.
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

import readme_lines

EXAMPLE = Path(__file__).resolve().parents[1]
ROOT = EXAMPLE.parents[1]
FLASH_BYTES = 64 * 1024
RAM_BYTES = 456 * 1024
LEAST_LEFT = 2048
IMAGE = 'telemetry-nucleo-h7s3.elf'
ALLOCATOR = re.compile(r'\b(operator new|operator delete|malloc|calloc|realloc|free|_sbrk)\b')

# What the page's table says -> the additions to MyDevice.hpp that make the compiler say it.
MISTAKES = [
    ("expected ')' before 'ts'", [
        ('values', 'inline float speed = 0;\n'), ('list', '\tts::field("Speed", speed)\n')]),
    ("before 'setting'", [
        ('values', 'inline float speed = 0;\n'),
        ('list', '\tts::field("Speed", std::cref(speed))\n\tsetting<0, 9>("Limit", speed),\n')]),
    ('was not declared in this scope', [
        ('list', '\tts::field("Speed", std::cref(speed)),\n')]),
    ('boundDoesNotFitType', [
        ('values', 'inline std::uint32_t speed = 0;\n'),
        ('list', '\tsetting<-10, 10>("Speed", speed),\n')]),
    ('defaultOutsideRange', [
        ('values', 'inline float speed = 0;\n'),
        ('list', '\tsetting<0, 10>("Speed", speed).defaultValue(40),\n')]),
    ('duplicateGroupTreeName', [
        ('values', 'inline float speed = 0;\n'),
        ('list', '\tts::field("ToggleLamp", std::cref(speed)),\n')]),
    ('requires an unambiguous function signature', [
        ('values', 'inline volatile float speed = 0;\n'),
        ('list', '\tts::field("Speed", std::cref(speed)),\n')]),
    ('overflowed by', [
        ('values', 'inline std::uint8_t table[40000]{1};\n'
                   'inline std::uint32_t entry() noexcept { return table[HAL_GetTick() % sizeof table]; }\n'),
        ('list', '\tts::field<&entry>("Entry"),\n')]),
]


def promised():
    """The words in the first column of the page's table of compiler messages."""
    page = (EXAMPLE / 'my_device/README.md').read_text(encoding='utf-8')
    table = page.split('| The compiler says |', 1)[1].split('\n\n', 1)[0]
    rows = [line.split('|')[1] for line in table.splitlines()[2:]]
    return {words for row in rows for words in re.findall(r'`([^`]+)`', row)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--cobs-root', type=Path, required=True)
    parser.add_argument('--cube-root', type=Path, required=True,
                        help="ST's STM32CubeH7RS package; only its Drivers are read")
    parser.add_argument('--arm-gcc-bin', type=Path, help='directory of arm-none-eabi-g++; PATH by default')
    parser.add_argument('--cmake', default='cmake')
    parser.add_argument('--ninja', default='ninja')
    parser.add_argument('--jobs', type=int, default=4)
    args = parser.parse_args()
    out = args.build_dir.resolve()
    if out == ROOT or out in ROOT.parents or (out.exists() and any(out.iterdir())):
        parser.error('build-dir must be a fresh directory')
    compiler = shutil.which('arm-none-eabi-g++', path=args.arm_gcc_bin)
    ninja = shutil.which(args.ninja)
    if not compiler or not ninja:
        parser.error('arm-none-eabi-g++ and ninja are needed')
    binaries = Path(compiler).parent
    out.mkdir(parents=True, exist_ok=True)
    # The compiler finds its own linker plugin through PATH on Windows.
    env = dict(os.environ, PATH=str(binaries) + os.pathsep + os.environ.get('PATH', ''), LC_ALL='C')

    def run(command, expected=True):
        result = subprocess.run(list(map(str, command)), env=env, text=True, encoding='utf-8',
                                errors='replace', stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                timeout=900)
        if expected and result.returncode:
            raise RuntimeError(result.stdout[-10000:])
        return result

    def configure(name, options):
        build = out / name
        run([args.cmake, '-S', EXAMPLE, '-B', build, '-G', 'Ninja', '-DCMAKE_MAKE_PROGRAM=' + ninja,
             '-DCMAKE_TOOLCHAIN_FILE=' + (EXAMPLE / 'arm-gcc.cmake').as_posix(),
             '-DARM_GCC_BIN=' + binaries.as_posix(), '-DCOBS_ROOT=' + args.cobs_root.resolve().as_posix(),
             '-DSTM32_CUBE_ROOT=' + args.cube_root.resolve().as_posix(),
             *('-D' + option for option in options)])
        return build

    def directory(name, additions):
        return 'NUCLEO_MY_DEVICE_DIRECTORY=' + readme_lines.write_device(out / name, additions).as_posix()

    report = dict(passed=False, hardware=False, images={}, mistakes=[],
                  compiler=run([compiler, '--version']).stdout.splitlines()[0])
    try:
        print(report['compiler'], flush=True)
        for name, options in {
                'example': [],
                'read-many': ['NUCLEO_ENABLE_READ_MANY=ON'],
                'my-device': ['NUCLEO_MY_DEVICE=ON'],
                'my-device-slow': ['NUCLEO_MY_DEVICE=ON', 'NUCLEO_SLOW_SETTER_MS=1000'],
                'my-device-readme': ['NUCLEO_MY_DEVICE=ON',
                                     directory('readme', readme_lines.readme_lines())],
                'showcase': ['NUCLEO_MY_DEVICE=ON',
                             'NUCLEO_MY_DEVICE_DIRECTORY=' + (EXAMPLE / 'showcase').as_posix()],
                'measure-scalars': ['NUCLEO_MEASURE=scalars'],
                'measure-blocks': ['NUCLEO_MEASURE=blocks'],
                # The device of an hour on a bad line.
                'bad-line': ['NUCLEO_MY_DEVICE=ON', 'NUCLEO_BAUD=9600', 'NUCLEO_DAMAGE_ONE_IN=100000',
                             'NUCLEO_MY_DEVICE_DIRECTORY=' + (ROOT / 'tests/lost_answers/board').as_posix()]}.items():
            build = configure(name, options)
            run([args.cmake, '--build', build, '-j', args.jobs])
            symbols = run([binaries / 'arm-none-eabi-nm', '-C', build / IMAGE]).stdout
            found = ALLOCATOR.search(symbols)
            if found or ' main' not in symbols:
                raise RuntimeError(name + ': ' + (found[0] + ' in the image' if found else 'no symbols read'))
            sizes = run([binaries / 'arm-none-eabi-size', build / IMAGE]).stdout.splitlines()[1].split()
            text, data, bss = map(int, sizes[:3])
            report['images'][name] = dict(flash=text + data, flashLeft=FLASH_BYTES - text - data,
                                          ram=data + bss, ramLeft=RAM_BYTES - data - bss)
            print(f'{name}: flash {text + data} (left {FLASH_BYTES - text - data}), '
                  f'RAM {data + bss} (left {RAM_BYTES - data - bss}), no allocator', flush=True)
            left = FLASH_BYTES - text - data
            if left < LEAST_LEFT:
                raise RuntimeError(f'{name}: {left} bytes of flash are left and {LEAST_LEFT} are wanted: '
                                   'take something out of it before anything is added')

        if promised() != {words for words, _ in MISTAKES}:
            raise RuntimeError('README.md and MISTAKES name different messages: ' +
                               ', '.join(sorted(promised() ^ {words for words, _ in MISTAKES})))
        build = None
        for words, additions in MISTAKES:
            option = directory('mistake', additions)
            build = build or configure('my-device-mistake', ['NUCLEO_MY_DEVICE=ON', option])
            result = run([args.cmake, '--build', build, '-j', args.jobs], expected=False)
            errors = [line for line in result.stdout.splitlines()
                      if re.search(r'error:|overflowed by', line)]
            # FlashMyDevice.ps1 shows the first five.
            if result.returncode == 0 or not any(words in line for line in errors[:5]):
                raise RuntimeError(f'"{words}" is not among the first errors:\n' + result.stdout[-6000:])
            report['mistakes'].append(words)
            print('mistake: ' + words, flush=True)
        report['passed'] = True
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        report['error'] = str(error)
        print(error, flush=True)
    (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    return 0 if report['passed'] else 1


if __name__ == '__main__':
    sys.exit(main())
