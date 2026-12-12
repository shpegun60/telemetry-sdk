# The Modbus server

[`run.py`](run.py) checks
[`telemetry/modbus/Server.hpp`](../../lib/telemetry/modbus/Server.hpp) in two
ways: request by request, and over a real TCP port against two masters. No
board is used. The behaviour checked is the one the
[Modbus map design](../../doc/ModbusMap.md) describes.

- [`Bench.hpp`](Bench.hpp) holds the Model both programs serve:
  - every kind of Field Modbus carries;
  - getters and setters that count their calls;
  - setters that answer Busy or InvalidValue;
  - a plain map, and one with two scaled Fields, the low word first and unit 7.
- [`Check.cpp`](Check.cpp) is built and run. It makes 45 requests and checks
  each reply byte for byte:
  - every function code (01-06, 15, 16), and a read that starts inside a value
    or spans two Fields;
  - an f32, an f64, a u64 in both word orders, an enum code, a u8 and an s8
    sign-extended;
  - a partial struct write (one getter, one setter, the other members kept) and
    a whole one (no getter);
  - scaled reads and writes, with saturation and NaN;
  - every exception of the design's table: 01, 02 (unmapped, past the end, half
    a value), 03 (quantity, byte count, a value its type or enum cannot hold,
    a coil value, InvalidValue) and 06 (Busy);
  - a write over two Fields that stops at the one that refuses;
  - `serve(false)`;
  - the MBAP header (transaction id echoed, a wrong protocol id or length
    answered with nothing) and the unit id.
- [`Host.cpp`](Host.cpp) is the same server behind a pipe. `run.py` opens a
  port on 127.0.0.1 and relays every Modbus TCP ADU between that port and
  `Host.cpp`, so the SDK needs no socket code of its own to meet a real
  master. Two masters then drive the port:
  - a master written in `run.py` on the standard library alone, which builds
    every request and decodes every reply itself;
  - pymodbus, the reference master, on all eight function codes, the
    exceptions and the scaled values. `--pymodbus` makes it required, as CI
    does with pymodbus 3.16.3; without the flag it runs whenever pymodbus is
    installed.

```sh
python3 -m venv /tmp/mb && /tmp/mb/bin/pip install pymodbus==3.16.3
/tmp/mb/bin/python tests/modbus_server/run.py --pymodbus --build-dir /tmp/modbus-server
python3 tests/modbus_server/run.py --cxx clang++-18 --sanitize --build-dir /tmp/modbus-server-san
```
