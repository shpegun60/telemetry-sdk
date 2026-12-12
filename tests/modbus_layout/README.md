# Modbus maps decided at compile time

[`run.py`](run.py) holds [`telemetry/modbus/Map.hpp`](../../lib/telemetry/modbus/Map.hpp)
to the layout the [Modbus map design](../../doc/ModbusMap.md) describes. No
board and no network are used.

- [`Producer.cpp`](Producer.cpp) is built and run. Its group-tree Model has:
  - numbers of every width, an enum, scalar bools and read-only Fields;
  - a struct with a bool and a nested struct inside it;
  - an array.

  It prints four maps of that Model run by run, and `run.py` compares them
  line by line with the expected layout:
  - **automatic**: no options;
  - **shaped**: `only` and `except`, two pins, a scaled Field, the low word
    first and unit 7;
  - **read-only**: `readOnly()`;
  - **as holding**: `readOnlyAsHolding()`.

  For each run the comparison checks the table, the first address, the
  register count, the access, the origin and the scale. Every address of
  every run must also find its run by the map's binary search.
- [`Negative.cpp`](Negative.cpp) is compiled. `CASE=0` holds accepted forms
  and must build. Each of 16 refused cases must fail with its own refusal:
  - a path that names nothing (in a pin, `only` or `except`);
  - a pin or a scale on a member instead of a whole Field;
  - pins that overlap;
  - a map past address 65535;
  - a pin address past 65535;
  - a scale on a struct or a bool;
  - a scale that is zero or negative;
  - a Field pinned twice;
  - an option written twice;
  - a pin outside the scope.

```sh
python3 tests/modbus_layout/run.py --cxx g++ --build-dir /tmp/modbus-layout
python3 tests/modbus_layout/run.py --cxx clang++-18 --sanitize --build-dir /tmp/modbus-layout-san
```
