#!/usr/bin/env python3
"""The Modbus map's one host tool (doc/ModbusMap.md): records the optional lock
from a built firmware, checks it, and verifies that a running device serves the
map it publishes. It never becomes a product Modbus client.

  modbus_map.py record <image> [--lock FILE]   write telemetry_modbus_lock.hpp
  modbus_map.py check  <image> [--lock FILE]   change nothing; fail when the lock would change
  modbus_map.py verify <host[:port]> <map>     poll a device by its map

<image> is the built firmware: an .elf, whose allocated sections are read, or
any other file (a raw .bin, a host executable), read whole. It must carry the
run table behind its TMBR marker (modbus::Server's image) and the packed
descriptor of the same fingerprint. <map> is a modbus.bin with descriptor.bin
beside it, or the client's CSV export.

Python 3.10 or newer, standard library only. Exit codes: 0 done, 1 a
difference or a wrong answer, 2 the input is wrong (no marker, a bad hash, an
unreadable file, no connection). MIT.
"""
import argparse
import csv
import importlib.util
import io
import re
import socket
import struct
import sys
from dataclasses import dataclass
from pathlib import Path

HERE = Path(__file__).resolve().parent
FNV_BASIS = 0xCBF29CE484222325
FNV_PRIME = 0x100000001B3
TABLES = {1: 'coil', 2: 'discrete input', 3: 'input register', 4: 'holding register'}
TABLE_NAMES = {1: 'Coil', 2: 'DiscreteInput', 3: 'Input', 4: 'Holding'}
TABLE_CODES = {name: code for code, name in TABLE_NAMES.items()}
# A part of a Command or a Service (MB-1d), as the lock names it after the path.
PARTS = {1: 'request', 2: 'call', 3: 'response', 4: 'status'}
HEADER = ('// Recorded by tools/modbus_map/modbus_map.py from the firmware it built; '
          'edit by hand only to retire a line.\n'
          '// Kept beside telemetry_config.hpp; telemetry/modbus/Map.hpp includes it (doc/ModbusMap.md).\n')


class InputError(Exception):
    """The input is wrong: exit 2."""


def fnv(data, seed=FNV_BASIS):
    value = seed
    for byte in data:
        value ^= byte
        value = (value * FNV_PRIME) & 0xFFFFFFFFFFFFFFFF
    return value


def descriptor_parser():
    """The SDK's own Descriptor v3.1 parser, beside this tool."""
    source = HERE.parent / 'telemetry_codegen' / 'parser.py'
    spec = importlib.util.spec_from_file_location('telemetry_descriptor_parser', source)
    if spec is None or spec.loader is None:
        raise InputError(f'the descriptor parser is missing: {source}')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


# ---- the image ---------------------------------------------------------------

def image_blobs(data):
    """The bytes an image holds: an ELF's allocated sections with content, or the whole file."""
    if data[:4] != b'\x7fELF':
        return [data]
    if len(data) < 52 or data[5] != 1:
        raise InputError('the ELF is not little-endian or is cut short')
    wide = data[4] == 2
    try:
        if wide:
            shoff, = struct.unpack_from('<Q', data, 0x28)
            shentsize, shnum = struct.unpack_from('<HH', data, 0x3A)
        else:
            shoff, = struct.unpack_from('<I', data, 0x20)
            shentsize, shnum = struct.unpack_from('<HH', data, 0x2E)
        blobs = []
        for index in range(shnum):
            at = shoff + index * shentsize
            if wide:
                _, kind, flags, _, offset, size = struct.unpack_from('<IIQQQQ', data, at)
            else:
                _, kind, flags, _, offset, size = struct.unpack_from('<IIIIII', data, at)
            if flags & 0x2 and kind != 8 and size:  # SHF_ALLOC, not SHT_NOBITS
                if offset + size > len(data):
                    raise InputError('an ELF section runs past the end of the file')
                blobs.append(data[offset:offset + size])
        return blobs
    except struct.error as error:
        raise InputError(f'the ELF is cut short: {error}') from None


@dataclass(frozen=True)
class Run:
    path: str
    table: int
    address: int
    count: int
    origin: int  # 0 automatic, 1 lock, 2 pin


def find_run_table(blobs):
    """The one run table behind a TMBR marker: (fingerprint, unit, words, raw runs)."""
    found = {}
    for blob in blobs:
        at = blob.find(b'TMBR')
        while at >= 0:
            # Version 2 (MB-1d) carries each run's part and category; version 1 had zeros there.
            if at + 32 <= len(blob) and blob[at + 4] in (1, 2) and blob[at + 5] == 24:
                count, = struct.unpack_from('<I', blob, at + 8)
                end = at + 32 + 24 * count
                if end <= len(blob):
                    fingerprint, stored = struct.unpack_from('<QQ', blob, at + 16)
                    runs = bytes(blob[at + 32:end])
                    if fnv(runs) != stored:
                        raise InputError('the run table behind TMBR does not match its hash')
                    found[bytes(blob[at:end])] = (fingerprint, blob[at + 12], blob[at + 13], runs)
                else:
                    raise InputError('the run table behind TMBR runs past the end of the image')
            at = blob.find(b'TMBR', at + 1)
    if not found:
        raise InputError('no TMBR marker in the image: was it built with a modbus::Server that serves?')
    if len(found) > 1:
        raise InputError('two different TMBR run tables in the image')
    return next(iter(found.values()))


def find_descriptor(blobs, fingerprint, parser):
    """The packed descriptor of this fingerprint, parsed."""
    for blob in blobs:
        at = blob.find(b'TDS3')
        while at >= 0:
            if at + 24 <= len(blob):
                total, = struct.unpack_from('<I', blob, at + 12)
                stored, = struct.unpack_from('<Q', blob, at + 16)
                if stored == fingerprint and at + total <= len(blob):
                    try:
                        return parser.parse(bytes(blob[at:at + total]))
                    except ValueError as error:
                        raise InputError(f'the descriptor in the image does not parse: {error}') from None
            at = blob.find(b'TDS3', at + 1)
    raise InputError(f'no descriptor of fingerprint {fingerprint:016x} in the image')


def read_image(path):
    try:
        data = Path(path).read_bytes()
    except OSError as error:
        raise InputError(f'{path} cannot be read: {error.strerror}') from None
    blobs = image_blobs(data)
    fingerprint, _, _, raw = find_run_table(blobs)
    parser = descriptor_parser()
    model = find_descriptor(blobs, fingerprint, parser)
    paths = endpoint_paths(parser, model)
    runs = []
    for at in range(0, len(raw), 24):
        _, count, packed, address, table, _, origin, _, part, category = \
            struct.unpack_from('<dIIHBBBBBB', raw, at)
        category = category or 1  # version 1: every run a Field's value
        if (category, packed) not in paths or part > 4 or (category == 1) != (part == 0):
            raise InputError(f'the run table names {KINDS.get(category, "endpoint")} {packed:#010x}, '
                             'which the descriptor lacks')
        path = paths[(category, packed)] + (f'#{PARTS[part]}' if part else '')
        runs.append(Run(path, table, address, count, origin))
    return runs


KINDS = {1: 'Field', 2: 'Command', 3: 'Service'}


def endpoint_paths(parser, model):
    """Every endpoint's path by (category, packed id): a Command and a Field may share an id."""
    return {(category + 1, item['id']): parser.endpoint_path(model, category, item)
            for category in range(3) for item in model['endpoints'][category]}


# ---- the lock ------------------------------------------------------------------

@dataclass(frozen=True)
class Line:
    path: str
    table: int
    address: int
    count: int
    retired: bool = False


LINE = re.compile(r'\{\s*"((?:[^"\\]|\\.)*)"\s*,\s*(?:telemetry::modbus::|mb::)(Coil|DiscreteInput|Input|Holding)\s*,'
                  r'\s*(0x[0-9A-Fa-f]+|\d+)\s*,\s*(\d+)\s*(,\s*(?:telemetry::modbus::|mb::)retired\s*)?\}')


def read_lock(path):
    try:
        text = Path(path).read_text(encoding='utf-8')
    except FileNotFoundError:
        return None
    except OSError as error:
        raise InputError(f'{path} cannot be read: {error.strerror}') from None
    lines = []
    for match in LINE.finditer(text):
        name = match.group(1).encode().decode('unicode_escape')
        lines.append(Line(name, TABLE_CODES[match.group(2)], int(match.group(3), 0), int(match.group(4)),
                          match.group(5) is not None))
    return lines


def recorded(runs, old):
    """The lock build N+1 must serve: every run named by its path, every old line no run serves retired."""
    served = {(run.path, run.table, run.address, run.count) for run in runs}
    retired = {(line.path, line.table, line.address, line.count) for line in old or () if line.retired}
    # A line retired by hand stays retired, even while this image still serves
    # it there: the next build gives that value a new address.
    lines = {Line(run.path, run.table, run.address, run.count) for run in runs
             if (run.path, run.table, run.address, run.count) not in retired}
    # Every old line no run serves as it says stays, retired: its addresses a
    # hole the next build never reuses.
    for line in old or ():
        if line.retired or (line.path, line.table, line.address, line.count) not in served:
            lines.add(Line(line.path, line.table, line.address, line.count, True))
    return sorted(lines, key=lambda line: (line.table, line.address, line.retired, line.path))


def lock_text(lines):
    literals = [f'"{line.path}",' for line in lines]
    names = [f'telemetry::modbus::{TABLE_NAMES[line.table]},' for line in lines]
    width_path = max(map(len, literals), default=0)
    width_table = max(map(len, names), default=0)
    out = [HEADER, '#ifndef TELEMETRY_MODBUS_MAP_HPP\n',
           '#error "include <telemetry/modbus/Map.hpp>; it includes this lock"\n', '#endif\n\n',
           'inline constexpr telemetry::modbus::LockEntry telemetryModbusLock[] = {\n']
    for line, literal, name in zip(lines, literals, names):
        tail = ', telemetry::modbus::retired' if line.retired else ''
        out.append(f'    {{{literal:<{width_path}} {name:<{width_table}} 0x{line.address:04x}, {line.count:>5}{tail}}},\n')
    out.append('};\n')
    return ''.join(out)


def differences(runs, old):
    """Words for each served value the lock does not hold as served."""
    held = {}
    for line in old:
        if not line.retired:
            held.setdefault((line.path, line.table), line)
    said = []
    for run in runs:
        line = held.get((run.path, run.table))
        table = TABLES[run.table]
        if line is None:
            said.append(f'{run.path}: {table} 0x{run.address:04x} in the image, not in the lock')
        elif (line.address, line.count) != (run.address, run.count):
            said.append(f'{run.path}: {table} 0x{line.address:04x} ({line.count}) in the lock, '
                        f'0x{run.address:04x} ({run.count}) in the image')
        elif run.origin == 0:
            said.append(f'{run.path}: {table} 0x{run.address:04x} is still automatic in the image')
    return said


def record(args):
    runs = read_image(args.image)
    if not runs:
        raise InputError('the image serves no value: there is nothing to lock')
    lock = Path(args.lock)
    text = lock_text(recorded(runs, read_lock(lock)))
    if lock.exists() and lock.read_bytes() == text.encode('utf-8'):
        print(f'{lock}: unchanged, {len(runs)} values')
        return 0
    try:
        lock.parent.mkdir(parents=True, exist_ok=True)
        lock.write_bytes(text.encode('utf-8'))
    except OSError as error:
        raise InputError(f'{lock} cannot be written: {error.strerror}') from None
    print(f'{lock}: recorded {len(runs)} values')
    return 0


def check(args):
    runs = read_image(args.image)
    lock = Path(args.lock)
    old = read_lock(lock)
    if old is None:
        raise InputError(f'{lock}: no lock to check; run modbus_map.py record first')
    said = differences(runs, old)
    if not said and lock.read_bytes() != lock_text(recorded(runs, old)).encode('utf-8'):
        said.append('a line no value serves is not retired yet')
    for words in said:
        print(f'{words} - run modbus_map.py record and commit the lock')
    if said:
        return 1
    print(f'{lock}: holds every value the image serves, {len(runs)} values')
    return 0


# ---- verify ----------------------------------------------------------------------

@dataclass(frozen=True)
class Entry:
    name: str
    table: int
    address: int
    width: int
    writable: bool


def map_from_bin(path):
    data = Path(path).read_bytes()
    if len(data) < 32 or data[:4] != b'TMB1' or data[4] not in (1, 2):
        raise InputError(f'{path} is not a TMB1 modbus.bin')
    size = 32 if data[4] == 2 else 24  # version 1, before MB-1d: 24-byte entries, all Fields
    count, = struct.unpack_from('<I', data, 12)
    if len(data) != 32 + size * count:
        raise InputError(f'{path} has a size no map has')
    descriptor = Path(path).with_name('descriptor.bin')
    names = {}
    if descriptor.exists():
        parser = descriptor_parser()
        try:
            model = parser.parse(descriptor.read_bytes())
            names = endpoint_paths(parser, model)
        except ValueError:
            names = {}
    entries = []
    for at in range(32, len(data), size):
        table, registers, address, packed, offset = struct.unpack_from('<BBHII', data, at)
        access = data[at + 14]
        category, part = (data[at + 24], data[at + 25]) if size == 32 else (1, 0)
        name = names.get((category, packed), f'{KINDS.get(category, "endpoint")} {packed:#010x}')
        name += (f'#{PARTS.get(part, part)}' if part else '') + (f' +{offset}' if offset else '')
        # A call's request and number are written only to call it: never written back.
        entries.append(Entry(name, table, address, 1 if table <= 2 else registers, access == 3 and part == 0))
    return data[6], struct.unpack_from('<H', data, 8)[0], entries


def map_from_csv(path):
    text = Path(path).read_text(encoding='utf-8-sig')
    entries = []
    words = {'Coil': 1, 'Discrete input': 2, 'Input register': 3, 'Holding register': 4}
    unit = 0
    for row in csv.DictReader(io.StringIO(text)):
        try:
            table = words[row['Table']]
            # A call's part ("control/Mul#request.value") is written only to call it: never written back.
            entries.append(Entry(row['Path'], table, int(row['Address'], 16),
                                 1 if table <= 2 else int(row['Registers']),
                                 row['Access'] == 'read and write' and '#' not in row['Path']))
            unit = 0 if row.get('Unit id', 'any') == 'any' else int(row['Unit id'])
        except (KeyError, ValueError) as error:
            raise InputError(f'{path} is not the client\'s CSV export: {error}') from None
    return unit, 0, entries


class Master:
    """A Modbus TCP master on a plain socket."""

    def __init__(self, host, port, unit):
        try:
            self.socket = socket.create_connection((host, port), timeout=3)
        except OSError as error:
            raise InputError(f'no connection to {host}:{port}: {error}') from None
        self.unit = unit
        self.transaction = 0

    def request(self, pdu):
        self.transaction = (self.transaction + 1) & 0xFFFF
        self.socket.sendall(struct.pack('>HHHB', self.transaction, 0, len(pdu) + 1, self.unit) + pdu)
        header = self.read(7)
        transaction, _, length, _ = struct.unpack('>HHHB', header)
        if transaction != self.transaction:
            raise InputError('the device answered another transaction')
        return self.read(length - 1)

    def read(self, size):
        data = b''
        while len(data) < size:
            chunk = self.socket.recv(size - len(data))
            if not chunk:
                raise InputError('the device closed the connection')
            data += chunk
        return data

    def close(self):
        self.socket.close()


READ = {1: 1, 2: 2, 3: 4, 4: 3}


def verify(args):
    target = args.target
    host, _, port = target.partition(':')
    source = Path(args.map)
    if source.suffix.lower() == '.csv':
        unit, map_port, entries = map_from_csv(source)
    else:
        unit, map_port, entries = map_from_bin(source)
    master = Master(host, int(port) if port else (map_port or 502), unit or 1)
    failures = 0
    try:
        for entry in entries:
            function = READ[entry.table]
            reply = master.request(struct.pack('>BHH', function, entry.address, entry.width))
            expected = (entry.width + 7) // 8 if entry.table <= 2 else 2 * entry.width
            ok = len(reply) == 2 + expected and reply[0] == function and reply[1] == expected
            print(f'{"ok  " if ok else "FAIL"} {TABLES[entry.table]} 0x{entry.address:04x} {entry.name}'
                  + ('' if ok else f': answered {reply.hex()}'))
            failures += not ok
            if ok and args.write and entry.writable:
                if entry.table == 1:
                    value = reply[2] & 1
                    written = master.request(struct.pack('>BHH', 5, entry.address, 0xFF00 if value else 0))
                else:
                    values = reply[2:]
                    written = master.request(struct.pack('>BHHB', 16, entry.address, entry.width, len(values)) + values)
                again = master.request(struct.pack('>BHH', function, entry.address, entry.width))
                same = written[0] in (5, 16) and again == reply
                print(f'{"ok  " if same else "FAIL"}   written back and read again')
                failures += not same
        # The addresses between the entries of a table answer exception 02.
        for table in (1, 2, 3, 4):
            spans = sorted((e.address, e.address + e.width) for e in entries if e.table == table)
            for (_, end), (start, _) in zip(spans, spans[1:]):
                if end < start:
                    reply = master.request(struct.pack('>BHH', READ[table], end, 1))
                    ok = reply == bytes([READ[table] | 0x80, 2])
                    print(f'{"ok  " if ok else "FAIL"} {TABLES[table]} 0x{end:04x} unmapped: '
                          + ('exception 02' if ok else f'answered {reply.hex()}'))
                    failures += not ok
        # A quantity past the standard's limit answers exception 03.
        reply = master.request(struct.pack('>BHH', 3, 0, 126))
        ok = reply == bytes([0x83, 3])
        print(f'{"ok  " if ok else "FAIL"} 126 registers in one read: '
              + ('exception 03' if ok else f'answered {reply.hex()}'))
        failures += not ok
    except OSError as error:
        raise InputError(f'the connection failed: {error}') from None
    finally:
        master.close()
    print(f'{len(entries)} entries, {failures} wrong answers')
    return 1 if failures else 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest='command', required=True)
    for name in ('record', 'check'):
        command = commands.add_parser(name)
        command.add_argument('image', help='the built firmware: an .elf, or any file read whole')
        command.add_argument('--lock', default='telemetry_modbus_lock.hpp', help='the lock file')
    command = commands.add_parser('verify')
    command.add_argument('target', help='host[:port]')
    command.add_argument('map', help='a modbus.bin (descriptor.bin beside it names the entries) or the CSV export')
    command.add_argument('--write', action='store_true', help='write each writable value back and read it again')
    args = parser.parse_args(argv)
    try:
        return {'record': record, 'check': check, 'verify': verify}[args.command](args)
    except InputError as error:
        print(f'modbus_map.py: {error}', file=sys.stderr)
        return 2


if __name__ == '__main__':
    sys.exit(main())
