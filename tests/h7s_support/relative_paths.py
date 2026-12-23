#!/usr/bin/env python3
"""A new H7S report names no full path of the computer that made it.

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
Runs the six H7S benches with stand-ins for the compiler, the programmer and
the serial port, and reads the JSON files they write. The four benches with a
device session go through it whole: the port answers with the lines its bench's
retained receipt recorded. No compiler, port or device is used.

--report FILE reads a report another runner wrote instead.
"""
import argparse
import json
from pathlib import Path
import re
import runpy
import sys
import tempfile
import types

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SERIAL, PORT = 'STAND-IN', 'STAND-IN-PORT'
# A drive or share anywhere, or a rooted path where a flag or a value begins.
FULL_PATH = re.compile(r'(?:^|[^A-Za-z]|^-[A-Za-z])[A-Za-z]:[\\/]|\\\\[A-Za-z?]|(?:^|[=\s,]|^-[A-Za-z])/[\w.~+-]+/')


def full_paths(value, field=''):
    """Every string of a report, keys included, that holds a full path."""
    if isinstance(value, dict):
        for key, item in value.items():
            if FULL_PATH.search(key):
                yield field + '/<key>', key
            yield from full_paths(item, field + '/' + key)
    elif isinstance(value, list):
        for item in value:
            yield from full_paths(item, field + '[]')
    elif isinstance(value, str) and FULL_PATH.search(value):
        yield field, value


def check_report(path):
    """The compiler is the one thing a report names that is not in its folder."""
    found = [field for field, _ in full_paths(json.loads(Path(path).read_text(encoding='utf-8')))
             if field.rsplit('/', 1)[-1] != 'compiler_path']
    if found:
        raise RuntimeError(f'{Path(path).name}: {len(found)} full paths, in ' + ', '.join(sorted(set(found))))


def section(index, name, size, address, load):
    return (f'  {index} {name} {size:08x} {address:08x} {load:08x} 00001000 2**2\n'
            '                  CONTENTS, ALLOC, LOAD, READONLY, CODE\n')


SECTIONS = 'Sections:\n' + section(0, '.isr_vector', 256, 0x08000000, 0x08000000)
# The borrowed bench also asks for its stack section.
RAM = '  1 .dtcm_ids 00004300 20000000 20000000 00002000 2**5\n                  ALLOC\n'


def stand_in(command, log, timeout=180, cwd=None):
    """What build.run does, with a tool that writes the files it was asked for."""
    command = list(map(str, command))
    folder = Path(cwd or '.')
    text = ''
    if '--version' in command:
        text = 'arm-none-eabi-g++ (stand-in) 14.3.1 20250623\n'
    elif '-o' in command:
        target = folder / command[command.index('-o') + 1]
        target.write_bytes(target.name.encode())
        if '-fstack-usage' in command and target.suffix == '.o':
            source = command[command.index('-c') + 1]
            target.with_suffix('.su').write_text(f'{source}:1:1:void standIn()\t8\tstatic\n', encoding='utf-8')
    elif '-O' in command:
        (folder / command[-1]).write_bytes(bytes(256))
    elif '-h' in command:
        text = SECTIONS + RAM
    elif '-u' in command:
        Path(command[-2]).write_bytes(b'\xff' * 65536)
        text = f'ST-LINK SN  : {SERIAL}\nBoard       : NUCLEO-H7S3L8\nDevice ID   : 0x485\n'
    elif '-w' in command:
        text = 'Download verified successfully\n'
    Path(log).write_text(text, encoding='utf-8')
    return text


class Replay:
    """A serial port answering with what a retained run recorded, image by image."""

    def __init__(self, receipt, idle):
        self.runs = [receipt['runs'][image['optimization']] for image in receipt['images']]
        self.idle, self.opened, self.waiting, self.frames = idle, 0, b'', []

    def Serial(self, *_, **__):
        return self

    def __enter__(self):
        # The line benches open the port once more, before the first image, to see that it is there.
        self.waiting = b''
        return self

    def __exit__(self, *_):
        return False

    def reset_input_buffer(self):
        run = self.runs[self.opened]
        self.opened += 1
        self.lines = run.get('uart_lines')
        self.frames = list(run.get('uart_frames', ()))

    def flush(self):
        pass

    def write(self, data):
        if self.lines is not None:
            lines = [self.idle] if data == b'P' else self.lines
            self.waiting += ''.join(line + '\r\n' for line in lines).encode('ascii')
        else:
            self.sent = getattr(self, 'sent', b'') + data
            if self.frames and self.sent.endswith(bytes.fromhex(self.frames[0]['request'])):
                self.waiting += bytes.fromhex(self.frames.pop(0)['reply'])
                self.sent = b''
        return len(data)

    def readline(self):
        line, end, self.waiting = self.waiting.partition(b'\n')
        return line + end

    def read(self, count):
        data, self.waiting = self.waiting[:count], self.waiting[count:]
        return data


def scaffold(folder):
    """The few Cube files the builders look for."""
    for name, text in (('Boot/Core/Src/main.c', ''), ('Boot/Core/Inc/main.h', ''),
                       ('Boot/Core/Startup/startup_stm32h7s3l8hx.s', ''),
                       ('Drivers/STM32H7RSxx_HAL_Driver/Src/stm32h7rsxx_hal.c', ''),
                       ('Boot/STM32H7S3L8HX_FLASH.ld', '  ._user_heap_stack :\n')):
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding='utf-8')
    return folder


def session(bench, idle, arguments, output):
    """The bench's own main(), --run included."""
    receipt = json.loads((ROOT / bench / 'receipt.json').read_text(encoding='utf-8'))
    namespace = runpy.run_path(str(ROOT / bench / 'run.py'))['main'].__globals__
    namespace['H7']['build'].__globals__['run'] = namespace['H7']['run'] = stand_in
    clock = types.SimpleNamespace(monotonic=namespace['time'].monotonic, sleep=lambda seconds: None)
    namespace['time'] = clock
    replay = Replay(receipt, idle)
    replaced = {name: sys.modules.get(name) for name in ('serial', 'verify')}
    sys.modules['serial'] = replay
    sys.modules.pop('verify', None)
    argv, sys.argv = sys.argv, ['run.py', *arguments, '--output', str(output), '--run',
                                '--programmer', 'programmer', '--serial', SERIAL, '--port', PORT]
    sys.path.insert(0, str(ROOT / bench))
    try:
        namespace['main']()
    finally:
        sys.path.pop(0)
        sys.argv = argv
        for name, module in replaced.items():
            sys.modules.pop(name, None)
            if module is not None:
                sys.modules[name] = module


def build_only(bench, arguments, output):
    """The two benches whose device session needs a real image: their build()."""
    namespace = runpy.run_path(str(ROOT / bench / 'run.py'))['build'].__globals__
    namespace['run'] = stand_in
    if 'SUPPORT' in namespace:
        namespace['SUPPORT']['build'].__globals__['run'] = stand_in
        # They read the sections of a real ELF; what is checked here is the report.
        namespace['CHECK'].update(verify_build=lambda *_, **__: None, artifact_self_test=lambda *_: None)
    output.mkdir()
    namespace['build'](types.SimpleNamespace(cube=Path(arguments[1]), arm_cxx=arguments[3]), output)


def self_test():
    positive = ('C:/a/b', 'D:\\a', '-IC:\\a', '-Wl,-Map=/a/b', '/home/a/b.cpp:1:2:void f()', '-I/a/b',
                '\\\\server\\a', '-TC:/a.ld', '/usr/bin/g++')
    negative = ('scaffold/Boot', '-Iinputs/lib', '-Wl,-Map=Current/O2/a.map', 'lib/a.hpp:1:2:void f()',
                'operator/(int)', '-std=c++20', '2026-12-23T10:00:00+00:00', 'inputs/a/../b.hpp', 'a / b')
    for text in positive:
        assert list(full_paths({'x': [text]})) == [('/x[]', text)] and list(full_paths({text: 1})), text
    for text in negative:
        assert not list(full_paths({'x': text, text: 1})), text
    return len(positive) + len(negative)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--report', type=Path, action='append', help='only read this written report')
    args = parser.parse_args()
    texts = self_test()
    if args.report:
        for report in args.report:
            check_report(report)
        print(f'Relative paths: {len(args.report)} reports, {texts} texts')
        return
    failures, reports = [], 0
    with tempfile.TemporaryDirectory(prefix='h7s-relative-paths-') as temporary:
        folder = Path(temporary).resolve()
        compiler = folder / 'tools/arm-none-eabi-g++.exe'
        compiler.parent.mkdir()
        compiler.write_bytes(b'stand-in')
        arguments = ['--cube', str(scaffold(folder / 'cube')), '--arm-cxx', str(compiler)]
        for bench, idle in (('tests/core/descriptor/h7s', 'DESC IDLE 1'),
                            ('tests/resources/providers/h7s', 'VALUES IDLE 1'),
                            ('tests/structured_protocol/h7s', 'EXCHANGE IDLE 1'),
                            ('tests/rpc/mailbox/h7s', None),
                            ('tests/core/borrowed/h7s', None), ('tests/core/mcu/h7s', None)):
            output = folder / bench.replace('/', '-')
            if bench in ('tests/core/borrowed/h7s', 'tests/core/mcu/h7s'):
                build_only(bench, arguments, output)
            else:
                session(bench, idle, arguments, output)
            written = sorted(output.glob('*.json'))
            assert output / 'receipt.json' in written and output / 'images.json' in written, bench
            for report in written:
                reports += 1
                try:
                    check_report(report)
                except RuntimeError as error:
                    failures.append(bench + ': ' + str(error))
    if failures:
        raise SystemExit('\n'.join(failures))
    print(f'Relative paths: 6 benches, {reports} reports, {texts} texts; no compiler, port or device used')


if __name__ == '__main__':
    main()
