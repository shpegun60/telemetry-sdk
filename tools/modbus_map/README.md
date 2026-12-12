# modbus_map.py

The Modbus map's one host tool ([ModbusMap.md](../../doc/ModbusMap.md)). It
records the optional lock from a built firmware, checks it, and proves that a
running device serves the map it publishes. It is not a product Modbus client:
telemetry gives none, and third-party masters poll the device.

Python 3.10 or newer, standard library only. It reads a firmware image itself
and speaks Modbus TCP over a plain socket. It runs from any working directory,
and loads the SDK's descriptor parser from `../telemetry_codegen/parser.py`
beside it. An installed SDK puts both under `share/telemetry/tools/`.

## What it reads

- **An image**: the built firmware. For an `.elf`, the tool reads its allocated
  sections. Any other file, such as a raw `.bin` or a host executable, it reads
  whole. The image must carry two things:
  - the run table behind the `TMBR` marker, which `modbus::Server` keeps in
    flash: version, length and hash (format in
    [Server.hpp](../../lib/integration/modbus/Server.hpp)). Version 2 names
    each run's part of a Command or a Service; version 1, before MB-1d, is
    read too;
  - the packed descriptor of the same fingerprint, which names each run by
    its path.

  The tool never parses C++ and never recomputes a layout, so it cannot
  disagree with the compiler. These are errors, never guesses:
  - no marker, or two different run tables;
  - a hash that does not match;
  - no descriptor of the run table's fingerprint.
- **A map**, for `verify`: either a `modbus.bin` (a `descriptor.bin` beside it
  names the entries), or the client's CSV export.

## The three commands

```sh
python tools/modbus_map/modbus_map.py record firmware.elf --lock Core/Inc/telemetry_modbus_lock.hpp
python tools/modbus_map/modbus_map.py check  firmware.elf --lock Core/Inc/telemetry_modbus_lock.hpp
python tools/modbus_map/modbus_map.py verify 10.0.0.7 devices/bench/telemetry/modbus.bin [--write]
```

- **`record <image>`** writes the lock:
  - every run, named by its path, at the address the image serves; a part of
    a Command or a Service is named by its path and part, such as
    `control/Scale#request`, `#call`, `#response` and `#status`;
  - every old line that no run serves as written, kept as `retired`, so its
    addresses stay a hole that the next build never reuses;
  - a line you retired by hand stays retired.

  The file is rewritten only when its content changes, so neither the build
  tree nor the editor sees a change when nothing moved. An image that serves
  no value is refused: an empty lock would not compile.
- **`check <image>`** changes nothing. It fails when:
  - the lock would change: a value it lacks, a value it holds elsewhere or at
    another width, or a line that is not retired yet;
  - a value is still automatic in the image. The image was built before the
    lock held that value; rebuild after `record`.

  Use it in the Release post-build step and in CI.
- **`verify <host[:port]> <map>`** polls a running device by its map:
  - every entry must answer with its function code and width;
  - the unmapped addresses between entries must answer exception 02;
  - 126 registers in one read must answer exception 03.

  `--write` also writes each writable Field value back with the value just
  read, then reads it again. Nothing else is ever written: the request and the
  call number of a Command or a Service are read, never written, because a
  write would call it. The port is the one the map
  names, else 502. The unit id is the map's, and 1 when the map answers any.
  It prints one line per entry and a summary.

## The lock

`telemetry_modbus_lock.hpp` goes beside `telemetry_config.hpp`, on the same
include path. `telemetry/modbus/Map.hpp` picks it up with `__has_include`:

```cpp
inline constexpr telemetry::modbus::LockEntry telemetryModbusLock[] = {
    {"power/metrology/Voltage", telemetry::modbus::Input,   0x0000,     2},
    {"power/metrology/Energy",  telemetry::modbus::Input,   0x0002,     4, telemetry::modbus::retired},
    {"adc/Config",              telemetry::modbus::Holding, 0x0002,     3},
};
```

The output is a contract. It is byte-for-byte deterministic: sorted by table
and address, fixed column alignment, LF line ends, no time stamp. A diff
therefore shows only what moved. Edit it by hand only to retire a line: append
`, telemetry::modbus::retired`.

## In a build

- **CubeIDE**: Project Properties › C/C++ Build › Settings › Build Steps ›
  Post-build steps:
  `python ../tools/modbus_map/modbus_map.py record ${ProjName}.elf --lock ../Core/Inc/telemetry_modbus_lock.hpp`
- **CMake**: `telemetry_modbus_lock(firmware)`, from the `modbus_server`
  component. It adds the same step after `firmware` links and writes the lock
  beside the target's sources unless `LOCK <file>` names it. `CHECK` runs
  `check` instead, for a Release build.

The lock trails the build by one step, and that is harmless:
- build N serves the old lock plus the appended values;
- `record` writes exactly that;
- build N+1 serves the same addresses.

## Exit codes

- 0: done.
- 1: a difference, or a wrong answer.
- 2: the input is wrong: no marker, a bad hash, an unreadable file, no
  connection.

Checked by [tests/modbus_map](../../tests/modbus_map/run.py).
