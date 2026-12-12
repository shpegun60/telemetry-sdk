# The Modbus lock and modbus_map.py

[`run.py`](run.py) drives [tools/modbus_map/modbus_map.py](../../tools/modbus_map/README.md)
on firmware images it builds itself from [`Image.cpp`](Image.cpp): one Model in
three variants, built with and without a lock, as a firmware is built. It also
drives the tool against the SDK's own device-side server on the host. No board
is used; the only network is one localhost port. It runs on Windows, where the
images are host executables read whole, and on Linux, where they are ELF files
read section by section.

- **`record`**:
  - writes a fresh lock that names every run by its path in its table, with LF
    line ends;
  - an unchanged rebuild leaves the file untouched.
- **`check`**:
  - fails on the build the lock was recorded from, because its values are still
    automatic;
  - passes on the build made under the lock, which serves the same addresses
    with every run locked.
- **Append**: a Field is added in the middle of a group.
  - Every locked value keeps its address.
  - The new value comes after the last holding register.
  - `check` names it, with its table and address, and says what to do.
  - `record` adds it, and the rebuild passes.
- **Retirement**: a removed Field's line is retired, and its registers stay a
  hole.
- **Hand edit**: a line retired by hand stays retired through `record`, even on
  an image that still serves it there. `check` fails until the rebuild gives
  the value a new address after the holes. `record` then locks it there,
  beside its retired line.
- **Refusals**, each with exit 2:
  - a cut image;
  - two different run tables in one image;
  - a descriptor of another Model;
  - `check` without a lock.
- **`verify`** against the image in host mode, behind a localhost relay:
  - passes on the server that serves its map, `--write` included;
  - fails, naming the entries, when the map it is given has moved.
- **Commands and Services** (MB-1d), on a variant with a Command and a Service:
  - `record` names each part as a line of its own, the part after the path
    (`control/Mul#request`, `#call`, `#response`, `#status`);
  - the rebuild under that lock keeps every part at its address, locked;
  - `verify --write` reads every part and writes back only the Fields'
    values: both calls' statuses still read 0, so nothing was called.
- **`--cmake` and `--ninja`**: `telemetry_modbus_lock()` from an installed and
  relocated SDK. A consumer's build records the lock after the image links.

```sh
python3 tests/modbus_map/run.py --cxx g++ --build-dir /tmp/modbus-map --cmake cmake --ninja ninja
python3 tests/modbus_map/run.py --cxx clang++-18 --sanitize --build-dir /tmp/modbus-map-san
```
