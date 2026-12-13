# Descriptor discovery without Qt or heap

Run from the repository root with a fresh external directory:

```sh
python3 -B tests/files_discovery/run.py --cxx g++ --arm-cxx arm-none-eabi-g++ --build-dir /external/discovery-gcc
python3 -B tests/files_discovery/run.py --cxx clang++-18 --sanitize --build-dir /external/discovery-san
```

`files::DescriptorDiscovery` (`lib/integration/files/Discovery.hpp`) is the
discovery before admission that a client on a microcontroller runs, and that the
Qt transports run through `qt::DescriptorBootstrap`.

`Discovery.cpp` drives it against a real `DeviceServer` fed whole frames, as over
a COBS UART, with `operator new` and `operator delete` trapped for the whole run:

- the profile TCP serves, into a caller's buffer: the session written to
  `session.bin`, both capability records naming it, every listed path through
  the `Listed` hook, and a Field read answered under that session;
- a copy sharing the storage while the original starts over, and the hooks kept
  across a reset;
- storage from a hook asked once with the descriptor's size, a buffer that
  replaces the hook, a buffer too small and no storage at all (`DescriptorSize`);
- the refusals a device can cause: no descriptor, one listed twice, a required
  capability missing, a descriptor longer than its Stat, a size no client takes.

Built with `-DDISCOVERY_HEAP_CONTROL` it allocates once and must stop at the
trap (exit 86). The portable header's dependency closure must not reach Qt, a
transport, a client or `Telemetry.hpp`.

With `--arm-cxx`, `Arm.cpp` - the loop a firmware client writes around one link
exchange - is compiled for a Cortex-M7 without exceptions or RTTI at `-O2` and
`-Os`. Its object may reference no allocation or exception support (`nm -u`),
and its code (every `.text` section) and `telemetry_discover`'s stack frame are
held to the budgets in `run.py`: measured 3448 / 200 bytes at `-O2` and
3190 / 216 at `-Os` with GCC 13.2.1.
