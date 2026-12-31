# First integration: from your class to a working API

[User guide](README.md) · [Documentation index](../README.md) · [API cheatsheet](API-CHEATSHEET.md)

The [API Map](APIOverview.md) helps you choose Native, Encoded, Codec or Resource
before you go through the integration. If all you need is a DTO to bytes and
back, go straight to the [Codec](CodecAndWorkspace.md) and
[Codec.cpp](../../examples/user_guide/Codec.cpp).

This route is for a programmer who already has a C++ device class and wants to
connect telemetry to firmware or a desktop application. Go through it once from
top to bottom; then use the [cheat sheet](API-CHEATSHEET.md).

Complete programs to copy:

- [NativeOnly.cpp](../../examples/user_guide/NativeOnly.cpp): one local Field,
  Command and Service; no Model or Workspace, no transport or files.
- [OrdinaryClass.cpp](../../examples/user_guide/OrdinaryClass.cpp): a class that
  knows nothing of telemetry, bound as it is.
- [QuickStart.cpp](../../examples/user_guide/QuickStart.cpp): a first Field,
  Command and Service in one group, named handles and a member's path in one
  file.
- [group_tree](../../examples/group_tree/README.md): a device from branch files,
  nested groups, handles and the descriptor a host receives.
- [Device integration](../../examples/device_integration/README.md): the class,
  a simple facade, files and taking data in portions, in separate files; the
  model on the group tree.

## Navigation

- [Step 1. Choose how the application reaches its data](#step-1-choose-how-the-application-reaches-its-data)
- [Step 2. Add the sources and include paths](#step-2-add-the-sources-and-include-paths)
- [Step 3. First build the ready program on the host](#step-3-first-build-the-ready-program-on-the-host)
- [Step 4. Write the application methods](#step-4-write-the-application-methods)
- [Step 5. Put the endpoints in a group](#step-5-put-the-endpoints-in-a-group)
- [Step 6. Declare handles and check the result](#step-6-declare-handles-and-check-the-result)
- [Step 7. Split a large device into branches](#step-7-split-a-large-device-into-branches)
- [Step 8. Choose the access by what the code knows](#step-8-choose-the-access-by-what-the-code-knows)
- [Step 9. Put the application and the metadata in their own files](#step-9-put-the-application-and-the-metadata-in-their-own-files)
- [Step 10. Connect a transport or files](#step-10-connect-a-transport-or-files)
- [Step 11. Say which device it is](#step-11-say-which-device-it-is)
- [First integration checklist](#first-integration-checklist)
- [Runtime ID and local tables](#runtime-id-and-local-tables)

## Step 1. Choose how the application reaches its data

| Your case | What to include | First call |
| --- | --- | --- |
| Business logic in the same program | A Model from a group; named handles or paths | `config.read()`, `ts::read<model, "device/Config">()` |
| Your own UART or TCP protocol carries an ID and bytes | Model + `ModelView` adapter; buffers and a Workspace | `ts::readFieldEncoded(model.view(), id, output, workspace)` |
| Encode or decode a DTO without endpoints | `<telemetry/codec/Codec.hpp>`, an object and bytes | `telemetry::decode(bytes, existingObject)` |
| A client reads files, or you add a settings, log or calibration provider | `resource::FileSystem`; the generic file protocol when needed | `fs[0].read(cursor, output)` |
| A client must learn the telemetry's structure itself | `Model` + a Descriptor provider; live access through Encoded or RPC, or a separate Values provider | Get the Descriptor; then `client.endpoint("device/Config")` or READ `/telemetry/values.bin` |
| A client without the SDK, in any language | The device's TCP server; the descriptor gives IDs and sizes | [Reading a Field without the SDK](ReadingAFieldByHand.md) |

All of these can be used in one application. A Field stays bound to the same
getter and setter; how you reach it is chosen where you call it. An ordinary
C++ call needs no files and no transport.

A `Model` joins groups and describes their types. It does not own the device
object, does not store all live values and does not start a task of its own.

<a id="крок-2-підключіть-source-та-include-paths"></a>

## Step 2. Add the sources and include paths

C++20 is required. Qt, a HAL, an RTOS and a network library are not
dependencies of the core. With CMake and an installed package, first choose the
[Telemetry components](../Modules.md#cmake) you need: the targets add their own
include paths and dependencies. The hand-written source and include lists below
are for CubeIDE and other build projects that do not use those targets.
Keep the vendor folders' layout and their licences. For the whole telemetry API
add the include paths:

```text
<telemetry-root>/lib
<telemetry-root>/lib/boost_pfr/include
<telemetry-root>/lib/magic_enum
```

The public include is then:

```cpp
#include <telemetry/Telemetry.hpp>
```

To change a setting of the SDK, copy
[telemetry_config_template.hpp](../../lib/telemetry/telemetry_config_template.hpp) into your
project as `telemetry_config.hpp` and add its folder to the include paths too
([project settings](NativeApi.md#project-settings-telemetry_confighpp)). Without the file
every default applies.

The compiled parts of `core` (the ModelView adapter, the explicit ABI guard,
ReadMany) are not listed here by hand: the list is exhaustive only in the
generated file `share/telemetry/manual-integration/manual-integration.md` (the
`sources` field of the `core` component; CMake builds it from the same calls
that build the component itself, see [Manual integration](../ManualIntegration.md)
and the component table in [Modules](../Modules.md#components)).

A device that serves a host through `tcp::DeviceServer` (TCP, or COBS on a
UART) includes one header, `<telemetry/Device.hpp>`. Without CMake, for example
in an STM32CubeIDE project, add one file instead of a list of sources:

```text
lib/telemetry/DeviceSources.cpp
```

It compiles every source needed; the project also needs the three include
directories above and the C++ conversion described in
[the CubeIDE steps](../ManualIntegration.md#2-add-it-to-stm32cubeide). With
`-ffunction-sections -fdata-sections -Wl,--gc-sections` only what the device
uses reaches the firmware. A CMake
project takes the component `device` instead and links `Telemetry::device`.

`Adapter.cpp` implements the four compiled encoded operations. Native calls
through handles and paths stay a template API. `StructuredAbi.cpp` is needed for
the ABI boundary when it is used. Do not add the same sources twice, through
your own list and the generated list at once.

Local Native and direct catalog index calls do not need these `.cpp` files by
themselves. [NativeOnly.cpp](../../examples/user_guide/NativeOnly.cpp) links
without compiled sources. An explicit `requireStructuredAbi()` is a separate
dependency on `StructuredAbi.cpp`; the `core` component already includes it.
Header-only calls still have compile-time type and reflection dependencies;
this is not a promise about Flash size.

More modules are added when needed:

| Module | Include / compiled source |
| --- | --- |
| Standalone DTO codec | `<telemetry/codec/Codec.hpp>`, header-only |
| Generic filesystem and ready bytes | `<resource/Resource.hpp>`, header-only core |
| LIST/STAT/READ/WRITE/SAVE packets | `<resource/protocol/Protocol.hpp>`, `lib/resource/protocol/Protocol.cpp` |
| Telemetry Descriptor and Values files | Headers in `integration/telemetry/v3`, `lib/integration/telemetry/v3/detail/Values.cpp` |
| Optional RPC mailbox | `<integration/telemetry/v3/RpcMailbox.hpp>`, `lib/integration/telemetry/v3/RpcMailbox.cpp`, with the telemetry sources |
| Optional Bind/Exchange example | `examples/structured_protocol/Bind.cpp` and `Exchange.cpp`, with the telemetry sources |

For a project without CMake, CMake generates the list of sources, include
directories and definitions for the chosen components (the components `core`,
`resource_adapter`, `rpc_server` and so on); the step-by-step instruction for
STM32CubeIDE is [Adding the SDK to a project without CMake](../ManualIntegration.md)
(it starts with the step a Cube-generated C project needs before it builds any `.cpp`, and ends with
the sizes measured on a NUCLEO-H7S3L8 project).
A Descriptor/Values-only build (`resource_adapter`) does not compile the RPC
source. Native telemetry without files needs only the `core` component.
There is a
[ready CMake example](../../examples/device_integration/CMakeLists.txt); it is
the example's build, not a requirement to move your firmware to CMake.

## Step 3. First build the ready program on the host

Run the commands from the root of `telemetry`, where the main `README.md` is:

```sh
python tests/docs/run.py --cxx g++ --build-dir /tmp/telemetry-doc-examples
```

On Windows pass the installed compiler:

```powershell
python tests/docs/run.py `
  --cxx 'C:/Qt/Tools/mingw1310_64/bin/g++.exe' `
  --build-dir 'C:/Temp/telemetry-doc-examples'
```

The compiler path above is an example Qt MinGW kit; replace it with yours. The
runner builds and runs complete programs with asserts and prints the end of
each. The output directory may be outside the checkout. An `.exe` being there
does not by itself mean a successful run: the command must end without an
error, and the checks must pass.

To build only QuickStart by hand on Linux:

```sh
g++ -std=c++20 -O2 -UNDEBUG \
  -Ilib -Ilib/boost_pfr/include -Ilib/magic_enum \
  examples/user_guide/QuickStart.cpp \
  lib/telemetry/abi/StructuredAbi.cpp \
  lib/telemetry/model/Adapter.cpp \
  -o /tmp/telemetry-quickstart
/tmp/telemetry-quickstart
```

A successful QuickStart prints nothing. It checks a write, a read, a Service
and a Command with assertions. After that, change the application class and
keep the build settings and library paths as they are.

## Step 4. Write the application methods

[QuickStart](../../examples/user_guide/QuickStart.cpp) already has `Device`,
`Config`, `Snapshot` and `device`. They are ordinary application code:

```cpp
Config read() const noexcept;
telemetry::WriteResult write(const Config& next) noexcept;
telemetry::CommandResult reset() noexcept;
Snapshot sample() const noexcept;
```

These declare methods inside `Device`, not separate global functions. A getter
reads state, a setter applies a new state, a Command performs an action, a
Service returns a reply. In a setter, check the application's rules before
changing state; return `InvalidValue` when the new value is not acceptable.

| To declare | Callback signature | What the native telemetry API returns |
| --- | --- | --- |
| A read-only Field | `T getter() noexcept` | `std::optional<T>` |
| A read/write Field | Getter + `WriteResult setter(T)` or `setter(const T&)`, or `void setter(T)` for always Applied | Optional value / `WriteResult` |
| A large Field without a result copy | `const T& getter() noexcept` | `BorrowedValue<T>` |
| A Command without a request | `CommandResult action() noexcept`, or `void action() noexcept` for always Executed | `CommandResult` |
| A Command with a request | `CommandResult action(const Request&) noexcept` | `CommandResult` |
| A Service | `Response query(const Request&) noexcept` | `ServiceResult<Response>` |
| A Service that may refuse | `ServiceResult<Response> query(...) noexcept` | The same owning result |
| A Service with an existing response object | `const Response& query(...) noexcept` | `BorrowedServiceResult<Response>` |

`noexcept` is asked for where exceptions are on, on the shortened signatures too
([`noexcept` and exceptions](NativeApi.md#noexcept-and-exceptions)). The Request
of a Command or a Service is one aggregate struct or none; a Service's Response
is an aggregate struct or void. A Field takes bool, numbers, enums,
`std::array` and supported aggregates. To pass a Command several arguments, put
them in its `Request` rather than writing a variadic callback.

The function's signature gives the types. The declaration adds the names. A
range, a unit and a default are options after the binding,
`ts::field("Gain", gain).range(0, 10).unit("V/V")` ([Value limits](ValueLimits.md));
`.step()` adds an editor step. These are advisory metadata for clients: nothing
on the device checks a value against them. A setter, or `.check()` on a Field
bound to a variable, refuses a value; with a `range()` alone a variable stores a
value outside the range, a setter that returns nothing is called with it, and the
answer is `Applied`. To show a range and keep it, write `ts::setting<0, 10>("Gain", gain)`
or `ts::setting<0, 10, &Amplifier::gain, &Amplifier::setGain>("Gain", amplifier)` instead.
Persistence is not
a parameter of this API. The detailed
[types and binding forms](NativeApi.md) can wait until after the first working
example.

<a id="крок-5-оголосіть-local-tables"></a>

## Step 5. Put the endpoints in a group

This fragment uses `device` and the methods from QuickStart:

```cpp
namespace ts = telemetry;

inline constexpr auto branch = ts::group("device",
    ts::field<&Device::read, &Device::write>("Config", device),
    ts::command<&Device::reset>("Reset", device),
    ts::service<&Device::sample>("Sample", device));
inline constexpr ts::Model model{branch};
```

Do not write this fragment a second time over the same declarations in
QuickStart. It shows the part of the complete program to replace with your own
methods.

A group keeps Fields, Commands and Services together, as a folder keeps files. A
name is unique among everything its group holds and has no `/ . [ ] \`, so
every endpoint has one path: `device/Config`, `device/Reset`. No tables,
positions or IDs are written: the Model unfolds the groups at compile time. A
name that breaks the rules is a build error in the `ts::group` that holds it.

The `device` object must outlive the Model and the calls. A Model is not copied
or moved. `inline constexpr` suits a header; one named `constexpr` in a `.cpp`
suits a hidden implementation.

<a id="крок-6-викличте-native-api-й-перевірте-результат"></a>

## Step 6. Declare handles and check the result

```cpp
inline constexpr auto config = ts::endpoint<model, "device/Config">;
inline constexpr auto reset = ts::endpoint<model, "device/Reset">;
inline constexpr auto sample = ts::endpoint<model, "device/Sample">;

const auto changed = config.write(Config{240.0f, true});
if (changed == ts::WriteResult::Applied) {
    const auto value = config.read();
    if (value) {
        const float voltage = value->voltage;
        // Use voltage in the application logic.
        (void)voltage;
    }
}

const auto reply = sample.call();
if (reply) {
    const Snapshot& snapshot = reply.value();
    (void)snapshot;
}

const auto resetStatus = reset.call();
const auto voltage = ts::read<model, "device/Config.voltage">(); // a member, no handle
```

A handle resolves its path once, where it is declared: a path that names
nothing is a build error on that line. A handle is an empty object; a call
compiles to the same code as typed access by position, and the path's text does
not reach the image. `ts::read`, `ts::write` and `ts::call` with a path give
one-off access without a handle. A member of a Field is read only: the getter
runs for the whole Field, and writing a member would be a hidden
read-modify-write.

`read()` returns no fake zero for an unavailable getter. Check the optional or
the borrowed view. Check a `ServiceResult` with `if (reply)` (or `hasValue()`)
and `status()`; its interface is not `std::optional`'s. `Executed`, `Applied`
and `ServiceStatus::Ok` are the different success statuses of their families.

If these operations run in your application task, you can stop here. There is
no need to encode a native call into wire bytes; synchronizing access between
tasks stays the application's responsibility.

<a id="крок-7-додайте-каталоги-якщо-потрібні-global-ids"></a>

## Step 7. Split a large device into branches

Each subsystem gets its branch file: one `ts::group(...)` expression, in which
groups nest. One composition file mounts the branches and declares handles:

```cpp
// adc/AdcTelemetry.hpp
inline constexpr auto branch = ts::group("adc",
    ts::group("channel1", ts::field<&gain<0>, &setGain<0>>("Gain")),
    ts::field<&config, &setConfig>("Config"));

// Telemetry.hpp
inline constexpr ts::Model model{adc::tlm::branch, metrology::tlm::branch};
inline constexpr auto gain1 = ts::endpoint<model, "adc/channel1/Gain">;
```

The complete program is [group_tree](../../examples/group_tree/README.md).

A client addresses an endpoint by the same path. On the wire an endpoint has a
PackedId: the group's position in the tree (pre-order) and the endpoint's
position among the endpoints of its family in that group. Device code takes the
ID from the path rather than writing it: `ts::idOf<model, "adc/channel1/Gain">()`
or `gain1.id` (here `1:0`, `0x00010000`). Commands and Services have separate
ID spaces: the same packed integer may name a Field, a Command and a Service.

Adding or reordering groups and endpoints changes the IDs after them. Clients
compare the descriptor's fingerprint before operations and find an endpoint by
its path; a [client without the SDK](ReadingAFieldByHand.md) keeps an ID with
the fingerprint. File indexes are one more independent space, not telemetry IDs.

## Step 8. Choose the access by what the code knows

| Known at this point in the code | Example | For |
| --- | --- | --- |
| A compile-time path, an endpoint used often | `config.read()`, `config.write(next)`, `reset.call()` | Internal firmware logic through a named handle |
| A compile-time path, one-off access | `ts::read<model, "device/Config">()`, `ts::call<model, "device/Reset">()` | The same call without declaring a handle |
| A member or an element of a Field | `ts::read<model, "device/Config.voltage">()` | One value from a struct or an array |
| The ID of a known endpoint | `ts::idOf<model, "device/Config">()`, `config.id` | Your own protocol, a log or a client without the SDK |
| A runtime ID and a wire payload | `writeFieldEncoded(model.view(), runtimeId, bytes, workspace)` | A transport callback once a frame is assembled |

A runtime ID comes from a packet, so the encoded API handles it:
`readFieldEncoded`, `writeFieldEncoded`, `executeCommandEncoded` and
`callServiceEncoded` over `model.view()`. They check the ID, the payload's exact
length and the scratch before running the callback.
[Encoded access](Model.md#encoded-api-catalog-index-або-modelview) describes
the results; [WireV3](../WireV3.md#request-and-reply-frames-teq1-v1) the frames
that carry these operations.

Runtime selection without wire encoding (`readAs`, `writeAs`, `visit`,
`call`/`callRaw` by runtime ID) goes through `model.fields()`,
`model.commands()` and `model.services()`; see
[Runtime ID and local tables](#runtime-id-and-local-tables).

## Step 9. Put the application and the metadata in their own files

A practical split for a small device:

```text
Device.hpp / Device.cpp   - state and methods, the application's checks
Api.hpp / Api.cpp         - the stable Model (groups) and a public facade
main.cpp                  - a host demonstration; in firmware, your tasks
```

A header facade can expose a `ModelView`, a `FileSystemView` or plain
application functions. Tables and long template types stay in the `.cpp`. If
another module calls handles or `ts::read<model, path>()`, it needs the
declaration of the constexpr Model; hiding it behind a `ModelView` leaves the
runtime API. That is a choice of module boundary, not a loss of access to the
same endpoints.

The complete [multi-file example](../../examples/device_integration/README.md)
shows this split and checks the calls from `main.cpp`.

## Step 10. Connect a transport or files

For TCP there is a ready server the SDK's hosts open (the Qt
`ConnectionSession`, the CLI, a client): one `tcp::DeviceServer` object from
the component `device_server` (or the set `device`) assembles the descriptor,
`session.bin`, ReadMany, Batch, your files and, if you like, pushes
(`subscribe.bin`). You only hand it the socket's bytes and send what it
returns; `accept()` on each new connection. Over a UART with COBS it takes
whole frames instead. See
[lib/integration/tcp/README.md](../../lib/integration/tcp/README.md#the-ready-way-deviceserver).

Your own protocol for UART or TCP and optional files are taken apart in the
[transport walkthrough](TransportWalkthrough.md). It follows the path from a
received chunk to a complete frame, the processor and the reply, and explains
how a client finds a file's index and reads it in portions.

For several tasks and real device state, read
[application integration](ApplicationIntegration.md): locks, snapshots, slots,
the application's validation and which calls may run in an interrupt. The
library creates no task or mutex for you and does not make reading many
different getters atomic.

## Step 11. Say which device it is

A program that connects keeps things that belong to one device: copies of its
files, recordings, a value a person typed and has not sent yet. Three things say
something of a device, and none of them stands for another:

| | It says |
| --- | --- |
| The descriptor's fingerprint | Whether the data and the firmware fit. Every board with this firmware has the same one |
| The ID, in the file `/telemetry/identity.bin` | Which board it is |
| The port or the address | Where it is connected. Another board may stand there tomorrow |

After a break, what was typed comes back only to the device with the same ID. A
device without an ID gets it offered, and a person puts it back or not. **One ID
in every board is worse than none:** to the program they are all one device, and
what was typed for one stands in the next. So the ID is never a constant in the
firmware; it is the chip's own number:

```cpp
#include <integration/telemetry/v3/IdentityFile.hpp>
namespace tcp = telemetry::integration::tcp;
namespace id = telemetry::protocol::identity;

resource::telemetry::v3::IdentityFile identity;
tcp::DeviceServer<model, {.files = 1}> server{resource::file(id::path, identity)};

// Once, at the start. An STM32's number: 96 bits, another one in every chip.
const std::array<std::uint32_t, 3> chip{HAL_GetUIDw0(), HAL_GetUIDw1(), HAL_GetUIDw2()};
std::array<char, id::maxText> text{};
identity.set(id::hexId(std::as_bytes(std::span(chip)), text), "Lamp", "LAMP-1", "1.0");
```

- **Another chip:** only the line with `chip` changes. `hexId()` takes any bytes,
  32 at most.
- **A chip without a number of its own** gets one at production: a serial number
  written into flash that a firmware update leaves alone, another one in every
  board. It is the ID as it stands, `identity.set(serial, ...)`: letters, digits,
  `.`, `_` and `-`, 64 at most, the first a letter or a digit. For a board whose
  place is still erased `set()` returns false and the board has no ID, which is
  better than one it shares.
- **The caches:** ST's HAL for the STM32H7RS asks that this number is not read
  through the data cache. Read it before the caches are switched on, as the
  [NUCLEO example](../../examples/nucleo_h7s3l8/main.cpp) does.
- **The other three texts** are the name, the model and the firmware version, for
  people. They may be the same in many boards, and the name may
  [change](../../lib/integration/telemetry/v3/IdentityFile.hpp).

On a Cortex-M7 this takes about 1.2 KB of flash and 0.6 KB of RAM. The
[server loop](../../examples/device_server_loop/README.md), the
[device integration](../../examples/device_integration/README.md) and the
[NUCLEO](../../examples/nucleo_h7s3l8/my_device/README.md) examples do it.

## First integration checklist

1. The ready QuickStart builds with your compiler and runs without an error.
2. The device class and every DTO it needs are ordinary C++ types; callbacks
   are `noexcept` where exceptions are on.
3. A Field's getter and setter work with one canonical `T`.
4. Objects, names, the Model and the Workspace's backing storage live long
   enough; the real caller checks results.
5. Native reads, writes and the Commands and Services needed work before a
   transport layer is added.
6. The transport hands over a whole packet, has bounded buffers and does not
   take one TCP or UART chunk for a whole packet.
7. A device that serves files has an ID of its own, and two boards show two.
8. After running on your MCU, your firmware's application callbacks, tasks,
   stack and transport have been checked. The host examples do not run a HAL.

Answers to common errors: [questions and diagnostics](Troubleshooting.md).

## Runtime ID and local tables

**Local tables.** Without a Model, each element of a local table gets a
position by its declaration order; this is native access beside the table:

```cpp
inline constexpr ts::FieldTable localFields{
    ts::field<&Device::read, &Device::write>("Config", device)};

enum class LocalField : unsigned { Config = 0 };
auto value = localFields.read<LocalField::Config>();
const auto changed = localFields.write<0>(Config{240.0f, true});
```

Tables keep stable addresses: do not move them into a container that moves its
elements.

**Runtime ID.** An ID comes from a packet or from a handle (`config.id`); the
model's catalogs choose the endpoint and check the ID before the call:

| Known at this point in the code | Example | For |
| --- | --- | --- |
| A runtime ID and the exact C++ type | `model.fields().readAs<Config>(runtimeId)` | Runtime selection without wire encoding |
| A runtime ID and a numeric source value | `model.fields().writeAs(runtimeId, number)` | A checked numeric conversion to the Field's type |
| A runtime ID and the definition | `model.fields().visit(runtimeId, visitor)` | A conditional typed branch with `if constexpr` |

For Config, `writeAs` takes an exact `Config`, not a single number. The numeric
row of the table is about a numeric Field. `readAs<T>` returns an owning copy
even for a borrowed getter. For a large payload use a handle or the encoded
path when a copy is not needed.

When the runtime ID and the exact native Request and Response are known, call a
Command with `model.commands().call(id, request)` and a Service with
`model.services().call<Reply>(id, request)`. Without a Request the `request`
argument is left out. The [flat runtime API](FlatNative.md) describes the
statuses, the signature check and the borrowed result. `visit` stays for
generic traversal, and the encoded API for wire payloads. There is no public
`makeId` and no compile-time access by ID: compile-time access is a path and a
handle ([gone](APIOverview.md#прибрано)).
