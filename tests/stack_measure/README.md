# Stack of a DeviceServer on a Cortex-M7

`run.py` builds `Probe.cpp` with the SDK's one device source
(`lib/telemetry/DeviceSources.cpp`) for a Cortex-M7 at `-Os` and `-O0` and runs
each image in QEMU's `mps2-an500` (a Cortex-M7 with an FPU), with semihosting
for output. No board, no COM port, no network.

```sh
python tests/stack_measure/run.py --build-dir /external/stack \
  --gxx arm-none-eabi-g++ --qemu qemu-system-arm
```

The compiler is the one STM32CubeIDE ships (GCC 14.3.1 measured; a distribution's
`arm-none-eabi-g++` also works). QEMU is `qemu-system-arm` from the distribution
or, on Windows, from MSYS2 (`pacman -S mingw-w64-ucrt-x86_64-qemu`).

How it measures: the stack lives alone in its own 32 KB region and is painted
with a pattern below the stack pointer; one request is handed to the owner loop
of [the tcp README](../../lib/integration/tcp/README.md) (`received()`, then
`DeviceServer::receive()`, the dispatcher and the application's getter); the
lowest word that no longer holds the pattern is the high-water mark. Every
scenario also checks that its reply is the real one (status, payload size), so a
request refused early cannot pass for a shallow measurement, and a function that
touches exactly 1024 bytes must read 1024 to 1088 (`calibration-1024`).

Profiles: Resource LIST and READ, the session write, Field read, Field write,
Command, Service, ReadMany of 8 Fields, a Batch of 32 items (eight of each of
write, Command, Service and read), the subscription write and one push of 8
Fields. The figure includes the owner loop's frames and excludes an interrupt's
exception frame and any transport's own frames. The model is small on purpose
(a 7-byte struct, getters that call nothing): a model with larger payloads or
getters that call deeper needs its own measurement. Results are in the tcp
README.
