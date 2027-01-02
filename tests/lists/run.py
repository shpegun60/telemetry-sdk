#!/usr/bin/env python3
"""Device-pushed values of a list agreed once: the wire, the device, the host, and every value under its name. MIT.

Alone it builds and runs main.cpp: what the device takes and refuses, its pushes, the SDK's host class. With
--cobs-root also Names.cpp, which counts values under a wrong name over a COBS link that loses, doubles and
damages, with the lists changing all the while. With --qt-prefix too, Session.cpp: watch() of a ConnectionSession
over TCP and over a serial line in memory. --faults takes each guard away once and wants it noticed.
No port of the computer is opened but one of TCP on 127.0.0.1.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
EXE = '.exe' if os.name == 'nt' else ''
CHECKS, SESSION_CHECKS = 114, 119
DEVICE = 'lib/integration/encoded/ListEndpoint.hpp'
WIRE = 'lib/wire/ListWire.hpp'
HEAD = '		list.crc = listwire::crc32(list.crc, bytes);\n'
# What is taken away, who has to notice, and the places: file, text, text in its place.
FAULTS = {
    'the host takes whatever has the right length': ('names', (
        WIRE, '	if (form >> 4 != held.number ||\n'
              '	    load<std::uint32_t>(frame, stampOffset) != stampOf(held.list, frame))\n',
        '	if (form >> 4 != held.number)\n')),
    'the stamp is over the head of a list and not its items': (
        'names', (DEVICE, HEAD, ''), (WIRE, '		held.list = crc32(held.list, wire);\n', '		(void)wire;\n')),
    'the old list goes on while the new one is written over it': ('names', (
        DEVICE, '		list.active = false; // its end, or its place is being written over\n',
        '		list.active = list.active && !ended_;\n')),
    'a heartbeat counts from any push, and not from the last that had all': ('names', (
        DEVICE, '		if (whole)\n			list.wholeAt = now;\n', '		list.wholeAt = now;\n')),
    'parts of the next Field are cut from the reading of this one': ('names', (
        DEVICE, 'if (whole || held != item.field) {', 'if (whole || held == none32) {')),
    'parts are cut anywhere': ('names', (
        DEVICE, '!detail::valueBegins(model_.types, *type, item.first) ||', 'false ||')),
    'a change is not noted': ('names', (
        DEVICE, '			list.marks[i] = mark;\n', '			if (all)\n				list.marks[i] = mark;\n')),
    'a change behind the first four bytes is not seen': ('names', (
        DEVICE, 'return listwire::crc32(~std::uint32_t{0}, value);',
        'return listwire::crc32(~std::uint32_t{0}, value.first(std::min<std::size_t>(value.size(), 4)));')),
    'the state of the next item is shown': ('names', (
        WIRE, '>> (2 * (n_ % 4)) & 3);', '>> (2 * ((n_ + 1) % 4)) & 3);')),
    'a piece may begin within the head': ('main', (
        DEVICE, 'if (cursor < listwire::listHeaderBytes || cursor > whole ||', 'if (cursor > whole ||')),
    'the last piece is refused when it comes again': ('main', (
        DEVICE, '		const bool runs = list.active;\n',
        '		const bool runs = false;\n')),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--cxx', default=os.environ.get('CXX', 'g++'))
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--cobs-root', type=Path)
    parser.add_argument('--qt-prefix', type=Path)
    parser.add_argument('--cmake', default='cmake')
    parser.add_argument('--ninja', default='ninja')
    parser.add_argument('--jobs', type=int, default=2)
    parser.add_argument('--pushes', type=int, default=100000, help='of each of four runs of Names.cpp')
    parser.add_argument('--faults', action='store_true', help='only the guards taken away, one after the other')
    args = parser.parse_args()
    if (args.qt_prefix or args.faults) and not args.cobs_root:
        parser.error('--qt-prefix and --faults need --cobs-root')
    out = args.build_dir.resolve()
    if out == ROOT or (ROOT in out.parents and (ROOT / 'build') not in out.parents):
        parser.error('Use an output directory outside the checkout or under its ignored build/')
    out.mkdir(parents=True, exist_ok=True)
    compiler = Path(shutil.which(args.cxx) or args.cxx).absolute()
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE='1', QT_QPA_PLATFORM='offscreen',
               ASAN_OPTIONS='detect_leaks=1:halt_on_error=1',
               UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1')
    paths = [str(compiler.parent)] + ([str(args.qt_prefix.resolve() / 'bin')] if args.qt_prefix else [])
    env['PATH'] = os.pathsep.join([*paths, env.get('PATH', '')])

    def run(name, command, fails=False):
        result = subprocess.run(list(map(str, command)), cwd=ROOT, env=env, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, encoding='utf-8', errors='replace', timeout=1200)
        (out / (name + '.log')).write_text(result.stdout, encoding='utf-8')
        if not fails and result.returncode:
            raise RuntimeError(name + ' failed:\n' + result.stdout[-8000:])
        return result

    sanitized = ['-O1', '-g', '-fno-omit-frame-pointer', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']
    strict = ['-std=c++20', '-Wall', '-Wextra', '-Werror', '-fdiagnostics-color=never',
              *(sanitized if args.sanitize else ['-O2'])]

    def build(name, source, library, *more):
        program = out / (name + EXE)
        cobs = []
        if source == 'Names.cpp':
            root = args.cobs_root.resolve()
            cobs = ['-I' + str(root / 'src'), root / 'src/cobs/Encoder.cpp', root / 'src/cobs/Decoder.cpp']
        run('build-' + name, [compiler, *strict, *more, *('-I' + str(library / part) for part in (
            '', 'delegate', 'boost_pfr/include', 'magic_enum')), HERE / source,
            library / 'telemetry/DeviceSources.cpp', *cobs, '-o', program])
        return program

    def said(text, pattern, least):
        found = re.findall(pattern, text)
        if len(found) != 1 or int(found[0]) < least:
            raise RuntimeError('The program did not report its checks:\n' + text[-4000:])
        return int(found[0])

    if args.faults:
        for number, (what, (who, *places)) in enumerate(FAULTS.items()):
            library = out / f'fault-{number}' / 'lib'
            shutil.copytree(ROOT / 'lib', library, dirs_exist_ok=True)
            for file, text, other in places:
                path = library.parent / file
                code = path.read_text(encoding='utf-8')
                if code.count(text) != 1:
                    raise RuntimeError(f'{what}: {file} has changed, and this fault has to be written anew')
                path.write_text(code.replace(text, other), encoding='utf-8')
            source, command = ('Names.cpp', ['200000', '3']) if who == 'names' else ('main.cpp', [])
            program = build(f'fault-{number}-{who}', source, library, '-Wno-error')
            if run(f'fault-{number}-run', [program, *command], fails=True).returncode == 0:
                raise RuntimeError(what + ': not noticed')
            print(what + ': noticed', flush=True)
        return

    checks = said(run('main', [build('main', 'main.cpp', ROOT / 'lib')]).stdout,
                  r'(\d+) checks, 0 failures', CHECKS)
    print(f'Lists: {checks} checks', flush=True)
    if not args.cobs_root:
        return
    names = [build(f'names-{buffers}', 'Names.cpp', ROOT / 'lib', f'-DLISTS_BUFFERS={buffers}')
             for buffers in (2048, 512)]
    runs = [(names[seed % 2], seed) for seed in range(1, 5)]
    with ThreadPoolExecutor(max_workers=4) as pool:
        for text in pool.map(lambda it: run(f'names-{it[1]}', [it[0], args.pushes, it[1]]).stdout, runs):
            if not text.rstrip().endswith('Good'):
                raise RuntimeError('Names.cpp did not say how it went:\n' + text[-4000:])
    print(f'Names: {4 * args.pushes} pushes taken, no value under a wrong name', flush=True)
    if not args.qt_prefix:
        return
    flags = '-Wall -Wextra -Werror'
    configure = [args.cmake, '-S', HERE, '-B', out / 'session', '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
                 '-DCMAKE_CXX_COMPILER=' + compiler.as_posix(),
                 '-DCMAKE_MAKE_PROGRAM=' + Path(shutil.which(args.ninja) or args.ninja).absolute().as_posix(),
                 '-DCMAKE_PREFIX_PATH=' + args.qt_prefix.resolve().as_posix(),
                 '-DCOBS_ROOT=' + args.cobs_root.resolve().as_posix()]
    if args.sanitize:
        flags += ' -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer'
        configure += ['-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG', '-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined']
    run('configure', configure + ['-DCMAKE_CXX_FLAGS=' + flags])
    run('build-session', [args.cmake, '--build', out / 'session', '-j', args.jobs])
    checks = said(run('session', [out / 'session' / ('lists_session' + EXE)]).stdout,
                  r'Lists of a session: (\d+) checks, 0 failures', SESSION_CHECKS)
    print(f'watch() of a session: {checks} checks', flush=True)


if __name__ == '__main__':
    main()
