#!/usr/bin/env python3
"""What the protocol costs on the wire, counted and held against table.md. MIT.

Builds the Qt client and a device into one program, runs every scenario over lines of its own and
compares what it counts with the table of this directory. --record writes the table anew. No port of
the computer is opened but one of TCP on 127.0.0.1. Times against a device that is really there are the
same program's, by hand: README.md.
"""
import argparse
import difflib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
TABLE = HERE / 'table.md'


def rows(text, heading):
    """The rows of the table under this heading, each a dictionary by the names of the columns."""
    part = text.split('\n## ' + heading + '\n', 1)[1].split('\n## ', 1)[0]
    cells = [[cell.strip() for cell in line.strip('|').split('|')]
             for line in part.splitlines() if line.startswith('|')]
    return [dict(zip(cells[0], row)) for row in cells[2:]]


def number(cell):
    return int(cell.replace(' ', ''))


def read_cost(values, each, how, framing):
    """Bytes to the device, bytes from it and exchanges, by the formulas of doc/ReadCost.md."""
    def exchanges(count, to_device, from_device):
        return (count * (34 + framing) + to_device, count * (34 + framing) + from_device, count)

    def scalars(count):
        return exchanges(-(-count // 32), 4 * count, 12 * count)

    if 'array' in each or 'element' in each:
        return 32 + framing, 32 + 4096 + framing, 1
    if 'struct' in each:
        structs = -(-values // 16)
        if structs == 1:
            return 32 + framing, 32 + 64 + framing, 1
        return exchanges(1, 8 * structs, 76 * structs)
    if how == 'read':
        return scalars(values)
    pushed = values if how == 'pushed' else number(how.split(' pushed')[0])
    rest = scalars(values - pushed) if values > pushed else (0, 0, 0)
    return rest[0], rest[1] + 34 + 12 * pushed + framing, rest[2]


def formulas(text):
    """Every row of the values watched is what ReadCost's formulas give."""
    checked = 0
    for heading, framing in (('Values watched, serial line', 6), ('Values watched, TCP', 0)):
        for row in rows(text, heading):
            counted = tuple(number(row[name]) for name in
                            ('Bytes to the device', 'Bytes from it', 'Exchanges'))
            reckoned = read_cost(number(row['Values']), row['Each is'], row['They come'], framing)
            if counted != reckoned:
                raise RuntimeError('doc/ReadCost.md reckons %s for %s, and %s were counted'
                                   % (reckoned, row, counted))
            checked += 1
    if checked < 20:
        raise RuntimeError('Only %d rows were held against the formulas' % checked)
    return checked


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--cobs-root', type=Path, required=True)
    parser.add_argument('--qt-prefix', type=Path, required=True)
    parser.add_argument('--cxx', default='g++')
    parser.add_argument('--cmake', default='cmake')
    parser.add_argument('--ninja', default='ninja')
    parser.add_argument('--jobs', type=int, default=2)
    parser.add_argument('--record', action='store_true', help='write table.md anew instead of comparing')
    args = parser.parse_args()
    out, cobs = args.build_dir.resolve(), args.cobs_root.resolve()
    for source in (ROOT, cobs):
        if out == source or source in out.parents or out in source.parents:
            parser.error('Use a dedicated build directory outside Telemetry and COBS sources')
    if out.exists() and any(out.iterdir()):
        parser.error('Use a fresh empty build directory; nothing is deleted')
    out.mkdir(parents=True, exist_ok=True)
    compiler = Path(shutil.which(args.cxx) or args.cxx).absolute()
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE='1', QT_QPA_PLATFORM='offscreen')
    env['PATH'] = os.pathsep.join([str(compiler.parent), str(args.qt_prefix.resolve() / 'bin'), env.get('PATH', '')])
    report = dict(passed=False, hardware=False, recorded=args.record)

    def run(name, command, timeout=900):
        result = subprocess.run(list(map(str, command)), env=env, cwd=out, text=True, encoding='utf-8',
                                errors='replace', stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        (out / (name + '.log')).write_text(result.stdout, encoding='utf-8')
        if result.returncode:
            raise RuntimeError(name + ' failed:\n' + result.stdout[-14000:])
        print(name + ': passed', flush=True)

    try:
        run('configure', [
            args.cmake, '-S', HERE, '-B', out / 'build', '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
            '-DCMAKE_CXX_COMPILER=' + compiler.as_posix(),
            '-DCMAKE_MAKE_PROGRAM=' + Path(shutil.which(args.ninja) or args.ninja).absolute().as_posix(),
            '-DCMAKE_PREFIX_PATH=' + args.qt_prefix.resolve().as_posix(), '-DCOBS_ROOT=' + cobs.as_posix(),
            '-DCMAKE_CXX_FLAGS=-Wall -Wextra -Werror'])
        run('build', [args.cmake, '--build', out / 'build', '-j', args.jobs])
        program = out / 'build' / ('wire_cost.exe' if os.name == 'nt' else 'wire_cost')

        def count(name):
            path = out / (name + '.md')
            run(name, [program, '--table', path], 300)
            text = path.read_text(encoding='utf-8')
            report['formulas'] = formulas(text)
            return text

        counted = count('counted')
        if args.record:
            TABLE.write_text(counted, encoding='utf-8', newline='\n')
            print('Written: ' + TABLE.relative_to(ROOT).as_posix())
        else:
            known = TABLE.read_text(encoding='utf-8')
            if counted != known:
                # A computer that stood still for half a second loses a reply on a line that is good: what
                # differs twice is the protocol's.
                counted = count('counted-again')
            if counted != known:
                raise RuntimeError(
                    'The wire costs something else than the table says. When it is meant, renew the table '
                    'with --record and say why in the change.\n' + '\n'.join(difflib.unified_diff(
                        known.splitlines(), counted.splitlines(), 'table.md', 'counted now', lineterm='', n=0)))
        print('Wire cost: %d rows by the formulas of ReadCost, the table %s' %
              (report['formulas'], 'written' if args.record else 'as it stands'), flush=True)
        # The runs by hand of README.md, against the images of examples/nucleo_h7s3l8/measure in
        # a thread of the program: every run comes to its end, and no value under another's name.
        for image, rates in (('scalars', '115200,921600'), ('blocks', '921600')):
            run('soft-' + image, [out / 'build' / ('soft_' + image + ('.exe' if os.name == 'nt' else '')), '0.2', rates], 300)
        report['passed'] = True
    except BaseException as error:
        report['error'] = str(error)
        print(str(error), file=sys.stderr)
        raise
    finally:
        (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
