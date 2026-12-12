# The Modbus server

[`run.py`](run.py) checks
[`integration/modbus/Server.hpp`](../../lib/integration/modbus/Server.hpp) and its
`/telemetry/modbus.bin` in four ways:
- request by request;
- through a `DeviceServer`;
- over a real TCP port against two masters;
- with an ARM compiler, on Cortex-M7.

No board is used. The behaviour checked is the one the
[Modbus map design](../../doc/ModbusMap.md) describes.

- [`Bench.hpp`](Bench.hpp) holds the Model both programs serve:
  - every kind of Field Modbus carries;
  - getters and setters that count their calls;
  - setters that answer Busy or InvalidValue;
  - a plain map, and one with two scaled Fields, the low word first and unit 7;
  - a second Model with Commands and Services (MB-1d): a Command without a
    request, one whose request has a range, and a Service whose answer its
    request decides; its maps automatic, pinned with read-only values as
    holding registers, read-only, scoped and locked.
- [`Check.cpp`](Check.cpp) is built and run. It makes 107 checks: requests whose
  replies are compared byte for byte, and `modbus.bin` read back in pieces of
  seven bytes. The requests cover:
  - every function code (01-06, 15, 16), and a read that starts inside a value
    or spans two Fields;
  - an f32, an f64, a u64 in both word orders, an enum code, a u8 and an s8
    sign-extended;
  - a partial struct write (one getter, one setter, the other members kept) and
    a whole one (no getter);
  - scaled reads and writes, with saturation and NaN;
  - every exception of the design's table: 01, 02 (unmapped, past the end, half
    a value), 03 (quantity, byte count, a value its type or enum cannot hold,
    a value outside the range a member or a Field declares - the setter not
    called -, a coil value, InvalidValue) and 06 (Busy);
  - a write over two Fields that stops at the one that refuses;
  - `serve(false)`;
  - the MBAP header (transaction id echoed, a wrong protocol id or length
    answered with nothing) and the unit id;
  - calls: a Command by FC06 and its retry with the same number (not called
    again), one by FC16 with its request read back, a request outside its
    range (03, nothing called), Busy (06, answered the same on a retry),
    Accepted, a Service's response and status in one read, its refusals (03
    with the response zeroed, 06, 04), a write over a Field and a call
    together, a call number written without its request or over part of it
    (02), the pinned map with read-only values as holding registers, and the
    maps read-only, scoped and locked;
  - RTU (MB-1e): the CRC of the standard's example, the frame silences, a
    reply framed with its CRC, no reply to another address, a damaged CRC or a
    short frame, a broadcast read ignored and a broadcast write run unanswered,
    unit 0 answering any address;
  - function code 43/14 (MB-1e): the basic, regular and extended objects from
    an `IdentityFile` and the map's vendor, one object read alone, a stream
    started from an object, an object the device lacks (02), a bad read code
    (03), another MEI type (01), a stream of long texts split with "more
    follows", empty texts without an identity, and 43/14 over RTU.

  For `modbus.bin` it checks the header (TMB1, the word order, the unit and
  port, the entry count, the descriptor's fingerprint, the hash), the order of
  the entries, the entries of a struct's members and of a scaled Field, and an
  empty file while serving is off. Then it reads the same bytes as a host does,
  with `wire/ModbusMapWire.hpp`: accepted with the header and an entry as
  served, and refused, each for its own reason, with a wrong magic, version,
  reserved bit, size, hash, entry or order, when empty, with a reserved entry
  byte set and with a Field's entry naming a call's part. A version-1 map
  (24-byte entries) is still read. The call map's file names each part with
  its category, and the TMBR image carries the part and category of each run.
- [`Device.cpp`](Device.cpp) builds the Model's `DeviceServer` with
  `.modbus = true` and without it. The first must list `/telemetry/modbus.bin`
  after the telemetry's four files, and the second none. The file is read
  through the table and written out. `run.py` parses it with its own TMB1
  reader: the size, the header, the order and the hash recomputed. Built with
  `TELEMETRY_MODBUS=0`, `.modbus` must list nothing, the map must be empty and
  the Server must answer nothing.
- [`Host.cpp`](Host.cpp) is the same server behind a pipe. `run.py` opens a
  port on 127.0.0.1 and relays every Modbus TCP ADU between that port and
  `Host.cpp`, so the SDK needs no socket code of its own to meet a real
  master. Two masters then drive the port:
  - a master written in `run.py` on the standard library alone. It builds
    every request and decodes every reply itself. It also reads every entry
    of the parsed `modbus.bin` at its address with its width, and expects
    exception 02 just past each table;
  - pymodbus, the reference master, on all eight function codes, the
    exceptions, the scaled values and 43/14 (the extended identification).

  `Host.cpp` also takes RTU frames (`host shaped rtu`): `run.py` sends frames
  whose CRC it computes itself, and checks the replies' CRC, the silence to
  another address and to a damaged CRC, a broadcast write, and 43/14 over RTU. `--pymodbus` makes it required, as CI
    does with pymodbus 3.16.3; without the flag it runs whenever pymodbus is
    installed.

- [`Arm.cpp`](Arm.cpp), with `--arm-cxx`, is compiled at `-Os` for Cortex-M7.
  The object may not reference malloc, free, operator new or a library function
  that throws (`__throw_*`: a firmware has no exceptions). The sizes are
  printed: the code of both servers (the plain map's and the call map's), of
  RTU and of `modbus.bin`, 9,884 bytes with GCC 14.3; the bench map, 568
  bytes of flash; the plain server object, 56 bytes of RAM (its identity's two
  pointers among them). CI runs this in the Cortex-M7 module job.

```sh
python3 -m venv /tmp/mb && /tmp/mb/bin/pip install pymodbus==3.16.3
/tmp/mb/bin/python tests/modbus_server/run.py --pymodbus --build-dir /tmp/modbus-server
python3 tests/modbus_server/run.py --cxx clang++-18 --sanitize --build-dir /tmp/modbus-server-san
python3 tests/modbus_server/run.py --arm-cxx arm-none-eabi-g++ --build-dir /tmp/modbus-server-arm
```
