#!/usr/bin/env python3
"""Fresh external host qualification of the actual no-heap board dispatch gate. MIT."""
import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

import readme_lines

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--cobs-root', type=Path, required=True)
    parser.add_argument('--cxx', default='g++')
    parser.add_argument('--cmake', default='cmake')
    parser.add_argument('--ninja', default='ninja')
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    out, cobs = args.build_dir.resolve(), args.cobs_root.resolve()
    if any(out == path or path in out.parents or out in path.parents for path in (ROOT, cobs)):
        parser.error('build-dir must be outside source trees and their parents')
    if out.exists() and any(out.iterdir()):
        parser.error('build-dir must be fresh and empty')
    out.mkdir(parents=True, exist_ok=True)
    # Preserve the invoked clang++ name: resolving its symlink to clang changes
    # the link driver's default language and drops the C++ runtime libraries.
    tools = {name: Path(shutil.which(getattr(args, name)) or getattr(args, name)).absolute()
             for name in ('cxx', 'cmake', 'ninja')}
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE='1')
    env['PATH'] = str(tools['cxx'].parent) + os.pathsep + env.get('PATH', '')
    if args.sanitize:
        env.update(ASAN_OPTIONS='detect_leaks=1:halt_on_error=1',
                   UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1')

    def inputs():
        files = []
        for directory in (HERE.parent, ROOT / 'lib', cobs / 'src'):
            for base, directories, names in os.walk(directory):
                excluded = {'out', 'build', '__pycache__'}
                if directory == cobs / 'src':
                    excluded.add('tests')
                directories[:] = [name for name in directories if name not in excluded]
                files += [Path(base) / name for name in names
                          if Path(name).suffix in ('.cpp', '.c', '.hpp', '.h', '.txt',
                                                   '.cmake', '.py', '.ps1', '.ld', '.md')]
        files += [ROOT / 'lib/integration/serial/Profile.hpp']
        return {str(path): digest(path) for path in sorted(set(files))}

    report = dict(passed=False, hardware=False, startedUtc=datetime.now(timezone.utc).isoformat(),
                  commands=[], inputHashesBefore=inputs())

    def run(name, command):
        result = subprocess.run(list(map(str, command)), cwd=ROOT, env=env, text=True,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
        log = out / (name + '.log')
        log.write_text(result.stdout, encoding='utf-8')
        report['commands'].append(dict(name=name, command=list(map(str, command)),
                                        exit=result.returncode, log=log.name, sha256=digest(log)))
        print(name + ': exit ' + str(result.returncode), flush=True)
        if result.returncode:
            raise RuntimeError(result.stdout[-10000:])
        return result.stdout

    try:
        report['compilerVersion'] = run('compiler-version', [tools['cxx'], '--version'])
        flags = '-Wall -Wextra -Werror'
        if args.sanitize:
            flags += ' -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer'
        build = out / 'build'
        readme = readme_lines.write_device(out / 'readme-device', readme_lines.readme_lines())
        run('configure', [tools['cmake'], '-S', HERE, '-B', build, '-G', 'Ninja',
                          '-DCMAKE_CXX_COMPILER=' + str(tools['cxx']),
                          '-DCMAKE_MAKE_PROGRAM=' + str(tools['ninja']),
                          '-DCOBS_ROOT=' + str(cobs), '-DCMAKE_BUILD_TYPE=Release',
                          '-DREADME_DEVICE=' + readme.as_posix(),
                          '-DCMAKE_CXX_FLAGS=' + flags])
        run('build', [tools['cmake'], '--build', build, '-j', '2'])
        binary = build / ('nucleo_h7s_host.exe' if os.name == 'nt' else 'nucleo_h7s_host')
        output = run('runtime', [binary])
        count = re.search(r'NUCLEO H7S host checks=(\d+) passed', output)
        if not count or int(count[1]) < 180:
            raise RuntimeError('Maintained protocol/gating checks did not run')
        many = build / ('nucleo_h7s_read_many.exe' if os.name == 'nt' else 'nucleo_h7s_read_many')
        many_output = run('read-many-runtime', [many])
        many_count = re.search(r'NUCLEO H7S ReadMany checks=(\d+) passed', many_output)
        if not many_count or int(many_count[1]) < 500:
            raise RuntimeError('Maintained ReadMany protocol/gating checks did not run')
        report['myDeviceChecks'] = {}
        for variant in ('my_device', 'my_device_slow', 'my_device_readme'):
            name = 'nucleo_h7s_' + variant + ('.exe' if os.name == 'nt' else '')
            device_output = run(variant.replace('_', '-') + '-runtime', [build / name])
            device_count = re.search(r'NUCLEO MyDevice checks=(\d+) passed', device_output)
            if not device_count or int(device_count[1]) < 500:
                raise RuntimeError('Maintained MyDevice.hpp checks did not run')
            report['myDeviceChecks'][variant] = int(device_count[1])
        showcase_output = run('showcase-runtime', [
            build / ('nucleo_h7s_showcase' + ('.exe' if os.name == 'nt' else ''))])
        showcase_count = re.search(r'NUCLEO showcase checks=(\d+) passed', showcase_output)
        if not showcase_count or int(showcase_count[1]) < 1000:
            raise RuntimeError('Maintained checks of showcase/MyDevice.hpp did not run')
        report['showcaseChecks'] = int(showcase_count[1])
        # measure/ is looked for at 115,200 baud and comes back to it: no image of another rate.
        refused = subprocess.run(list(map(str, [
            tools['cxx'], '-std=c++20', '-fsyntax-only', '-DTELEMETRY_NUCLEO_MY_DEVICE=1', '-DTELEMETRY_REQUIRE_NOEXCEPT=0',
            '-DTELEMETRY_NUCLEO_BAUD=9600', *('-I' + str(path) for path in (
                HERE / 'fake_hal', HERE.parent / 'measure', HERE.parent, ROOT / 'lib', ROOT / 'lib/boost_pfr/include',
                ROOT / 'lib/magic_enum', ROOT / 'lib/delegate', cobs / 'src')), HERE / 'Measure.cpp'])),
            cwd=ROOT, env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
        if refused.returncode == 0 or 'looked for at 115,200 baud' not in refused.stdout:
            raise RuntimeError('measure/ was built for 9,600 baud, or refused in other words:\n' + refused.stdout[-3000:])
        print('measure-other-rate: refused', flush=True)
        report['measureChecks'] = {}
        for values, least in (('scalars', 3000), ('blocks', 700)):
            name = 'nucleo_h7s_measure_' + values + ('.exe' if os.name == 'nt' else '')
            measure_output = run('measure-' + values + '-runtime', [build / name])
            measure_count = re.search(r'NUCLEO measure ' + values + r' checks=(\d+) passed', measure_output)
            if not measure_count or int(measure_count[1]) < least:
                raise RuntimeError('Maintained checks of measure/ did not run')
            report['measureChecks'][values] = int(measure_count[1])
        report.update(checks=int(count[1]), binarySha256=digest(binary),
                      readManyChecks=int(many_count[1]), readManyBinarySha256=digest(many),
                      inputHashesAfter=inputs())
        if report['inputHashesBefore'] != report['inputHashesAfter']:
            raise RuntimeError('Inputs changed during qualification')
        report['passed'] = True
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        report['error'] = str(error)
        print(str(error), flush=True)
    report['finishedUtc'] = datetime.now(timezone.utc).isoformat()
    (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    return 0 if report['passed'] else 1


if __name__ == '__main__':
    sys.exit(main())
