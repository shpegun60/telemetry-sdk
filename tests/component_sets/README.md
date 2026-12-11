# Component sets: a device and a portable host

[`run.py`](run.py) holds the two sets a newcomer asks for (API-2, finding 11).

- **A device without CMake.** [`Device.cpp`](Device.cpp) includes only
  `<telemetry/Device.hpp>` and is compiled with
  [`lib/telemetry/DeviceSources.cpp`](../../lib/telemetry/DeviceSources.cpp)
  as its only SDK source, as an STM32CubeIDE project builds it. It answers a
  host's discovery over whole frames: LIST, `session.bin` written, a FieldRead.
- **The installed sets.** The SDK is installed with
  `-DTELEMETRY_COMPONENTS=device;host`, the installation moved, and a consumer
  built with `find_package(Telemetry ... COMPONENTS device host)`:
  `Device.cpp` linking `Telemetry::device`, and [`Host.cpp`](Host.cpp)
  including only `<telemetry/Host.hpp>` and linking `Telemetry::host`, which
  makes the Encoded backend, the DynamicClient, a Subscriber and a watch by
  paths. Both headers must be in the installation.

```sh
python3 -B tests/component_sets/run.py --build-dir /external/component-sets --cxx g++
```

`--sanitize` builds all three with ASan and UBSan. Each program must report
its checks with no failure (14, 14 and 4).
