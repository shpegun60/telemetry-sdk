# Modbus maps decided at compile time

[`run.py`](run.py) holds [`telemetry/modbus/Map.hpp`](../../lib/telemetry/modbus/Map.hpp)
to the layout the [Modbus map design](../../doc/ModbusMap.md) describes. No
board and no network are used.

- [`Producer.cpp`](Producer.cpp) is built and run. Its group-tree Model has:
  - numbers of every width, an enum, scalar bools and read-only Fields;
  - a struct with a bool and a nested struct inside it;
  - an array;
  - a Command without a request and a Service with a request and a response
    (MB-1d).

  It prints seven maps of that Model run by run, and `run.py` compares them
  line by line with the expected layout. The calls come after every Field in
  each map that takes them, a part after its path (`control/Scale#request`):
  - **automatic**: no options;
  - **shaped**: `only` and `except`, two pins, a scaled Field, the low word
    first and unit 7;
  - **read-only**: `readOnly()`;
  - **as holding**: `readOnlyAsHolding()`.
  - **locked** (MB-1b): `lock(...)` with a pin. Config and Energy keep their
    locked addresses; Taps, grown from 2 to 4 registers, takes a new one and
    its old line stays a hole; a retired line keeps its addresses free, so
    the automatic values come after it; Voltage's pin wins over its line.
  - **unlocked**: `noLock()`, the automatic layout.
  - **calls**: `only("control")` with the Service pinned at 0x4000: its
    request and call number from the pin in holding, its response and status
    from the pin in input, the Command after them.

  For each run the comparison checks the table, the first address, the
  register count, the access, the origin and the scale. Every address of
  every run must also find its run by the map's binary search.
- [`Negative.cpp`](Negative.cpp) is compiled. `CASE=0` holds accepted forms
  and must build, a lock with a hole and a retired line among them, and the
  calls alone with one pinned, and a vendor of 64 characters. Each of 29
  refused cases must fail with its own refusal:
  - a path that names nothing (in a pin, `only` or `except`);
  - a pin or a scale on a member instead of a whole Field;
  - pins that overlap;
  - a map past address 65535;
  - a pin address past 65535;
  - a scale on a struct or a bool;
  - a scale that is zero or negative;
  - a Field pinned twice;
  - an option written twice;
  - a pin outside the scope;
  - two lock lines that overlap, a locked Field over a pinned one, a lock line
    of no width or past 65535, `noLock()` twice;
  - a scale on a Service, a pin on a call `readOnly()` leaves out, a call
    pinned so that its status runs past 65535, a call's number over a pinned
    Field, `only` naming a call that does not exist;
  - a vendor of 65 characters or with a tab, and a vendor given twice.

```sh
python3 tests/modbus_layout/run.py --cxx g++ --build-dir /tmp/modbus-layout
python3 tests/modbus_layout/run.py --cxx clang++-18 --sanitize --build-dir /tmp/modbus-layout-san
```
