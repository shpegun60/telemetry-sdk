# The owner loop of a DeviceServer

[`Loop.cpp`](Loop.cpp) holds the block that
[the tcp README](../../lib/integration/tcp/README.md#the-ready-way-deviceserver)
shows - `begin()`, `flush()`, `pump()`, `accepted()`, `received()` - between its
`loop:begin` and `loop:end` markers, with a fake socket and a fake chip around it. `tests/docs/run.py`
fails when the README block and this file differ, so what the README shows is
what is compiled with `-Werror -pedantic-errors`, linked with
`lib/telemetry/DeviceSources.cpp` and run.

The run puts two requests in one chunk while the socket cannot take bytes and a
third in the next chunk: none is lost, and all three are answered once the socket
is writable. A request split over
two chunks is answered once, when it is complete.

`begin()` gives the device its ID, the chip's own number, so every board that runs
this code is a device of its own to a host. On an STM32 it works as it stands; on
another chip its first line does not compile until that chip's number stands there
([which device it is](../../doc/user/GettingStarted.md#step-11-say-which-device-it-is)).
The run gives the fake chip two numbers and reads two IDs.

```sh
python3 tests/docs/run.py --cxx g++ --build-dir /external/docs
```
