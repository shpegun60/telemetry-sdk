#!/usr/bin/env python3
"""Install the SDK, build telemetry-cli and a device, and check every command. MIT."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import time

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--qt-prefix', default='')
    parser.add_argument('--cxx', default='g++')
    parser.add_argument('--cmake', default='cmake')
    parser.add_argument('--ninja', default='ninja')
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    out = args.build_dir.resolve()
    if out == ROOT or ROOT in out.parents or out in ROOT.parents:
        parser.error('Use a dedicated external output directory')
    if out.exists() and (not out.is_dir() or any(out.iterdir())):
        parser.error('Use a fresh empty output directory; nothing is deleted')
    out.mkdir(parents=True, exist_ok=True)
    compiler = Path(shutil.which(args.cxx) or args.cxx).absolute()
    cmake = Path(shutil.which(args.cmake) or args.cmake).absolute()
    ninja = Path(shutil.which(args.ninja) or args.ninja).absolute()
    for tool in (compiler, cmake, ninja):
        if not tool.is_file():
            parser.error('Missing tool: ' + str(tool))
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE='1',
               ASAN_OPTIONS='detect_leaks=1:halt_on_error=1',
               UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1')
    env['PATH'] = os.pathsep.join([str(compiler.parent),
        *([str(Path(args.qt_prefix) / 'bin')] if args.qt_prefix else []), env.get('PATH', '')])
    # The tool and the device are console programs: no window, no platform plugin.
    env['QT_QPA_PLATFORM'] = 'offscreen'
    files = [ROOT / 'CMakeLists.txt', ROOT / 'VERSION']
    for directory in ('lib', 'cmake', 'tools/telemetry_cli', 'tests/telemetry_cli'):
        files += [path for path in (ROOT / directory).rglob('*') if path.is_file() and
                  '__pycache__' not in path.parts and path.suffix in ('.hpp', '.h', '.cpp', '.py', '.cmake', '.txt', '.md')]

    def snapshot():
        return {p.relative_to(ROOT).as_posix(): digest(p) for p in sorted(files)}

    report = dict(passed=False, hardware=False, sockets='ephemeral localhost only', commands=[], checks=0,
                  source_sha256_before=snapshot(), tools={p.name: digest(p) for p in (compiler, cmake, ninja)})

    def run(name, command, timeout=900):
        started = time.monotonic()
        result = subprocess.run(list(map(str, command)), env=env, cwd=out, text=True,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        log = out / (name + '.log')
        log.write_text(result.stdout, encoding='utf-8')
        report['commands'].append(dict(name=name, command=list(map(str, command)), returncode=result.returncode,
                                       seconds=time.monotonic() - started, log=log.name, sha256=digest(log)))
        if result.returncode:
            raise RuntimeError(name + ' failed:\n' + result.stdout[-14000:])
        print(name + ': passed', flush=True)
        return result.stdout

    common = ['-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_CXX_COMPILER=' + str(compiler),
              '-DCMAKE_MAKE_PROGRAM=' + str(ninja), '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON']
    if args.qt_prefix:
        common += ['-DCMAKE_PREFIX_PATH=' + args.qt_prefix]
    if args.sanitize:
        common += ['-DCMAKE_CXX_FLAGS=-fsanitize=address,undefined -fno-omit-frame-pointer',
                   '-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined']
    peer = None
    try:
        prefix = out / 'prefix'
        run('package-configure', [cmake, '-S', ROOT, '-B', out / 'package', *common,
            '-DTELEMETRY_COMPONENTS=qt_connection;tcp_server', '-DCMAKE_DISABLE_FIND_PACKAGE_Qt6SerialPort=ON',
            '-DCMAKE_INSTALL_PREFIX=' + str(prefix)])
        run('package-install', [cmake, '--build', out / 'package', '--target', 'install', '-j2'])
        relocated = out / 'relocated-prefix'
        prefix.rename(relocated)
        consumer = out / 'consumer'
        consumer.mkdir()
        shutil.copy2(ROOT / 'tools/telemetry_cli/main.cpp', consumer / 'main.cpp')
        for name in ('Peer.cpp', 'CMakeLists.txt'):
            shutil.copy2(HERE / name, consumer / name)
        search = str(relocated) + (';' + args.qt_prefix if args.qt_prefix else '')
        run('consumer-configure', [cmake, '-S', consumer, '-B', out / 'consumer-build', *common,
                                   '-DCMAKE_PREFIX_PATH=' + search])
        run('consumer-build', [cmake, '--build', out / 'consumer-build', '-j2'])
        commands = (out / 'consumer-build/compile_commands.json').read_text(encoding='utf-8').replace('\\', '/')
        if str(ROOT / 'lib').replace('\\', '/') in commands:
            raise RuntimeError('Installed consumer leaked SDK source include paths')
        suffix = '.exe' if os.name == 'nt' else ''
        cli = out / 'consumer-build' / ('telemetry-cli' + suffix)
        peer = subprocess.Popen([str(out / 'consumer-build' / ('cli-peer' + suffix))], env=env, cwd=out,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        line = peer.stdout.readline().strip()
        if not line.startswith('port '):
            raise RuntimeError('The device did not say its port: ' + line)
        address = '127.0.0.1:' + line.split()[1]
        transcript = []

        def tool(*arguments, code=0):
            command = [str(cli), '--tcp', address, '--timeout', '5000', *arguments]
            result = subprocess.run(command, env=env, cwd=out, text=True, stdout=subprocess.PIPE,
                                    stderr=subprocess.PIPE, timeout=60)
            transcript.append(dict(arguments=list(arguments), returncode=result.returncode,
                                   stdout=result.stdout, stderr=result.stderr))
            if result.returncode != code:
                raise RuntimeError('telemetry-cli %s: exit %d, expected %d\n%s%s' % (
                    ' '.join(arguments), result.returncode, code, result.stdout, result.stderr))
            report['checks'] += 1
            return result

        def check(condition, words):
            report['checks'] += 1
            if not condition:
                raise RuntimeError('Check failed: ' + words)

        # list: every endpoint, its kind, type and access.
        listed = {entry['path']: entry for entry in json.loads(tool('list').stdout)}
        check(listed.get('device/Setpoint') == dict(path='device/Setpoint', kind='field', type='u32', access='rw'),
              'list names device/Setpoint, a writable u32: %r' % listed.get('device/Setpoint'))
        check(listed.get('measure/Voltage', {}).get('access') == 'r' and listed['measure/Voltage']['type'] == 'f32',
              'list names measure/Voltage, a read-only f32')
        check(listed.get('control/Reset', {}).get('kind') == 'command' and listed.get('control/Add', {}).get('kind') == 'service'
              and 'response' in listed['control/Add'], 'list names the Command and the Service with its response')
        # read: whole Fields, an exact u64 past a double, an enum by name, members and elements.
        values = json.loads(tool('read', 'device/Setpoint', 'measure/Voltage', 'device/Big', 'device/Config').stdout)
        check(values == {'device/Setpoint': 7, 'measure/Voltage': 230.5, 'device/Big': '18446744073709551615',
                         'device/Config': {'Gain': 1.5, 'Operating': 'Idle', 'Offsets': [1, 2, 3]}},
              'read gives every value: %r' % values)
        parts = json.loads(tool('read', 'device/Config.Gain', 'device/Config.Offsets[2]').stdout)
        check(parts == {'device/Config.Gain': 1.5, 'device/Config.Offsets[2]': 3}, 'read gives a member and an element: %r' % parts)
        rows = tool('--csv', 'read', 'device/Setpoint', 'device/Config').stdout.splitlines()
        check(rows == ['path,value', 'device/Setpoint,7',
                       'device/Config,"{""Gain"":1.5,""Offsets"":[1,2,3],""Operating"":""Idle""}"'],
              'read --csv gives a row a value, a struct as quoted JSON: %r' % rows)
        # Refusals, in words, with their exit codes.
        check('--allow-changes' in tool('write', 'device/Setpoint=42', code=2).stderr, 'a write asks for --allow-changes')
        check('is not on this device' in tool('read', 'device/Nope', code=1).stderr, 'an unknown path is said')
        check('no such member' in tool('read', 'device/Config.Nope', code=1).stderr, 'an unknown member is said')
        check('read-only' in tool('--allow-changes', 'write', 'measure/Voltage=1', code=1).stderr, 'a read-only Field refuses')
        check('is not a u32' in tool('--allow-changes', 'write', 'device/Setpoint=abc', code=2).stderr, 'text that is no u32 refuses')
        refused = tool('--allow-changes', 'write', 'device/Setpoint=5000', code=1).stderr
        check('device/Setpoint was not written: the device does not take this value' in refused, 'a value the device refuses is said: ' + refused)
        # A number of a device made later than the tool: nobody knows whether it was done, so "not" is not said.
        for number, path, command in (
                (12, 'device/Setpoint', ('write', 'device/Setpoint=900')),
                (13, 'control/Scale', ('call', 'control/Scale', 'low=0', 'high=900')),
                (14, 'control/Add', ('call', 'control/Add', 'low=0', 'high=900'))):
            said = tool('--allow-changes', *command, code=1).stderr
            check(said.strip().endswith(f'{path}: the device reported an error this program does not know (number {number}): '
                                        'it may have been done') and ' not w' not in said and 'was not' not in said,
                  'a number without a name leaves it open: ' + said)
        # Sent again after that, it is there: said, and no failure; the values after it are written.
        again = tool('--allow-changes', 'write', 'device/Setpoint=900', 'device/Config.Gain=1.5')
        check(json.loads(again.stdout) == {'device/Setpoint': 900, 'device/Config.Gain': 1.5} and
              again.stderr.strip() == 'telemetry-cli: device/Setpoint: the device holds this value already, nothing was sent',
              'a value the device holds already is not sent: ' + again.stderr)
        # One that ran and failed there is not one that was not run.
        for path in ('control/Scale', 'control/Add'):
            said = tool('--allow-changes', 'call', path, 'low=0', 'high=800', code=1).stderr
            check(said.strip() == f'telemetry-cli: {path} failed on the device', 'a call that failed on the device: ' + said)
        tool('--allow-changes', 'write', 'device/Setpoint=7', 'device/Config.Gain=1.5')
        # write: a scalar, an enum by name and a member in hex, each read back.
        written = json.loads(tool('--allow-changes', 'write', 'device/Setpoint=42', 'device/Config.Operating=Run',
                                  'device/Config.Offsets[1]=0x10').stdout)
        check(written == {'device/Setpoint': 42, 'device/Config.Operating': 'Run', 'device/Config.Offsets[1]': 16},
              'write gives each value read back: %r' % written)
        after = json.loads(tool('read', 'device/Config', 'device/Setpoint').stdout)
        check(after == {'device/Config': {'Gain': 1.5, 'Operating': 'Run', 'Offsets': [1, 16, 3]}, 'device/Setpoint': 42},
              'a later run reads what was written: %r' % after)
        # call: a void Command, a Command with arguments, a Service's response.
        check(json.loads(tool('--allow-changes', 'call', 'control/Reset').stdout) == {'path': 'control/Reset', 'result': 'executed'},
              'a Command runs')
        check(json.loads(tool('read', 'device/Resets').stdout) == {'device/Resets': 1}, 'the Command did its work')
        tool('--allow-changes', 'call', 'control/Scale', 'low=1', 'high=4')
        check(json.loads(tool('read', 'device/Config.Gain').stdout) == {'device/Config.Gain': 3}, 'its arguments arrived')
        called = json.loads(tool('--allow-changes', 'call', 'control/Add', 'low=2', 'high=5').stdout)
        check(called == {'path': 'control/Add', 'result': 'called', 'response': {'sum': 7, 'count': 2}},
              'a Service gives its response: %r' % called)
        check('is a Field' in tool('--allow-changes', 'call', 'device/Setpoint', code=2).stderr, 'a Field is not called')
        # watch: JSON lines, then CSV, the time growing.
        lines = [json.loads(text) for text in tool('watch', 'device/Setpoint', '--count', '3', '--interval', '50').stdout.splitlines()]
        check(len(lines) == 3 and all(entry['values'] == {'device/Setpoint': 42} for entry in lines) and
              lines[0]['time_ms'] < lines[1]['time_ms'] < lines[2]['time_ms'], 'watch gives a line a turn: %r' % lines)
        csv = tool('--csv', 'watch', 'device/Setpoint', 'measure/Voltage', '--count', '2', '--interval', '20').stdout.splitlines()
        check(len(csv) == 3 and csv[0] == 'time_ms,device/Setpoint,measure/Voltage' and csv[1].endswith(',42,230.5'),
              'watch --csv gives a header and a row a turn: %r' % csv)
        # The command line and the connection.
        check('--tcp' in subprocess.run([str(cli), 'list'], env=env, text=True, capture_output=True, timeout=60).stderr,
              'no address is said')
        check('is not a command' in tool('frobnicate', code=2).stderr, 'an unknown command is said')
        refused = subprocess.run([str(cli), '--tcp', '127.0.0.1:1', '--timeout', '2000', 'list'], env=env, text=True,
                                 capture_output=True, timeout=60)
        check(refused.returncode == 3 and 'could not connect' in refused.stderr, 'no device: exit 3 and the words')
        (out / 'transcript.json').write_text(json.dumps(transcript, indent=2) + '\n', encoding='utf-8')
        print('telemetry-cli: %d checks, 0 failures' % report['checks'], flush=True)
        report['source_sha256_after'] = snapshot()
        if report['source_sha256_before'] != report['source_sha256_after']:
            raise RuntimeError('Source inputs changed during checks')
        report['passed'] = True
    except BaseException as error:
        report['error'] = str(error)
        raise
    finally:
        if peer:
            peer.kill()
            peer.wait(timeout=30)
        (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
