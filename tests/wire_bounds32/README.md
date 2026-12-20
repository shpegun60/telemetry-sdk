# Parsers on corrupted lengths and counters, 32-bit

Each case feeds a length or count that made the old `offset + length` or `size * count`
check wrap a 32-bit `size_t` (so the check passed and the parser read past the buffer),
and one that is only just past the buffer. See `Check.cpp` for the cases:
`ModbusMapWire::parse`, `IdentityWire::parse`, the Modbus map's Range attribute reader.

```sh
python tests/wire_bounds32/run.py --build-dir build/wire-bounds32
```

The host build runs always (64-bit size_t: the bounds checks as plain checks). The
32-bit build is `arm-none-eabi-g++` in ARM state, no libc, executed by `qemu-arm`;
`--require-32` turns a missing tool into a failure (the Cortex-M7 job uses it).
Windows: run it in WSL, where both tools are installed.
