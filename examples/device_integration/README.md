<a id="приклад-бізнес-клас-фасад-і-приймання-потоку"></a>

# Example: a business class, a facade and stream reception

This is a complete small C++20 application. It shows how to connect the library to
a class implemented in a `.cpp`, keep the tables inside a facade and hand it
complete requests from UART or TCP. The program runs on the host: instead of a driver
`main.cpp` feeds real pieces of bytes into a bounded receiver and checks the replies.

| File | Responsibility |
| --- | --- |
| [Device.hpp](Device.hpp), [Device.cpp](Device.cpp) | Two configuration blocks, value validation, the state change, call counters |
| [Api.hpp](Api.hpp) | The application's runtime API: native calls, IDs, byte spans, the stream receiver |
| [Api.cpp](Api.cpp) | The single owner, the `device` group in `Model{...}`, handles, the Workspace, the resource providers and routing |
| [main.cpp](main.cpp) | A host client and the checks of the native/encoded/resource/stream paths; in firmware, your start-up code and tasks |
| [CMakeLists.txt](CMakeLists.txt) | A separate executable of the example with the library's compiled sources it needs |

The model is one group `device` of the group tree: Fields, Commands and Services together.
The facade's native operations go through handles, and the published IDs from `Api.hpp`
are checked against the paths, as in [QuickStart.cpp](../user_guide/QuickStart.cpp)
and [group_tree](../group_tree/README.md):

```cpp
constexpr ts::Model model{ts::group("device",
    ts::field<&Device::readPeriod, &Device::writePeriod>("Period", device),
    ts::command<&Device::reset>("Reset", device),
    ts::service<&Device::sample>("Sample", device))};
constexpr auto period = ts::endpoint<model, "device/Period">;
static_assert(period.id == 0); // the ID for your own protocol
period.write(25u);
```

<a id="зібрати-й-запустити"></a>

## Build and run

From the root of the `telemetry` repository, with CMake, Ninja and a C++20 compiler installed:

```sh
cmake -S examples/device_integration -B /tmp/telemetry-device-example -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/telemetry-device-example
ctest --test-dir /tmp/telemetry-device-example --output-on-failure
```

On Windows you can explicitly choose the existing Qt MinGW. The paths given correspond to the
set with which this example was checked; on another machine give the tools installed there.
Run from the `telemetry` root:

```powershell
$env:PATH = 'C:/Qt/Tools/mingw1310_64/bin;' + $env:PATH
$exampleBuild = Join-Path $env:TEMP 'telemetry-device-example'
& C:/Qt/Tools/CMake_64/bin/cmake.exe -S examples/device_integration -B $exampleBuild -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM=C:/Qt/Tools/Ninja/ninja.exe -DCMAKE_CXX_COMPILER=C:/Qt/Tools/mingw1310_64/bin/g++.exe
& C:/Qt/Tools/CMake_64/bin/cmake.exe --build $exampleBuild
& C:/Qt/Tools/CMake_64/bin/ctest.exe --test-dir $exampleBuild --output-on-failure
```

Use an output directory outside the repository. A successful executable prints
`Device integration guide: N checks passed`; every check verifies the condition through
an explicit call, so Release/NDEBUG does not remove the checks. For a shared check of
all the documentation examples there is
[tests/docs/run.py](../../tests/docs/run.py):

```sh
python tests/docs/run.py --cxx g++ --build-dir /tmp/telemetry-doc-examples
```

There are exactly three compiled sources here: `lib/telemetry/abi/StructuredAbi.cpp`,
`lib/telemetry/model/Adapter.cpp`, `lib/resource/protocol/Protocol.cpp`.
Include directories: `lib`, `lib/boost_pfr/include`, `lib/magic_enum`.
CMake builds exactly the example application. Qt, sockets and a HAL are not needed for it.

<a id="що-додавати-у-свій-застосунок"></a>

## What to add to your application

`Device` keeps a `SamplingConfig` and a `DisplayConfig`. The `device` group
publishes the scalar `Period`, the enum `Mode`, the array `Gains` and the aggregate `Display`.
All four getters/setters are methods of the business class. `Configure` passes the two
blocks as one aggregate; `Device::configure()` checks both before changing the state.
`Reset` is a command without arguments. `Sample` is a service without arguments, and `Query`
has one aggregate request and returns an owning `Snapshot` or `InvalidArgument`.

Add your own arguments to the aggregate request, not to the wire header. Add a new field
to the group and to the corresponding public ID. Positions are part of the
addressing: reordering entries changes their IDs, so the client must be updated together
with the application. The ID of every endpoint is given by its path: `period.id` or
`ts::idOf<model, "device/Reset">()`; a `static_assert` checks that the facade's public
runtime IDs match them. In this example there is one group with position `0`.
Field/Command/Service have separate ID spaces, which the operation selects.

The consumer includes only `Api.hpp` and calls ordinary runtime functions:

```cpp
#include "Api.hpp"
std::uint32_t period = 0;
if (app::api::readPeriod(period)) {
    const auto status = app::api::writePeriod(20);
    // Check status == app::WriteStatus::Applied.
    (void)status;
}
```

In the `.cpp` the native facade uses handles (`period.read()`, `mode.write(value)`);
the encoded facade passes
byte payloads to `readFieldEncoded`, `writeFieldEncoded`,
`executeCommandEncoded`, `callServiceEncoded`. Checking the wire payload and the decision
of the business class give different results. For example, a bool byte `2` gives
`Dispatch::InvalidPayload` before the callback. An enum code `2` is decoded as the underlying
integer, after which `Device::writeMode()` returns `WriteStatus::InvalidValue`
with `Dispatch::Ok`. The reflection dictionary does not replace domain validation.

`Device`, the providers, paths, handles and the Model have static lifetime in `Api.cpp`.
An additional `init()` is not needed here. The facade is meant for **one** business owner;
several `StreamReceiver`s may serve different connections with the same owner
provided the calls are serialized.

<a id="завершений-запит-і-framing-застосунку"></a>

## A complete request and the application's framing

This example chose its own envelope. This is a decision of the application, not the wire protocol
of telemetry or resource. The input and output frame have the form:

```text
u16 little-endian bodyBytes | body[bodyBytes]
```

`bodyBytes` does not include the two-byte prefix and must be from `1` to `128`.
`StreamReceiver` accumulates the prefix and the body in arrays of fixed capacity.
`onCompletePacket()` receives only the whole body. A fragment does not yet call an endpoint.
One input chunk may contain part of a frame, one frame or several frames.

| Route | Request body | Reply body |
| --- | --- | --- |
| `1`, Direct | `u8 route, u8 operation, u32 LE id, canonical payload` | `u8 route, u8 dispatch, u8 endpointStatus, canonical output` |
| `2`, Resource | `u8 route, complete resource packet` | `u8 route, complete resource reply` |
| An envelope error | An unknown route or a too short direct header | `0, 1` - application InvalidPacket |

The direct operations: Read=`1`, Write=`2`, Command=`3`, Service=`4`. Read has no
payload. The Read/Write/Command/Service ID is taken from the corresponding public enum.
`endpointStatus` has a value only when dispatch is `Ok`: for Write it is
`WriteStatus`, for Command `CommandStatus`, for Service the service status; for Read
the byte is zero. An unknown direct operation gives dispatch `InvalidPayload`.
The result `PacketStatus::Replied` means a reply was formed, so the client itself
also checks the dispatch/endpoint/resource status inside the body.

For example, the frame for Read Period: `06 00 01 01 00 00 00 00`.
With Period=`10` the reply: `07 00 01 00 00 0A 00 00 00`.
The requests here are processed one after another, each has one reply; a correlation ID,
integrity control and a retry policy are not defined by this example. A repeated `Reset`
runs the command again. A repeated WRITE is delivered to the provider again.

A zero or too large length puts the receiver into a failed state. The following
bytes are not searched for as a new header. `reset()` discards the incomplete input and the failed
state at a known new boundary of the stream, and keeps `completedFrames()` and the business state.
For TCP such a boundary is a new connection; for UART the application sets the recovery
policy and the timeout itself. A reset in the middle of a stream without an established boundary may lose
synchronization. The capacity check of the reply happens before the side effect:
for example, a too small WRITE reply does not call the provider.

<a id="resource-provider-і-file-paths"></a>

## The resource provider and file paths

`resource::filesystem()` has three flat labels: `/device/version.bin`,
`/device/note.bin` and `/telemetry/identity.bin`. The slashes are part of the label; there is no tree, directory traversal or runtime
search by path here. LIST gives the paths in the order of the file indices. STAT reports the
size and the read/write flags. READ/WRITE address by index and cursor.

Version uses `BytesFile` for a constant read-only sequence.
`NoteFile` is a custom provider with the methods `size/read/write` that holds 16 bytes
of RAM and consumes up to two bytes per WRITE. After the reply `consumed=2, complete=0`
the client discards only those two bytes and sends the suffix with the returned `next` cursor.
`final=true` refers to the supplied input; completion becomes true when all of that
input has been consumed. This is a teaching RAM policy, without a flash commit or a transaction.

`onCompletePacket()` passes the resource body without the route byte directly to
`resource::protocol::process()`. The format of the inner LIST/STAT/READ/WRITE
is kept unchanged. Both routes use one application receiver,
but a resource packet contains no direct ID or direct operation header.

## Which device it is

`/telemetry/identity.bin` says which board this is. `main.cpp` runs on a computer and
makes a number up; your firmware passes its chip's own, once, before the first request:

```cpp
// An STM32's number, another one in every chip: the one place to change for another chip.
const std::array<std::uint32_t, 3> chip{HAL_GetUIDw0(), HAL_GetUIDw1(), HAL_GetUIDw2()};
app::api::identify(std::as_bytes(std::span(chip)));
```

What a client does with it, why it is never a constant, and what to do on a chip without
a number: [Which device it is](../../doc/user/GettingStarted.md#step-11-say-which-device-it-is).

<a id="замінити-host-feeder-на-uarttcp-callback"></a>

## Replacing the host feeder with a UART/TCP callback

Keep a separate `StreamReceiver` in the state of every input stream. In the receive
callback pass the span actually received to `feed()`; a packet boundary does not
coincide with a UART DMA block or one TCP read. Before a new connection or after an
established timeout/recovery boundary call `reset()`.

The reply sink receives a whole frame. Before the callback returns it must synchronously
copy the bytes into your own TX queue or transmit them completely. The receiver
uses this same response buffer for the next frame; you must not keep the span
for a later DMA send. Queue capacity/backpressure is handled by the application's
transport. If the queue did not accept an already executed command, its side effect is
not rolled back. Do not make a recursive `feed()` in this same receiver.

In firmware defer the facade call to an application task if the callbacks
arrive from an interrupt context. One task/lock must serialize all native and
encoded operations, resource access and diagnostics to the shared owner and Workspace.
The example adds no mutex and does not promise a coherent snapshot during a concurrent change of
state. If reading a response needs such a snapshot, create it under the same
synchronization in the business class before the encoded return.

<a id="що-перевіряє-executable"></a>

## What the executable checks

`main.cpp` checks all four forms of a Field in a shared table, native and
encoded access, canonical bytes, validation before/after the callback, applying
two configs with one Command, zero/one aggregate argument in Commands/Services,
repeating commands, LIST/STAT/READ/WRITE with partial consumption and a capacity refusal,
and that the device's ID is the number it was given.
The stream checks feed a split prefix, a split payload, two complete frames in one
chunk, a frame one byte at a time, invalid lengths, a reset after incomplete input and
verify the exact reply bytes and counters. The host result confirms these paths;
the hardware UART/TCP speed, scheduling and DMA lifetime are not
established by this run.

Explanations beside the example:
[Application integration](../../doc/user/ApplicationIntegration.md),
[Transport walkthrough](../../doc/user/TransportWalkthrough.md),
[Native API](../../doc/user/NativeApi.md),
[Transport and Resources](../../doc/user/TransportAndResources.md).
