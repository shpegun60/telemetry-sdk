# The owner loop of a DeviceServer

[`Loop.cpp`](Loop.cpp) holds the block that
[the tcp README](../../lib/integration/tcp/README.md#the-ready-way-deviceserver)
shows - `flush()`, `pump()`, `accepted()`, `received()` - between its
`loop:begin` and `loop:end` markers, with a fake socket around it. `tests/docs/run.py`
fails when the README block and this file differ, so what the README shows is
what is compiled with `-Werror -pedantic-errors`, linked with
`lib/telemetry/DeviceSources.cpp` and run.

The run puts two requests in one chunk while the socket cannot take bytes: none
is lost, and both are answered once the socket is writable. A request split over
two chunks is answered once, when it is complete.

```sh
python3 tests/docs/run.py --cxx g++ --build-dir /external/docs
```
