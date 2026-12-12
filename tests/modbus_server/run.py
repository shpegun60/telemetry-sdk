#!/usr/bin/env python3
"""The Modbus server and modbus.bin: request by request in C++, then over a real TCP port.

Builds Check.cpp and runs it: every function code, the exceptions, both word
orders, scaled values, getter and setter calls, and modbus.bin read in pieces
(no network). Builds Device.cpp: a DeviceServer with .modbus lists modbus.bin,
whose bytes this script parses on its own; built again with TELEMETRY_MODBUS=0
it lists none, and the Server answers nothing. Then builds Host.cpp, the same
server behind a pipe, opens a TCP port on 127.0.0.1 and relays every Modbus
TCP ADU a master sends to it, and drives the port with two masters: one
written here on the standard library alone, which decodes every reply itself
and reads every entry of modbus.bin at its address, and pymodbus, the
reference master (--pymodbus requires it; otherwise it runs when installed).
With --arm-cxx it compiles Arm.cpp for Cortex-M7 at -Os and reads the object:
no reference to the heap may appear, and the sizes are printed. No board.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import argparse
import os
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import sys
import threading

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SOURCES = ['lib/telemetry/model/Adapter.cpp', 'lib/telemetry/abi/StructuredAbi.cpp']
DEVICE_SOURCES = SOURCES + ['lib/telemetry/encoded/ReadMany.cpp', 'lib/integration/encoded/Dispatcher.cpp',
                            'lib/integration/encoded/ReadManyDispatcher.cpp', 'lib/telemetry/encoded/Batch.cpp',
                            'lib/integration/encoded/BatchDispatcher.cpp', 'lib/resource/protocol/Protocol.cpp',
                            'lib/integration/telemetry/v3/detail/Values.cpp']
SERVER_CHECKS = 107
FNV_BASIS, FNV_PRIME = 0xcbf29ce484222325, 0x100000001b3


def flags(compiler, sanitize):
    result = [compiler, '-std=c++20', '-Wall', '-Wextra', '-Werror', '-pedantic-errors',
              '-fdiagnostics-color=never', '-I' + str(ROOT / 'lib'),
              '-I' + str(ROOT / 'lib/boost_pfr/include'), '-I' + str(ROOT / 'lib/magic_enum')]
    if sanitize:
        result += ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-g']
    return result


def build(compiler, sanitize, source, program, sources=SOURCES, extra=()):
    result = subprocess.run(flags(compiler, sanitize) + list(extra) + [str(HERE / source)] +
                            [str(ROOT / s) for s in sources] + ['-o', str(program)], capture_output=True, text=True)
    if result.returncode:
        sys.exit(f'{source} failed to build:\n' + result.stderr[-6000:])


class Relay:
    """A TCP port on 127.0.0.1 whose every Modbus TCP ADU goes to Host.cpp and back."""

    def __init__(self, program, which):
        self.host = subprocess.Popen([str(program), which], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.lock = threading.Lock()
        self.listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.listener.bind(('127.0.0.1', 0))
        self.listener.listen(4)
        self.port = self.listener.getsockname()[1]
        self.thread = threading.Thread(target=self.accept, daemon=True)
        self.thread.start()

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
                length = struct.unpack('>H', header[4:6])[0]
                rest = self.read(connection, length)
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


class Master:
    """A Modbus TCP master on the standard library alone: builds requests and decodes replies itself."""

    def __init__(self, port, unit=1):
        self.socket = socket.create_connection(('127.0.0.1', port), timeout=2)
        self.unit = unit
        self.transaction = 0x4100

    def request(self, pdu, unit=None):
        self.transaction = (self.transaction + 1) & 0xffff
        unit = self.unit if unit is None else unit
        self.socket.sendall(struct.pack('>HHHB', self.transaction, 0, len(pdu) + 1, unit) + pdu)
        try:
            header = Relay.read(self.socket, 7)
        except socket.timeout:
            return None
        if header is None:
            return None
        transaction, protocol, length, answered = struct.unpack('>HHHB', header)
        if transaction != self.transaction or protocol != 0 or answered != unit:
            raise AssertionError(f'MBAP header {header.hex()} for transaction {self.transaction:#x}')
        return Relay.read(self.socket, length - 1)

    def registers(self, function, address, count):
        reply = self.request(struct.pack('>BHH', function, address, count))
        if reply[0] & 0x80:
            return ('exception', reply[1])
        if reply[0] != function or reply[1] != 2 * count or len(reply) != 2 + 2 * count:
            raise AssertionError(f'reply {reply.hex()}')
        return list(struct.unpack(f'>{count}H', reply[2:]))

    def bits(self, function, address, count):
        reply = self.request(struct.pack('>BHH', function, address, count))
        if reply[0] & 0x80:
            return ('exception', reply[1])
        return [(reply[2 + i // 8] >> (i % 8)) & 1 for i in range(count)]

    def write(self, address, values):
        pdu = struct.pack('>BHHB', 16, address, len(values), 2 * len(values)) + struct.pack(f'>{len(values)}H', *values)
        reply = self.request(pdu)
        return ('exception', reply[1]) if reply[0] & 0x80 else struct.unpack('>BHH', reply)

    def close(self):
        self.socket.close()


def words(value, fmt):
    return list(struct.unpack(f'>{struct.calcsize(fmt) // 2}H', struct.pack('>' + fmt, value)))


def check(results, ok, what):
    results.append((ok, what))
    print(f'{"PASS" if ok else "FAIL"} {what}')


HEAP = ('malloc', 'free', 'calloc', 'realloc', '_Znw', '_Zna', '_Zdl', '_Zda')


def arm_object(compiler, out):
    """The server and modbus.bin as a Cortex-M7 object: no heap, and how large."""
    obj = out / 'arm.o'
    result = subprocess.run([compiler, '-std=c++20', '-Os', '-mcpu=cortex-m7', '-mthumb', '-mfpu=fpv5-d16',
                             '-mfloat-abi=hard', '-ffunction-sections', '-fdata-sections', '-fno-exceptions',
                             '-fno-rtti', '-Wall', '-Wextra', '-Werror', '-I' + str(ROOT / 'lib'),
                             '-I' + str(ROOT / 'lib/boost_pfr/include'), '-I' + str(ROOT / 'lib/magic_enum'),
                             '-c', str(HERE / 'Arm.cpp'), '-o', str(obj)], capture_output=True, text=True)
    if result.returncode:
        sys.exit('Arm.cpp failed to build:\n' + result.stderr[-4000:])
    tool = lambda name: str(Path(compiler).with_name(Path(compiler).name.replace('g++', name)))
    undefined = [name for name in subprocess.run([tool('nm'), '-u', str(obj)], capture_output=True,
                                                 text=True).stdout.split() if name != 'U']
    # The heap, and a library function that throws (a firmware has no exceptions).
    heap = [name for name in undefined if name.startswith(HEAP) or '__throw_' in name]
    sections = subprocess.run([tool('size'), '-A', str(obj)], capture_output=True, text=True).stdout.splitlines()
    code = flash = ram = 0
    for line in sections:
        parts = line.split()
        if len(parts) < 2 or not parts[1].isdigit():
            continue
        name, size = parts[0], int(parts[1])
        if name.startswith('.text') and ('modbus' in name or 'armServeTcp' in name or 'armServeCall' in name or 'armReadMap' in name):
            code += size
        elif name == '.rodata._ZN5bench5plainE':
            flash += size
        elif name.startswith('.bss') and 'modbus' in name:
            ram += size
    print(f'Cortex-M7 -Os: server and modbus.bin code {code} bytes, the bench map {flash} bytes of flash, '
          f'the server object {ram} bytes of RAM; undefined: {" ".join(undefined)}')
    return not heap and code > 0 and flash > 0, heap


def parse_map(data):
    """modbus.bin (TMB1) read on its own: the header, the entries, the checks a host makes."""
    magic, version, words, unit, map_flags, port, reserved, count, fingerprint, map_hash = \
        struct.unpack_from('<4sBBBBHHIQQ', data, 0)
    size = 32 if version == 2 else 24  # version 1, before MB-1d: 24-byte entries, all Fields
    if magic != b'TMB1' or version not in (1, 2) or map_flags != 0 or reserved != 0 or \
            len(data) != 32 + size * count:
        raise AssertionError(f'TMB1 header {data[:32].hex()} for {len(data)} bytes')
    entries, digest = [], FNV_BASIS
    for i in range(count):
        raw = data[32 + size * i:32 + size * (i + 1)]
        for index, byte in enumerate(raw):
            if index != 15:
                digest = ((digest ^ byte) * FNV_PRIME) & 0xffffffffffffffff
        table, registers, address, packed, offset, scalar, served, access, origin, scale = \
            struct.unpack_from('<BBHIIBBBBd', raw)
        category, part = (raw[24], raw[25]) if size == 32 else (1, 0)
        entries.append(dict(table=table, registers=registers, address=address, id=packed, offset=offset,
                            scalar=scalar, served=served, access=access, origin=origin, scale=scale,
                            category=category, part=part))
    return dict(words=words, unit=unit, port=port, fingerprint=fingerprint, hash=map_hash, digest=digest,
                entries=entries)


def check_map(parsed, results):
    entries = parsed['entries']
    check(results, parsed['hash'] == parsed['digest'] and len(entries) == 31,
          'modbus.bin parsed by run.py: 31 entries, the map hash recomputed')
    ordered = all((a['table'], a['address'] + (a['registers'] if a['table'] > 2 else 1)) <= (b['table'], b['address'])
                  or a['table'] < b['table'] for a, b in zip(entries, entries[1:]))
    check(results, ordered, 'modbus.bin: sorted by table and address, no two entries of one table overlap')
    check(results, all(e['table'] in (1, 2, 3, 4) and e['registers'] in (1, 2, 4) and e['access'] in (1, 3) and
                       e['origin'] in (0, 1, 2) and e['scale'] > 0 and e['category'] == 1 and e['part'] == 0
                       for e in entries),
          'modbus.bin: every table, width, access, origin and scale is one the layout allows, every entry a Field\'s')


def verify_map(port, parsed, results):
    """Every entry answers at its address with its width; the next address of each table answers 02."""
    master = Master(port)
    wrong = []
    for e in parsed['entries']:
        if e['table'] in (1, 2):
            answer = master.bits(e['table'], e['address'], 1)
        else:
            answer = master.registers(4 if e['table'] == 3 else 3, e['address'], e['registers'])
        if isinstance(answer, tuple):
            wrong.append(f"table {e['table']} {e['address']:#06x}: exception {answer[1]}")
    ends = {}
    for e in parsed['entries']:
        ends[e['table']] = max(ends.get(e['table'], 0), e['address'] + (e['registers'] if e['table'] > 2 else 1))
    for table, end in ends.items():
        answer = master.bits(table, end, 1) if table in (1, 2) else master.registers(4 if table == 3 else 3, end, 1)
        if answer != ('exception', 2):
            wrong.append(f'table {table} {end:#06x}, past the last entry: {answer}')
    master.close()
    check(results, not wrong, 'stdlib master: every entry of modbus.bin answers at its address with its width, '
          'and the address past each table answers exception 02' + ('; ' + '; '.join(wrong[:4]) if wrong else ''))


def stdlib_master(plain_port, shaped_port, results):
    master = Master(plain_port)
    config = master.registers(3, 0x0002, 8)
    raw = struct.pack('>8H', *config)
    gain, mode, enabled, offset, trim, armed = struct.unpack('>fHHihH', raw)
    check(results, (gain, mode, enabled, offset, trim, armed) == (1.5, 0x1234, 1, -2, -3, 0),
          'stdlib master: holding 0x0002..0x0009 decode as adc/Config (gain, mode, enabled, offset, trim, armed)')
    voltage_energy = master.registers(4, 0x0000, 6)
    voltage = struct.unpack('>f', struct.pack('>2H', *voltage_energy[:2]))[0]
    energy = struct.unpack('>d', struct.pack('>4H', *voltage_energy[2:]))[0]
    check(results, voltage == 230.5 and abs(energy - 1 / 3) < 1e-15,
          'stdlib master: input registers decode as Voltage 230.5 (f32) and Energy 1/3 (f64)')
    check(results, master.bits(1, 0, 1) == [0] and master.bits(2, 0, 1) == [1],
          'stdlib master: coil Relay 0, discrete input Alarm 1')
    check(results, master.write(0x0004, [0x0042]) == (16, 0x0004, 1) and master.registers(3, 0x0004, 1) == [0x42],
          'stdlib master: FC16 writes Config.mode and reads it back')
    check(results, master.registers(3, 0x0025, 1) == ('exception', 2) and master.registers(3, 0, 126) == ('exception', 3),
          'stdlib master: past the last register exception 02, 126 registers exception 03')
    check(results, master.write(0x0002, [0x4000]) == ('exception', 2),
          'stdlib master: half of a float written: exception 02')
    master.close()

    shaped = Master(shaped_port, unit=7)
    check(results, shaped.registers(3, 0x0000, 1) == [150], 'stdlib master: Current x 0.01 reads 150 at unit 7')
    check(results, shaped.registers(3, 0x000d, 4) == words(0x0102030405060708, 'Q')[::-1],
          'stdlib master: the u64 Counter low word first')
    check(results, shaped.request(struct.pack('>BHH', 3, 0, 1), unit=1) is None,
          'stdlib master: unit 1 gets no reply from a map for unit 7')
    shaped.close()


def crc16(data):
    """The CRC-16 of a Modbus RTU frame, computed here apart from the SDK's."""
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def rtu_frame(address, pdu):
    body = bytes([address]) + pdu
    return body + struct.pack('<H', crc16(body))


def identification(pdu):
    """The objects of a 43/14 reply PDU, by id."""
    objects, at = {}, 7
    for _ in range(pdu[6]):
        objects[pdu[at]] = pdu[at + 2:at + 2 + pdu[at + 1]]
        at += 2 + pdu[at + 1]
    return objects


def rtu_checks(program, results):
    """Host.cpp's shaped server taking RTU frames on its pipe (MB-1e), each CRC computed here."""
    host = subprocess.Popen([str(program), 'shaped', 'rtu'], stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    def ask(frame):
        host.stdin.write(struct.pack('>H', len(frame)) + frame)
        host.stdin.flush()
        size = struct.unpack('>H', host.stdout.read(2))[0]
        return host.stdout.read(size) if size else b''

    try:
        read = struct.pack('>BHH', 3, 0, 1)
        reply = ask(rtu_frame(7, read))
        check(results, len(reply) == 7 and reply[:5] == bytes([7, 3, 2, 0, 150]) and
              struct.unpack('<H', reply[5:])[0] == crc16(reply[:5]),
              'RTU: Current x 0.01 reads 150 at address 7, the reply\'s CRC as computed here')
        damaged = bytearray(rtu_frame(7, read))
        damaged[-1] ^= 0xFF
        check(results, ask(bytes(damaged)) == b'' and ask(rtu_frame(8, read)) == b'',
              'RTU: a damaged CRC or another address gets no reply')
        check(results, ask(rtu_frame(0, struct.pack('>BHH', 6, 0, 250))) == b'' and
              ask(rtu_frame(7, read))[3:5] == bytes([0, 250]),
              'RTU: a broadcast write runs, and is not answered')
        reply = ask(rtu_frame(7, bytes([43, 14, 1, 0])))
        check(results, len(reply) > 3 and struct.unpack('<H', reply[-2:])[0] == crc16(reply[:-2]) and
              identification(reply[1:-2]) == {0: b'Bench Vendor', 1: b'PA-3', 2: b'1.4.2'},
              'RTU: 43/14 basic identification - the vendor, the model, the firmware')
    finally:
        host.stdin.write(b'\x00\x00')
        host.stdin.flush()
        host.wait(timeout=10)


def pymodbus_master(plain_port, shaped_port, results):
    import pymodbus
    from pymodbus.client import ModbusTcpClient

    client = ModbusTcpClient('127.0.0.1', port=plain_port, timeout=2, retries=0)
    if not client.connect():
        check(results, False, 'pymodbus connects')
        return
    config = client.read_holding_registers(0x0002, count=8, device_id=1)
    raw = struct.pack('>8H', *config.registers)
    check(results, not config.isError() and struct.unpack('>fHHihH', raw) == (1.5, 0x42, 1, -2, -3, 0),
          f'pymodbus {pymodbus.__version__}: FC03 adc/Config as the stdlib master left it')
    inputs = client.read_input_registers(0x0000, count=2, device_id=1)
    check(results, not inputs.isError() and struct.unpack('>f', struct.pack('>2H', *inputs.registers))[0] == 230.5,
          'pymodbus: FC04 Voltage 230.5')
    coils = client.read_coils(0, count=1, device_id=1)
    discrete = client.read_discrete_inputs(0, count=1, device_id=1)
    check(results, not coils.isError() and not discrete.isError() and coils.bits[0] is False and discrete.bits[0] is True,
          'pymodbus: FC01 Relay off, FC02 Alarm on')
    written = client.write_coil(0, True, device_id=1)
    check(results, not written.isError() and client.read_coils(0, count=1, device_id=1).bits[0] is True,
          'pymodbus: FC05 sets Relay')
    written = client.write_coils(0, [False], device_id=1)
    check(results, not written.isError() and client.read_coils(0, count=1, device_id=1).bits[0] is False,
          'pymodbus: FC15 clears Relay')
    written = client.write_register(0x0013, 9, device_id=1)
    check(results, not written.isError() and client.read_holding_registers(0x0013, count=1, device_id=1).registers == [9],
          'pymodbus: FC06 writes Level')
    values = words(-2.25, 'f') + [7]
    written = client.write_registers(0x0002, values, device_id=1)
    readback = client.read_holding_registers(0x0002, count=3, device_id=1)
    check(results, not written.isError() and readback.registers == values,
          'pymodbus: FC16 writes Config.gain and mode, a partial struct')
    refused = client.write_register(0x0013, 300, device_id=1)
    check(results, refused.isError() and getattr(refused, 'exception_code', None) == 3,
          'pymodbus: 300 into a u8 answered with exception 03')
    missing = client.read_holding_registers(0x0025, count=1, device_id=1)
    check(results, missing.isError() and getattr(missing, 'exception_code', None) == 2,
          'pymodbus: an unmapped register answered with exception 02')
    busy = client.write_registers(0x0015, [0] * 8, device_id=1)
    check(results, busy.isError() and getattr(busy, 'exception_code', None) == 6,
          'pymodbus: a setter answering Busy gives exception 06')
    client.close()

    shaped = ModbusTcpClient('127.0.0.1', port=shaped_port, timeout=2, retries=0)
    shaped.connect()
    info = shaped.read_device_information(read_code=3, object_id=0, device_id=7)
    check(results, not info.isError() and info.information.get(0) == b'Bench Vendor' and
          info.information.get(1) == b'PA-3' and info.information.get(2) == b'1.4.2' and
          info.information.get(6) == b'Bench A' and info.information.get(0x80) == b'bench-0001',
          'pymodbus: 43/14 extended - the vendor, the model, the firmware, the name and the unit\'s id')
    current = shaped.read_holding_registers(0x0000, count=1, device_id=7)
    taps = shaped.read_holding_registers(0x0009, count=4, device_id=7)
    signed = [v - 0x10000 if v & 0x8000 else v for v in taps.registers] if not taps.isError() else []
    check(results, not current.isError() and current.registers == [150] and signed[0] == 2 and signed[2] == -10,
          'pymodbus: scaled Current 150 and Taps 2, ..., -10 at unit 7')
    shaped.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cxx', default=os.environ.get('CXX', 'g++'))
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--pymodbus', action='store_true', help='fail when pymodbus is not installed')
    parser.add_argument('--arm-cxx', help='an arm-none-eabi-g++ for the Cortex-M7 object')
    args = parser.parse_args()
    compiler = shutil.which(args.cxx) or args.cxx
    out = args.build_dir.resolve()
    out.mkdir(parents=True, exist_ok=True)
    suffix = '.exe' if os.name == 'nt' else ''

    checker, host = out / ('check' + suffix), out / ('host' + suffix)
    build(compiler, args.sanitize, 'Check.cpp', checker)
    ran = subprocess.run([str(checker)], capture_output=True, text=True)
    print(ran.stdout, end='')
    if ran.returncode or f'checks={SERVER_CHECKS} failures=0' not in ran.stdout:
        sys.exit('the server checks failed' + (ran.stderr and '\n' + ran.stderr))

    results = []
    device, device_off = out / ('device' + suffix), out / ('device-off' + suffix)
    build(compiler, args.sanitize, 'Device.cpp', device, DEVICE_SOURCES)
    dumped = out / 'modbus.bin'
    listed = subprocess.run([str(device), str(dumped)], capture_output=True, text=True)
    print(listed.stdout, end='')
    check(results, listed.returncode == 0 and '/telemetry/modbus.bin' in listed.stdout,
          'DeviceServer with .modbus lists /telemetry/modbus.bin after the telemetry\'s files; without, none')
    if listed.returncode:
        sys.exit('Device.cpp failed' + (listed.stderr and '\n' + listed.stderr))
    parsed = parse_map(dumped.read_bytes())
    check_map(parsed, results)
    build(compiler, args.sanitize, 'Device.cpp', device_off, DEVICE_SOURCES, ['-DTELEMETRY_MODBUS=0'])
    off = subprocess.run([str(device_off)], capture_output=True, text=True)
    print(off.stdout, end='')
    check(results, off.returncode == 0 and 'modbus.bin' not in off.stdout,
          'TELEMETRY_MODBUS=0: .modbus accepted, no modbus.bin, an empty map, no reply')

    build(compiler, args.sanitize, 'Host.cpp', host)
    plain, shaped = Relay(host, 'plain'), Relay(host, 'shaped')
    try:
        verify_map(plain.port, parsed, results)
        stdlib_master(plain.port, shaped.port, results)
        try:
            import pymodbus  # noqa: F401
            have = True
        except ImportError:
            have = False
        rtu_checks(host, results)
        if have:
            pymodbus_master(plain.port, shaped.port, results)
        elif args.pymodbus:
            sys.exit('--pymodbus: pymodbus is not installed')
        else:
            print('pymodbus not installed: the reference master was not run')
    finally:
        plain.close()
        shaped.close()
    if args.arm_cxx:
        ok, heap = arm_object(shutil.which(args.arm_cxx) or args.arm_cxx, out)
        check(results, ok, 'Cortex-M7: no reference to the heap or to a throw' + (': ' + ', '.join(heap) if heap else ''))
    failed = [what for ok, what in results if not ok]
    if failed:
        sys.exit(f'{len(failed)} TCP checks failed')
    print(f'Modbus server: {SERVER_CHECKS} request checks, {len(results)} checks over TCP')


if __name__ == '__main__':
    main()
