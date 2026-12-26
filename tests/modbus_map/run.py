#!/usr/bin/env python3
"""tools/modbus_map/modbus_map.py driven on images this test builds (Image.cpp)
and against the SDK's own device-side server on the host (doc/ModbusMap.md, MB-1b):

- record: a fresh lock; an unchanged rebuild that leaves the file untouched;
- check: passing on a build made with the lock, failing on a Field the lock lacks;
- an append (a Field added in the middle keeps every locked address, the new one
  after the last); a retirement (a removed Field's line retired, its addresses a hole);
- a line retired by hand that the next record keeps, until the rebuild moves the value;
- refusals: a cut image, two different run tables, a descriptor of another Model;
- verify: a good server passes, with --write too; a server whose map moved names
  the entry;
- with --cmake and --ninja, telemetry_modbus_lock() from an installed, relocated
  SDK: a consumer's build records the lock after it links.

No board; one localhost TCP port. MIT."""
import argparse
import os
import shutil
import socket
import struct
import subprocess
import sys
import threading
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
TOOL = ROOT / 'tools' / 'modbus_map' / 'modbus_map.py'
SOURCES = ['lib/telemetry/model/Adapter.cpp', 'lib/telemetry/abi/StructuredAbi.cpp']
checks = 0


def check(ok, what):
    global checks
    checks += 1
    print(f'{"PASS" if ok else "FAIL"} {checks}: {what}', flush=True)
    if not ok:
        sys.exit(f'modbus_map check failed: {what}')


def flags(compiler, sanitize):
    result = [compiler, '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror', '-fdiagnostics-color=never',
              '-I' + str(ROOT / 'lib'), '-I' + str(ROOT / 'lib/boost_pfr/include'), '-I' + str(ROOT / 'lib/magic_enum')]
    if sanitize:
        result += ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-g']
    return result


class Builder:
    def __init__(self, compiler, sanitize, out):
        self.compiler, self.sanitize, self.out = compiler, sanitize, out
        self.count = 0

    def build(self, variant, lock=None, extra=()):
        self.count += 1
        program = self.out / f'image{self.count}{".exe" if os.name == "nt" else ""}'
        command = flags(self.compiler, self.sanitize)
        if lock is not None:
            command.insert(1, '-I' + str(lock.parent))
        command += [f'-DVARIANT={variant}', *extra, str(HERE / 'Image.cpp')]
        command += [str(ROOT / s) for s in SOURCES if (ROOT / s).exists()]
        command += ['-o', str(program)]
        built = subprocess.run(command, capture_output=True, text=True)
        if built.returncode:
            sys.exit(f'Image.cpp VARIANT={variant} failed to build:\n{built.stderr[-6000:]}')
        return program


def tool(*arguments):
    ran = subprocess.run([sys.executable, '-B', str(TOOL), *map(str, arguments)], capture_output=True, text=True)
    return ran.returncode, ran.stdout + ran.stderr


def runs(program):
    """The image's own runs: table, address, count, packed id, origin."""
    printed = subprocess.run([str(program)], capture_output=True, text=True, check=True).stdout
    return [line.split() for line in printed.splitlines()]


class Relay:
    """A TCP port on 127.0.0.1 whose every Modbus TCP ADU goes to an image's host mode and back."""

    def __init__(self, program):
        self.host = subprocess.Popen([str(program), 'host'], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.lock = threading.Lock()
        self.listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.listener.bind(('127.0.0.1', 0))
        self.listener.listen(4)
        self.port = self.listener.getsockname()[1]
        threading.Thread(target=self.accept, daemon=True).start()

    def ask(self, adu):
        with self.lock:
            self.host.stdin.write(struct.pack('>H', len(adu)) + adu)
            self.host.stdin.flush()
            size = struct.unpack('>H', self.host.stdout.read(2))[0]
            return self.host.stdout.read(size) if size else b''

    def accept(self):
        while True:
            try:
                connection, _ = self.listener.accept()
            except OSError:
                return
            threading.Thread(target=self.serve, args=(connection,), daemon=True).start()

    def serve(self, connection):
        with connection:
            while True:
                header = self.read(connection, 6)
                if header is None:
                    return
                rest = self.read(connection, struct.unpack('>H', header[4:6])[0])
                if rest is None:
                    return
                reply = self.ask(header + rest)
                if reply:
                    connection.sendall(reply)

    @staticmethod
    def read(connection, size):
        data = b''
        while len(data) < size:
            try:
                chunk = connection.recv(size - len(data))
            except OSError:
                return None
            if not chunk:
                return None
            data += chunk
        return data

    def close(self):
        self.listener.close()
        self.host.stdin.write(b'\x00\x00')
        self.host.stdin.flush()
        self.host.wait(timeout=10)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cxx', default=os.environ.get('CXX', 'g++'))
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--cmake', help='also check telemetry_modbus_lock() from an installed SDK')
    parser.add_argument('--ninja', help='the Ninja the CMake check builds with')
    args = parser.parse_args()
    out = args.build_dir.resolve()
    if out == ROOT:
        parser.error('use a build directory, not the repository itself')
    out.mkdir(parents=True, exist_ok=True)
    builder = Builder(shutil.which(args.cxx) or args.cxx, args.sanitize, out)
    lockdir = out / 'project'
    if lockdir.exists():
        shutil.rmtree(lockdir)
    lockdir.mkdir()
    lock = lockdir / 'telemetry_modbus_lock.hpp'

    # A fresh lock from the first build, then a rebuild under it that serves
    # the same addresses, every value now locked.
    first = builder.build(1)
    code, said = tool('record', first, '--lock', lock)
    check(code == 0 and lock.exists() and 'recorded 6 values' in said, f'record writes a fresh lock: {said.strip()}')
    text = lock.read_text(encoding='utf-8')
    check(text.count('telemetry::modbus::Holding,') == 4 and text.count('telemetry::modbus::Input,') == 2 and
          '"adc/Config",' in text and 'retired' not in text.split('};')[0].split('[] = {')[1],
          'the lock names every run by its path, in its table')
    check(text.endswith('};\n') and '\r' not in text, 'the lock ends cleanly, LF line ends')
    stamp = lock.stat().st_mtime_ns
    code, said = tool('check', first, '--lock', lock)
    check(code == 1 and 'still automatic' in said, 'check fails on the build the lock was recorded from')
    locked = builder.build(1, lock)
    first_runs = [r[:3] for r in runs(first)]
    check([r[:3] for r in runs(locked)] == first_runs and all(r[4] == '1' for r in runs(locked)),
          'the build under the lock serves the same addresses, every run locked')
    code, said = tool('check', locked, '--lock', lock)
    check(code == 0, f'check passes on the build made with the lock: {said.strip()}')
    code, said = tool('record', locked, '--lock', lock)
    check(code == 0 and 'unchanged' in said and lock.stat().st_mtime_ns == stamp,
          'an unchanged rebuild leaves the lock file untouched')

    # An append: a Field added in the middle of adc keeps every locked address
    # and goes after the last holding register.
    grown = builder.build(2, lock)
    grown_runs = runs(grown)
    locked_runs = runs(locked)
    # IDs after the new Field move; the addresses do not.
    check({tuple(r[:3]) for r in grown_runs if r[4] == '1'} == {tuple(r[:3]) for r in locked_runs} and
          sum(r[4] == '0' for r in grown_runs) == 1,
          'a Field added in the middle: every locked value keeps its address, one new one')
    new = next(r for r in grown_runs if r[4] == '0')
    last = max(int(r[1], 16) + int(r[2]) for r in locked_runs if r[0] == '4')
    check(new[0] == '4' and int(new[1], 16) == last, f'the new Field comes after the last holding register (0x{last:04x})')
    code, said = tool('check', grown, '--lock', lock)
    check(code == 1 and 'adc/Extra: holding register' in said and 'not in the lock' in said and 'run modbus_map.py record' in said,
          'check names the Field the lock lacks, its table and address, and what to do')
    code, said = tool('record', grown, '--lock', lock)
    check(code == 0 and '"adc/Extra",' in lock.read_text(encoding='utf-8'), 'record adds the new Field')
    regrown = builder.build(2, lock)
    code, said = tool('check', regrown, '--lock', lock)
    check(code == 0 and all(r[4] == '1' for r in runs(regrown)), 'rebuilt under the new lock, check passes')

    # A retirement: Energy removed; its line is retired and its registers a hole.
    shrunk = builder.build(3, lock)
    code, said = tool('record', shrunk, '--lock', lock)
    text = lock.read_text(encoding='utf-8')
    energy = next(line for line in text.splitlines() if '"power/metrology/Energy"' in line)
    check(code == 0 and energy.rstrip().endswith('telemetry::modbus::retired},'), 'record retires the removed Field')
    reshrunk = builder.build(3, lock)
    code, said = tool('check', reshrunk, '--lock', lock)
    inputs = {r[1] for r in runs(reshrunk) if r[0] == '3'}
    energy_address = energy.split('0x')[1][:4]
    check(code == 0 and f'0x{energy_address}' not in inputs, 'the retired registers stay a hole; check passes')

    # A line retired by hand: record keeps it retired on the image that still
    # serves the value there; the rebuild moves the value and record locks it anew.
    text = lock.read_text(encoding='utf-8')
    level = next(line for line in text.splitlines() if '"adc/Level"' in line)
    lock.write_text(text.replace(level, level.replace('},', ', telemetry::modbus::retired},')), encoding='utf-8', newline='\n')
    code, said = tool('record', reshrunk, '--lock', lock)
    text = lock.read_text(encoding='utf-8')
    level_lines = [line for line in text.splitlines() if '"adc/Level"' in line]
    check(code == 0 and len(level_lines) == 1 and 'retired' in level_lines[0], 'record keeps a line retired by hand')
    code, said = tool('check', reshrunk, '--lock', lock)
    check(code == 1 and 'adc/Level' in said, 'check fails until the rebuild moves the retired value')
    level_address = int(level.split('0x')[1][:4], 16)
    level_id = next(r[3] for r in runs(reshrunk) if r[0] == '4' and int(r[1], 16) == level_address)
    moved = builder.build(3, lock)
    level_run = next(r for r in runs(moved) if r[3] == level_id)
    check(int(level_run[1], 16) != level_address and level_run[4] == '0',
          f'the rebuild gives Level a new address after the holes (0x{int(level_run[1], 16):04x})')
    code, said = tool('record', moved, '--lock', lock)
    code2, said2 = tool('check', builder.build(3, lock), '--lock', lock)
    check(code == 0 and code2 == 0 and
          len([line for line in lock.read_text(encoding='utf-8').splitlines() if '"adc/Level"' in line]) == 2,
          'record locks Level at its new address beside its retired line; check passes after the rebuild')

    # Refusals, each with exit 2.
    data = first.read_bytes()
    marker = data.find(b'TMBR')
    cut = out / 'cut.bin'
    cut.write_bytes(data[:marker + 40])
    code, said = tool('record', cut, '--lock', out / 'unused.hpp')
    check(code == 2 and ('past the end' in said or 'no TMBR' in said or 'hash' in said or 'cut short' in said), f'a cut image is refused: {said.strip()}')
    twice = builder.build(1, None, ['-DTWO_TABLES'])
    code, said = tool('record', twice, '--lock', out / 'unused.hpp')
    check(code == 2 and 'two different TMBR' in said, 'two different run tables are refused')
    wrong = builder.build(1, None, ['-DWRONG_DESCRIPTOR'])
    code, said = tool('record', wrong, '--lock', out / 'unused.hpp')
    check(code == 2 and 'no descriptor of fingerprint' in said, 'a descriptor of another Model is refused')
    code, said = tool('check', first, '--lock', out / 'missing.hpp')
    check(code == 2 and 'no lock to check' in said, 'check without a lock says so')

    # verify against the SDK's own server: a good one passes, with --write;
    # one whose map moved names the entry.
    good = out / 'good'
    good.mkdir(exist_ok=True)
    check(subprocess.run([str(moved), 'files', str(good)]).returncode == 0, 'the image writes its modbus.bin and descriptor.bin')
    relay = Relay(moved)
    try:
        code, said = tool('verify', f'127.0.0.1:{relay.port}', good / 'modbus.bin')
        check(code == 0 and 'adc/Config' in said and 'exception 03' in said and ', 0 wrong answers' in said,
              f'verify passes on the server serving its map: {said.strip().splitlines()[-1]}')
        code, said = tool('verify', f'127.0.0.1:{relay.port}', good / 'modbus.bin', '--write')
        check(code == 0 and 'written back and read again' in said, 'verify --write writes each value back and reads it again')
    finally:
        relay.close()
    stale = out / 'stale'
    stale.mkdir(exist_ok=True)
    subprocess.run([str(first), 'files', str(stale)], check=True)
    relay = Relay(moved)
    try:
        code, said = tool('verify', f'127.0.0.1:{relay.port}', stale / 'modbus.bin')
        check(code == 1 and 'FAIL' in said, 'verify names the entries a moved map answers wrongly')
    finally:
        relay.close()

    # Commands and Services (MB-1d): each part a line of the lock, the part
    # after the path; verify reads every part and calls nothing, --write too.
    calls_dir = out / 'calls'
    if calls_dir.exists():
        shutil.rmtree(calls_dir)
    calls_dir.mkdir()
    calls_lock = calls_dir / 'telemetry_modbus_lock.hpp'
    with_calls = builder.build(4)
    code, said = tool('record', with_calls, '--lock', calls_lock)
    text = calls_lock.read_text(encoding='utf-8') if calls_lock.exists() else ''
    parts = ('Reset#call', 'Reset#status', 'Mul#request', 'Mul#call', 'Mul#response', 'Mul#status')
    check(code == 0 and all(f'"control/{part}",' in text for part in parts) and
          'Reset#request' not in text and 'Reset#response' not in text,
          'record names each part of a Command and a Service: control/Mul#request, #call, #response, #status')
    rebuilt = builder.build(4, calls_lock)
    code, said = tool('check', rebuilt, '--lock', calls_lock)
    check(code == 0 and [r[:3] for r in runs(rebuilt)] == [r[:3] for r in runs(with_calls)] and
          all(r[4] == '1' for r in runs(rebuilt)),
          'rebuilt under that lock every part keeps its address, locked; check passes')
    folder = calls_dir / 'files'
    folder.mkdir()
    subprocess.run([str(rebuilt), 'files', str(folder)], check=True)
    statuses = [int(r[1], 16) for r in runs(rebuilt) if r[5] == '4']
    relay = Relay(rebuilt)
    try:
        code, said = tool('verify', f'127.0.0.1:{relay.port}', folder / 'modbus.bin', '--write')
        written = said.count('written back and read again')
        replies = [relay.ask(struct.pack('>HHHBBHH', 1, 0, 6, 1, 4, address, 2)) for address in statuses]
        check(code == 0 and 'control/Mul#request' in said and 'control/Reset#call' in said and
              written == 5 and len(statuses) == 2 and all(reply[7:] == bytes([4, 4, 0, 0, 0, 0]) for reply in replies),
              'verify --write reads every part of the calls, writes back only the five writable Field values, '
              'and calls nothing: both statuses still read 0, 0')
    finally:
        relay.close()
    if args.cmake:
        cmake_check(args, out)
    print(f'modbus_map: {checks} checks, 0 failures')


def cmake_check(args, out):
    """telemetry_modbus_lock() as a consumer of the installed, relocated package uses it."""
    cmake = shutil.which(args.cmake) or args.cmake
    ninja = shutil.which(args.ninja or 'ninja') or args.ninja
    compiler = shutil.which(args.cxx) or args.cxx
    common = ['-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', f'-DCMAKE_CXX_COMPILER={compiler}',
              f'-DCMAKE_MAKE_PROGRAM={ninja}']
    for name in ('sdk', 'stage', 'prefix', 'consumer', 'consumer-build'):
        if (out / name).exists():
            shutil.rmtree(out / name)

    def run(*command):
        ran = subprocess.run(list(map(str, command)), capture_output=True, text=True)
        if ran.returncode:
            sys.exit(' '.join(map(str, command[:3])) + ' failed:\n' + (ran.stdout + ran.stderr)[-6000:])
        return ran.stdout

    run(cmake, '-S', ROOT, '-B', out / 'sdk', *common, '-DTELEMETRY_COMPONENTS=modbus_server',
        f'-DCMAKE_INSTALL_PREFIX={out / "stage"}')
    run(cmake, '--build', out / 'sdk', '--target', 'install')
    (out / 'stage').rename(out / 'prefix')
    consumer = out / 'consumer'
    consumer.mkdir()
    shutil.copy2(HERE / 'Image.cpp', consumer / 'Image.cpp')
    (consumer / 'CMakeLists.txt').write_text(
        'cmake_minimum_required(VERSION 3.21)\n'
        'project(LockConsumer LANGUAGES CXX)\n'
        'find_package(Telemetry 1.4.0 EXACT CONFIG REQUIRED COMPONENTS modbus_server)\n'
        'add_executable(image Image.cpp)\n'
        'target_compile_features(image PRIVATE cxx_std_20)\n'
        'target_link_libraries(image PRIVATE Telemetry::modbus_server)\n'
        'telemetry_modbus_lock(image LOCK "${CMAKE_BINARY_DIR}/lock/telemetry_modbus_lock.hpp")\n',
        encoding='utf-8')
    run(cmake, '-S', consumer, '-B', out / 'consumer-build', *common, f'-DCMAKE_PREFIX_PATH={out / "prefix"}')
    built = run(cmake, '--build', out / 'consumer-build')
    lock = out / 'consumer-build' / 'lock' / 'telemetry_modbus_lock.hpp'
    text = lock.read_text(encoding='utf-8') if lock.exists() else ''
    check('"adc/Config",' in text and 'telemetry::modbus::Holding,' in text and 'recorded 6 values' in built,
          'telemetry_modbus_lock() from the installed SDK records the lock after the build links')


if __name__ == '__main__':
    main()
