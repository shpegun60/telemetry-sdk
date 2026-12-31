<a id="telemetry-та-файли-через-cobs"></a>

# Telemetry and files over COBS

Authors: Ruslan Kovtun (shpegun60), codexAi. [MIT](../../LICENSE).

The complete host program uses the **real**
[`cobs::Endpoint`](https://github.com/shpegun60/cobs), a fixed `wire::Pool`,
CRC16 and the existing [device facade](../device_integration/README.md).
The fake transport only passes bytes between two endpoints; it does not replace the
COBS encoder, decoder, CRC, storage or the telemetry codec.

| File | Purpose |
| --- | --- |
| [main.cpp](main.cpp) | Two endpoints, sender/busy callbacks, RX in pieces, Direct and Resource requests, ownership checks |
| [CMakeLists.txt](CMakeLists.txt) | A build with an explicitly given COBS checkout; the dependency is not added to the telemetry core |
| [Api.cpp](../device_integration/Api.cpp) | The Device, the Model, the files and the handler of one complete application body; firmware gives it the [chip's number](../device_integration/README.md#which-device-it-is) at the start |
| [Device.cpp](../device_integration/Device.cpp) | The application rules and the state change |
| [Transport guide](../../doc/user/COBSIntegration.md) | Step-by-step connection to your own program and UART |

<a id="зібрати-окремо"></a>

## Build it separately

The upstream revision that is checked:
[`da93b2fc21c9bf098e3784c15c39df84f882ee67`](https://github.com/shpegun60/cobs/commit/da93b2fc21c9bf098e3784c15c39df84f882ee67).
COBS is taken as a separate checkout. Its source files are not copied into
`lib/telemetry`, and the COBS repository is not changed.

```sh
git clone https://github.com/shpegun60/cobs.git /path/to/cobs
git -C /path/to/cobs checkout da93b2fc21c9bf098e3784c15c39df84f882ee67
cmake -S examples/cobs_integration -B /path/to/output/cobs \
  -DCOBS_ROOT=/path/to/cobs -DCMAKE_BUILD_TYPE=Release
cmake --build /path/to/output/cobs
ctest --test-dir /path/to/output/cobs --output-on-failure
```

For MinGW choose your installed compiler and CMake generator. Qt and a
connected board are not needed. `COBS_ROOT` is the path to the repository that contains `src/`,
not the path to `src/cobs/`. The example uses the pinned `tiny_delegate` from the
telemetry checkout; no separate COBS submodules are needed for it.

The runner with the compiler/input/image hashes and logs:

```sh
python tests/cobs/run.py --cobs-root /path/to/cobs \
  --cxx g++ --build-dir /path/to/output/cobs-checks
python tests/cobs/run.py --cobs-root /path/to/cobs \
  --cxx clang++-18 --sanitize --build-dir /path/to/output/cobs-san
```

ARM `--arm --cxx /path/to/arm-none-eabi-g++` compiles/links O2/Os/Og,
does not run the firmware and does not open ST-LINK/COM. The host transport is also not
a confirmation of UART DMA or Ethernet on the hardware.

<a id="які-байти-передаються"></a>

## Which bytes are sent

```text
COBS(length_le | application body | CRC16(body)) | 00

application body:
  route=1 | operation | u32 LE packed ID | canonical native payload
  route=2 | generic resource packet
```

COBS already sets the frame boundary. The additional `u16 length` of
`device_integration::StreamReceiver` is **not used** here.
`Packet::data()` is passed directly to `app::api::onCompletePacket()`.
The reply body likewise goes through the COBS builder and the endpoint.

The example chose `cobs::Format<crc::Crc16Bitwise, 128>`: a useful application
body of up to 128 bytes, a CRC trailer of 2 bytes and a length of 1 byte. The peers agree on
the same Format/CRC; there is no automatic detection of the configuration.
A Resource READ response includes the application route and its own 12-byte header,
so here it has at most 115 bytes of data. For large telemetry values
increase the Format and the application buffers according to your wire/scratch bounds.

<a id="перевірені-сценарії"></a>

## Verified scenarios

368 executed conditions check:

- a Direct Read/Write of one Field, with Applied and InvalidValue confirmed;
- a Command without a Request and a Service with a Request/Response;
- a wrong bool byte: dispatch InvalidPayload, the setter is not called;
- LIST/STAT/READ and a partial WRITE with only the suffix sent again;
- COBS frames with zero bytes, RX in pieces of three bytes;
- an accepted TX borrow, the return of the block through `poll()` and keeping the Message on Busy;
- a physical gap, dropping an incomplete frame up to the delimiter and the next complete frame.
- a damaged payload byte with the COBS code/length/CRC/delimiter unchanged:
  `crc_errors` grows, no packet appears, the application callbacks are not
  called, the next correct request works at once;
- an echo of all 128 application bytes both ways, zeros included, and
  the return of the TX/RX blocks after Busy and the end of the borrow; an attempt at 129 bytes
  is rejected without changing the payload already built.

The public operations and statuses are described in
[TransportWalkthrough](../../doc/user/TransportWalkthrough.md).
COBS adds no telemetry ID, sessions, application limits or automatic retries.
