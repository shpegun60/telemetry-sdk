#!/usr/bin/env python3
"""The Qt serial transport over PTYs: a recorded trace, one host after another. Linux only. MIT.

The trace is the transport's observable state, every signal and the COBS bytes
it wrote for each request, for a fixed set of peer behaviours. It runs several
times, so a line that depends on timing shows up as a difference between runs
rather than as a flaky failure later. `--record` writes the golden instead of
comparing; do that only on a revision whose serial behaviour is the reference.
Then next_host: a device that nearly fills the line with pushes, and hosts that
open the port after one that never said goodbye.
"""
import argparse
import difflib
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
GOLDEN = HERE / 'trace.golden'
RUNS = 5


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--cobs-root', type=Path, required=True)
    parser.add_argument('--qt-prefix', type=Path, required=True)
    parser.add_argument('--cxx', default='g++')
    parser.add_argument('--cmake', default='cmake')
    parser.add_argument('--ninja', default='ninja')
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--record', action='store_true', help='write the golden instead of comparing with it')
    parser.add_argument('--golden', type=Path, default=GOLDEN, help='the golden to compare with or record')
    parser.add_argument('--runs', type=int, default=RUNS)
    args = parser.parse_args()
    if os.name == 'nt':
        parser.error('The serial trace needs PTYs: run it on Linux')
    out, cobs = args.build_dir.resolve(), args.cobs_root.resolve()
    for source in (ROOT, cobs):
        if out == source or source in out.parents or out in source.parents:
            parser.error('Use a dedicated build directory outside Telemetry and COBS sources')
    if out.exists() and any(out.iterdir()):
        parser.error('Use a fresh empty build directory; nothing is deleted')
    out.mkdir(parents=True, exist_ok=True)
    compiler = Path(shutil.which(args.cxx) or args.cxx).absolute()
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE='1',
               ASAN_OPTIONS='detect_leaks=1:halt_on_error=1',
               UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1')
    env['PATH'] = os.pathsep.join([str(compiler.parent), str(args.qt_prefix.resolve() / 'bin'), env.get('PATH', '')])
    report = dict(passed=False, hardware=False, commands=[], runs=[])

    def run(name, command, timeout=900):
        started = time.monotonic()
        result = subprocess.run(list(map(str, command)), env=env, cwd=out, text=True,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        log = out / (name + '.log')
        log.write_text(result.stdout, encoding='utf-8')
        report['commands'].append(dict(name=name, returncode=result.returncode,
                                       seconds=time.monotonic() - started, log=log.name, sha256=digest(log)))
        if result.returncode:
            raise RuntimeError(name + ' failed:\n' + result.stdout[-14000:])
        print(name + ': passed', flush=True)
        return result.stdout

    flags = '-Wall -Wextra -Werror'
    configure = [args.cmake, '-S', HERE, '-B', out / 'build', '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
                 '-DCMAKE_CXX_COMPILER=' + str(compiler),
                 '-DCMAKE_MAKE_PROGRAM=' + str(Path(shutil.which(args.ninja) or args.ninja).absolute()),
                 '-DCMAKE_PREFIX_PATH=' + str(args.qt_prefix.resolve()), '-DCOBS_ROOT=' + str(cobs)]
    if args.sanitize:
        flags += ' -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer'
        configure += ['-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG',
                      '-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined']
    try:
        run('configure', configure + ['-DCMAKE_CXX_FLAGS=' + flags])
        run('build', [args.cmake, '--build', out / 'build', '-j', '2'])
        candidates = list((out / 'build').rglob('serial_trace'))
        if len(candidates) != 1:
            raise RuntimeError('serial_trace is missing or ambiguous')
        traces = []
        for index in range(args.runs):
            output = run('trace-%d' % (index + 1), [candidates[0]], 300)
            if not output.endswith('trace complete\n'):
                raise RuntimeError('The trace did not complete:\n' + output[-4000:])
            traces.append(output)
            report['runs'].append(hashlib.sha256(output.encode('utf-8')).hexdigest())
        for index, other in enumerate(traces[1:], start=2):
            if other != traces[0]:
                diff = ''.join(difflib.unified_diff(traces[0].splitlines(True), other.splitlines(True),
                                                    'run 1', 'run %d' % index))
                raise RuntimeError('The trace depends on timing; runs differ:\n' + diff)
        if args.record:
            args.golden.write_text(traces[0], encoding='utf-8', newline='\n')
            print('golden recorded: %d lines' % traces[0].count('\n'), flush=True)
        else:
            golden = args.golden.read_text(encoding='utf-8')
            if traces[0] != golden:
                diff = ''.join(difflib.unified_diff(golden.splitlines(True), traces[0].splitlines(True),
                                                    'golden', 'trace'))
                raise RuntimeError('The trace differs from the golden:\n' + diff)
            print('Serial transport trace: %d lines, equal to the golden in %d runs' %
                  (golden.count('\n'), args.runs), flush=True)
        output = run('next-host', [out / 'build/next_host'], 300)
        found = re.findall(r'Next host: (\d+) checks, 0 failures', output)
        if len(found) != 1 or int(found[0]) < 200:
            raise RuntimeError('Missing maintained nonzero check count: next-host')
        report['nextHostChecks'] = int(found[0])
        print('Next host: %s checks' % found[0], flush=True)
        report['passed'] = True
    except BaseException as error:
        report['error'] = str(error)
        print(str(error), file=sys.stderr)
        raise
    finally:
        (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
