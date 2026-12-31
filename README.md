# Telemetry SDK

For host JS/TS, start with [Connection Session](doc/client/ConnectionSession.md):
`connectStatic({sdk, transport})` or `connectDynamic({transport})` manage
the connection and the active FIFO.

Pick an entry point for your task:

| You need | Where to start |
| --- | --- |
| Describe your device and call a Field / Command / Service locally | [First integration](doc/user/GettingStarted.md), [NativeOnly.cpp](examples/user_guide/NativeOnly.cpp) |
| Remote calls with known types and a Codec; the Generated SDK is optional | [Async DeviceClient](doc/client/AsyncClient.md); a generated client over TCP to a `DeviceServer`: [example](examples/static_client_tcp/README.md) |
| A remote client for structures not known in advance | [RuntimeSchema](doc/client/RuntimeSchema.md) → [DynamicClient](doc/client/DynamicClientUsage.md) |
| Run a ready-made universal GUI | [Qt/QML Inspector: Demo, TCP or UART](https://github.com/shpegun60/telemetry-ux/blob/main/examples/inspector/README.md) |
| Edit a Field and read back the applied value | [FieldWrite Workbench: Writable demo and TCP](https://github.com/shpegun60/telemetry-ux/blob/main/examples/inspector/README.md#read-edit-write-and-refresh) |
| Execute a Command through the universal argument form | [Command Workbench: arguments and Execute](https://github.com/shpegun60/telemetry-ux/blob/main/examples/inspector/README.md#command-arguments-and-execute) |
| Call a Service and view the response without a Generated SDK | [Service Workbench: Request and Response](https://github.com/shpegun60/telemetry-ux/blob/main/examples/inspector/README.md#service-requests-and-responses) |
| Run several Read / Write / Command / Service operations in one Encoded request | [Mixed Batch: contract and retries](doc/client/MixedBatchEncoded.md), [ready host example](examples/batch/README.md) |
| Compare reading single fields, an aggregate Field and a ValuesFile | [Measured results](doc/client/ReadManyEvidence.md) |
| Put your own Fields on a NUCLEO-H7S3L8 | [One file to edit, one to double-click](examples/nucleo_h7s3l8/my_device/README.md) |
| Connect a NUCLEO-H7S3L8 over UART/DMA | [Board firmware](examples/nucleo_h7s3l8/README.md), [serial build of the Inspector](https://github.com/shpegun60/telemetry-ux/blob/main/examples/inspector/README.md#nucleo-h7s3l8-through-st-link-serial) |
| Make a C++, TypeScript or JavaScript client for one device, without a command line (Windows) | Double-click `CreateClientCode.bat`: [Create client code](doc/codegen/CreateClientCode.md) |
| Add individual modules to CMake or to a project without CMake (STM32CubeIDE) | [Modules, dependencies and build targets](doc/Modules.md) |

[All examples and their build entry points](examples/README.md).
The `CMakeLists.txt` in the root builds the library. Application windows are
kept apart from the SDK. For the Universal Inspector, open
`telemetry-ux/examples/inspector/CMakeLists.txt`.

[![CI](https://github.com/shpegun60/telemetry-sdk/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/shpegun60/telemetry-sdk/actions/workflows/ci.yml)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-blue)](lib/telemetry/README.md)
[![Reflection](https://img.shields.io/badge/reflection-Boost.PFR-blueviolet)](doc/Architecture.md)
[![Boost.PFR](https://img.shields.io/badge/Boost.PFR-1.92.0-orange)](lib/boost_pfr/VERSION.md)
[![MIT](https://img.shields.io/badge/license-MIT-green)](LICENSE)
[![Version](https://img.shields.io/badge/version-1.5.0-blue)](doc/ReleaseNotes.md#150-a-serial-port-that-holds-nobody-up-and-a-board-that-says-which-one-it-is)

Version **1.5.0**: the API is frozen since 1.0.0 (source-level compatibility); the list is in [api/](api/README.md), the policy in [ReleaseNotes](doc/ReleaseNotes.md#100-the-api-frozen).

**Native C++20 telemetry for microcontrollers:** bind an ordinary getter,
setter or class method; the types, the wire codec and the shared registry are
built automatically. Field, Command and Service share one declaration model:
**name + binding**. The native API needs no code generator, no virtual base
class and no dynamic memory allocation in the library core. Qt is used only in
host examples and in optional Qt transports; graphical clients live in
Telemetry UX.

**One shape everywhere: a group tree, paths and handles.** A device is described
with groups: `ts::group("adc", ts::group("channel1", ...), ts::field<...>("Config"), ...)`,
and `Model{adc::tlm::branch, metrology::tlm::branch}` mounts the branches. An
endpoint is addressed by the path `adc/channel1/Gain` (a member is
`adc/Config.rateHz`) in the same way on the device
(`telemetry::read<model, "adc/Config">()`,
`telemetry::endpoint<model, "adc/channel1/Gain">`), in the Static C++ client
(`device.read<"adc/Config">(cb)`, `device.adc.Config`), in TS/JS
(`await device.read('adc/Config')`) and in the Dynamic client
(`client.endpoint("adc/Config")`). [One operation in four places](doc/user/APIOverview.md#one-operation-in-four-places)
· [An example from branch files](examples/group_tree/README.md)
· [A client without the SDK: one Field byte by byte](doc/user/ReadingAFieldByHand.md).
This is the only way: flat catalogs, the public `makeId` and generated symbols
by family have been removed ([migration guide](doc/StructuredTelemetryV3MigrationGuide.md#one-way-the-group-tree-paths-and-handles)).

An optional [host-side C++/TS/JS SDK generator](doc/codegen/CodeGenerator.md) reads
Descriptor v3.1 (it rejects v3.0) and produces ready types, endpoint handles by
path, endpoint contracts and standalone codecs.
They work with your own transport, the Encoded API or the existing RpcClient;
the original STM32 structures and wire contracts stay valid.
The graphical clients (QML and web) work through the Dynamic client and
generate nothing: the generator's QML target was removed together with the
Static GUI (client ROADMAP B5).

**[API Map: Native / Encoded / Codec / Resource](doc/user/APIOverview.md)** ·
[User guide](doc/user/README.md) ·
[First integration](doc/user/GettingStarted.md) ·
[Native API](doc/user/NativeApi.md) ·
[Transport and files](doc/user/TransportAndResources.md) ·
[Examples](examples/user_guide/README.md) ·
[Checks](tests/README.md)

To recall the calls quickly: [API cheat sheet](doc/user/API-CHEATSHEET.md).
Runtime native `callRaw`, Field borrowing, detailed read statuses and a flat
traversal with IDs: [practical guide](doc/user/Ergonomics.md).
For a Command/Service with a single result: [flat runtime API](doc/user/FlatNative.md)
and the [full program](examples/user_guide/FlatNative.cpp).

**Keywords:** C++20 · compile-time reflection · Boost.PFR · magic_enum ·
STM32 · embedded · native C++ · Field / Command / Service · zero heap ·
canonical little-endian · UART / TCP · COBS.

Boost.PFR is pinned to **boost-1.92.0**. As of 2026-10-04 this matches the
[latest stable Boost release](https://www.boost.org/releases/latest/);
the full Boost is not needed. [Origin and SHA-256](lib/boost_pfr/VERSION.md).

<a id="навігація"></a>

## Navigation

- [How to organise your protocol](#how-to-organise-your-protocol)
- [How to go through the first integration](#how-to-go-through-the-first-integration)
- [API reference](#api-reference)
- [Start with a ready program](#start-with-a-ready-program)
- [Which API to choose](#which-api-to-choose)
- [Types and bindings](#types-and-bindings)
- [Files or direct access: both options](#files-or-direct-access-both-options)
- [Settings of your project](#settings-of-your-project)
- [Memory and build integration](#memory-and-build-integration)
- [Checks and measurements](#checks-and-measurements)
- [Structure and licence](#structure-and-licence)

<a id="як-організувати-свій-протокол"></a>

## How to organise your protocol

**[A ready example of your own UART/TCP protocol](examples/device_integration/README.md)**
shows the whole path: chunks → complete frame → operation → reply. In
[Api.cpp](examples/device_integration/Api.cpp) there is the handler and the
stream assembler, in [Api.hpp](examples/device_integration/Api.hpp) the
operation codes and the runtime facade.
One route reads/writes Fields and calls Commands/Services **without files**;
the other passes the file LIST/STAT/READ/WRITE/SAVE packets to
`resource::protocol::process()`.
The example can be built and run on the host without Qt or a device.

The [transport walkthrough](doc/user/TransportWalkthrough.md) explains the
operation tables, the meaning of the statuses, the packet formats and
byte-level examples. You can replace this example's framing with your own; the
telemetry core does not depend on it.

For the existing sibling COBS there are a separate
[integration guide](doc/user/COBSIntegration.md) and a
[complete host project](examples/cobs_integration/README.md). It passes
resource packets through a real `cobs::Endpoint` and demonstrates pending TX
ownership, backpressure and recovery; the host transport in it is a fake.

<a id="як-пройти-першу-інтеграцію"></a>

## How to go through the first integration

1. [Build the first program](doc/user/GettingStarted.md): dependencies, include
   paths, compiled sources, your own class, a Model group and the first calls
   through handles and paths.
2. [Connect it to your application](doc/user/ApplicationIntegration.md):
   business validation, status, all binding forms, slots, snapshots and tasks.
3. [Pass data through a transport](doc/user/TransportWalkthrough.md): UART/TCP
   chunks → complete frame → telemetry or files → reply, in a ready example.
4. [Build the multi-file device example](examples/device_integration/README.md):
   `Device.cpp`, the hidden catalogs in `Api.cpp`, a bounded receiver and a host feeder.
5. If something does not work, see [questions and diagnostics](doc/user/Troubleshooting.md).

These sections are meant to be read in order. [Native API](doc/user/NativeApi.md) and
[Transport and resources](doc/user/TransportAndResources.md) remain references
for exact signatures and contracts, to consult for a specific question.

<a id="довідник-за-api"></a>

## API reference

| You need | A separate page |
| --- | --- |
| A model from branch files, paths such as `adc/channel1/Gain`, named handles and type names | [Group tree](doc/user/Model.md#group-tree-a-model-from-branch-files) · [example](examples/group_tree/README.md) |
| One operation on the device, in Static C++, TS/JS and the Dynamic client | [API Map table](doc/user/APIOverview.md#one-operation-in-four-places) |
| Choose a scenario, a public header and a ready program | [API Map](doc/user/APIOverview.md) |
| Getter/setter, exact/As access and an owning/borrowed Field result | [Fields](doc/user/Fields.md) |
| An application action, Request, statuses and repeated execution | [Commands](doc/user/Commands.md) |
| Request/Response, status and an owning/borrowed Service result | [Services](doc/user/Services.md) |
| Local tables, named groups, PackedId, traversal and indexes | [Tables and catalogs](doc/TablesAndCatalogs.md) |
| The shared TypeRegistry, ModelView and the encoded adapter | [Model](doc/user/Model.md) |
| A large project: compiler memory/time, type diversity and module boundaries | [Scalability measurements](doc/Scalability.md) |
| Canonical bytes, three decode forms, Workspace/Lease, local budget and overlap | [Codec and Workspace](doc/user/CodecAndWorkspace.md) · [Runnable example](examples/user_guide/Codec.cpp) |
| Providers, FileSystem/FileView, cursor and partial READ/WRITE | [Resource files](doc/user/Resources.md) |
| Immutable descriptor, live Values, fingerprint and buffers | [Descriptor and Values](doc/user/DescriptorAndValues.md) |
| Exact binary headers/records/default ceilings, PackedId, value encoding, TEQ1 request/reply frames | [Wire v3.1](doc/WireV3.md) · [A client without the SDK](doc/user/ReadingAFieldByHand.md) |
| A complete LIST/STAT/READ/WRITE/SAVE packet processor | [Resource protocol](lib/resource/protocol/README.md) |
| A typed remote Field/Command/Service without a hand-written TRPC header | [RpcClient](doc/RpcClientV1.md) · [Example](examples/rpc_client/README.md) |
| Several independent clients of one Model | [RpcSessionPool](doc/RpcSessionsV1.md) · [Example](examples/rpc_multi_session/README.md) |
| A real COBS Endpoint with telemetry resource packets | [COBS integration](doc/user/COBSIntegration.md) |

Each API page has the signatures, the meaning of the results, lifetimes and
links to complete examples. The [documentation index](doc/README.md)
also leads to module references, tests and measured evidence.

<a id="почати-з-готової-програми"></a>

## Start with a ready program

[NativeOnly.cpp](examples/user_guide/NativeOnly.cpp) is the first local Field,
Command and Service without creating a Model, a Workspace or files. It checks
native calls, checked Field conversions and the exact Command/Service signatures.
For a standalone DTO ↔ bytes there is [Codec.cpp](examples/user_guide/Codec.cpp).

An ordinary class is bound as it is, with the binding beside it
([OrdinaryClass.cpp](examples/user_guide/OrdinaryClass.cpp)):

<!-- ordinaryclass:begin -->
```cpp
/*
 * An ordinary class, bound as it is.
 *
 * Motor knows nothing of telemetry: no base class, no result type, no noexcept.
 * One group beside it names what a client may reach.
 *
 * Built with exceptions, as on a PC, it needs one line in the project's
 * telemetry_config.hpp: #define TELEMETRY_REQUIRE_NOEXCEPT 0. Firmware is built
 * without exceptions and needs nothing.
 *
 * Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 */

#include <telemetry/Telemetry.hpp>
#include <algorithm>
#include <cassert>

class Motor {
public:
	float speed() const
	{
		return speed_;
	}

	void setSpeed(float next)
	{
		speed_ = std::clamp(next, 0.0f, 3000.0f);
	}

	void stop()
	{
		speed_ = 0.0f;
	}

private:
	float speed_ = 0.0f;
};

inline Motor motor;

namespace ts = telemetry;
inline constexpr ts::Model model{
    ts::group("motor", ts::field<&Motor::speed, &Motor::setSpeed>("Speed", motor),
              ts::command<&Motor::stop>("Stop", motor))};
inline constexpr auto speed = ts::endpoint<model, "motor/Speed">;
inline constexpr auto stop = ts::endpoint<model, "motor/Stop">;

int main()
{
	// setSpeed() returns nothing, so a write is Applied; a read shows what it kept.
	assert(speed.write(5000.0f) == ts::WriteResult::Applied);
	assert(speed.read() == 3000.0f);
	assert(stop.call() == ts::CommandResult::Executed);
	assert(motor.speed() == 0.0f);
}
```
<!-- ordinaryclass:end -->

Firmware, built without exceptions, takes this as it is. A build with exceptions, as
on a PC, asks for `noexcept` on every bound function. One line in your project's
`telemetry_config.hpp` takes the class unchanged; an exception that leaves it then
ends the program:

<!-- ordinaryclass-config:begin -->
```cpp
// telemetry_config.hpp, in a folder on the include path
#pragma once
#define TELEMETRY_REQUIRE_NOEXCEPT 0
```
<!-- ordinaryclass-config:end -->

The other five switches live in the same file: [Settings of your project](#settings-of-your-project).

A setter that returns nothing cannot refuse: a client is told `Applied`, and
reads what the class kept. `ts::setting<0, 3000, &Motor::speed, &Motor::setSpeed>("Speed", motor)`
in place of `ts::field` refuses a number outside the range, and NaN, before the setter
is called; the class stays as it is. To refuse for any other reason a setter returns a
`WriteResult`, as in the next program.

[QuickStart.cpp](examples/user_guide/QuickStart.cpp) is a complete program
without Qt and without a device. It puts a Field, a Command and a Service in one
group, builds a Model and reaches them through named handles and a member path.
The voltage limit below is the business logic of `Device`, not library
metadata. A model made of several branch files is shown by
[group_tree](examples/group_tree/README.md).

<!-- quickstart:begin -->
```cpp
/*
 * Small native Fields, Commands and Services application.
 *
 * Start with ordinary owner methods, put them in one group and reach them by
 * path through named handles. The static owner and Model satisfy borrowing
 * lifetimes; semantic validation stays in Device rather than the structural Model.
 *
 * Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 */

#include <telemetry/Telemetry.hpp>
#include <cassert>
#include <cmath>
#include <limits>

namespace ts = telemetry;

struct Config {
	float voltage;
	bool enabled;
};

struct Snapshot {
	float voltage;
	bool enabled;
};

// Public methods:
// - read(): Copy current configuration.
// - write(): Apply validated configuration.
// - reset(): Restore example defaults.
// - sample(): Copy measurement snapshot.
struct Device {
	Config state{230.0f, true};

	Config read() const noexcept
	{
		return state;
	}

	ts::WriteResult write(const Config& next) noexcept
	{
		if (!std::isfinite(next.voltage) || next.voltage < 0.0f || next.voltage > 300.0f)
			return ts::WriteResult::InvalidValue;
		state = next;
		return ts::WriteResult::Applied;
	}

	ts::CommandResult reset() noexcept
	{
		state = {230.0f, true};
		return ts::CommandResult::Executed;
	}

	Snapshot sample() const noexcept
	{
		return {state.voltage, state.enabled};
	}
};

inline Device device;
// One group holds its Field, Command and Service side by side: no tables, no IDs.
inline constexpr auto branch = ts::group(
    "device", ts::field<&Device::read, &Device::write>("Config", device),
    ts::command<&Device::reset>("Reset", device), ts::service<&Device::sample>("Sample", device));
inline constexpr ts::Model model{branch};
// Named handles: each path is checked here, once.
inline constexpr auto config = ts::endpoint<model, "device/Config">;
inline constexpr auto reset = ts::endpoint<model, "device/Reset">;
inline constexpr auto sample = ts::endpoint<model, "device/Sample">;

int main()
{
	assert(config.write(Config{240.0f, true}) == ts::WriteResult::Applied);
	const auto value = config.read();
	assert(value && value->voltage == 240.0f);
	assert(config.write(Config{std::numeric_limits<float>::quiet_NaN(), false}) ==
	       ts::WriteResult::InvalidValue);
	const auto unchanged = config.read();
	assert(unchanged && unchanged->voltage == 240.0f && unchanged->enabled);
	const auto voltage = ts::read<model, "device/Config.voltage">(); // One member, by path.
	assert(voltage && *voltage == 240.0f);
	const auto response = sample.call();
	assert(response.hasValue() && response.value().voltage == 240.0f);
	assert(reset.call() == ts::CommandResult::Executed);
}
```
<!-- quickstart:end -->

Keep the objects and names alive longer than the Model. In a build with exceptions a
callback must be `noexcept`, or the switch of the first program says 0
([why](doc/user/NativeApi.md#noexcept-and-exceptions)).
For struct/array values use ordinary aligned DTOs: the codec transfers the
members in canonical little-endian form, not the C++ padding or the raw memory layout.

<a id="який-api-вибрати"></a>

## Which API to choose

The [API Map](doc/user/APIOverview.md) shows the independent routes and their
dependencies. The table below helps to recall a specific call.

| What is known at this place | Example | Result / behaviour |
| --- | --- | --- |
| The path is compile-time, the endpoint is needed often | `inline constexpr auto config = ts::endpoint<model, "device/Config">;` then `config.read()`, `config.write(value)` | The exact native type; the path is checked once, the handle is empty |
| The path is compile-time, a one-off access | `ts::read<model, "device/Config">()`, `ts::write<model, "device/Config">(value)` | The same code as through a handle |
| A member or an element of a Field | `ts::read<model, "device/Config.voltage">()` | Calls the getter of the whole Field, returns a part; there is no member write |
| Command / Service by path | `reset.call()`, `ts::call<model, "device/Sample">()` | Native request/result, no wire encoding |
| The ID of a known endpoint for a packet or a client without the SDK | `ts::idOf<model, "device/Config">()`, `config.id` | A `PackedId` group/entry; valid for one descriptor |
| ID + bytes received from a transport | `ts::readFieldEncoded(model.view(), id, ...)`, `writeFieldEncoded`, `executeCommandEncoded`, `callServiceEncoded` | Checked canonical decode/callback/encode |
| C++ DTO ↔ bytes without endpoints | `ts::encode(object, bytes)`, `ts::decode(bytes, object)` | A standalone Codec; neither a table nor a Model is needed |
| Traversal of concrete definitions | `table.forEach(visitor)`, `catalogs.forEach(visitor)` | The callback type stays known; the getter itself is not called |
| Traversal of erased entries | `for (const auto& entry : table)` | Descriptor metadata without automatic execution |
| Traversal of files | `for (auto file : fs)` | A lazy `FileView`: `index()`, `path()`, explicit operations |

The global ID is a u32 with 16-bit group/entry positions
([PackedId](doc/WireV3.md#packedid)); the path yields it at compile time, and
the path text does not end up in the image. Runtime lookup is a bounds check and
direct array indexing. A compile-time path keeps the concrete function; that it
is the same as a direct call is checked by the ARM codegen gates for the defined
fixtures, and is not promised for every compiler.

<a id="типи-й-привязки"></a>

## Types and bindings

- **Field:** the getter returns a number, a bool, an enum, a `std::array` or an
  aggregate `T`; a `const T&` is possible. The setter takes the same `T` or
  `const T&` and returns a `WriteResult`, or `void` for always `Applied`.
- **Command:** zero arguments or one aggregate Request, the result is a
  `CommandResult`, or `void` for always `Executed`.
- **Service:** zero arguments or one aggregate Request; the aggregate Response
  by value/`const Response&`, `ServiceResult<Response>`,
  `BorrowedServiceResult<Response>` or a void response.
- **Bindings:** free functions, member functions, callable objects, lambdas;
  [five slots](lib/common/Slots.md) for a late choice of object/function.

A `const T&` output does not copy the payload: the application guarantees its
lifetime and stability until the synchronous encode finishes. `readAs<T>`
deliberately returns an owning copy. Raw-pointer and mutable-reference outputs
are not a payload contract. Read about [borrowed outputs](doc/BorrowedNativeValues.md).

Persistence is not part of the current API. The unit, range, default and step
(`.unit()`, `.range()`, `.defaultValue()`, `.step()`, [Value limits](doc/user/ValueLimits.md))
are described by the descriptor, but only as a hint to the client: the device
does not check them. `setting<low, high>()`, for a variable or a setter, shows the
range and refuses what is outside. Other validation of application values belongs
to the callback (the setter or `.check()`); structural validation belongs to the
codec. The list
of types, the enum dictionaries and the callback forms are given in detail in
[Native API](doc/user/NativeApi.md).

<a id="файли-або-прямий-доступ--обидва-варіанти"></a>

## Files or direct access: both options

`resource` is an independent flat filesystem. Declare a stable provider and add
`resource::file("/settings.bin", provider)` to `resource::filesystem(...)`.
A path is a flat name: directories, storage or a serializer are not created
automatically. `BytesFile` exposes bytes from a stable array/span; your own
provider implements `size()` and `read()` and/or `write()`.

```mermaid
flowchart LR
    A[UART / TCP framing] --> B[Complete packet]
    B --> C[Application encoded adapter]
    C --> D[Catalog indexes]
    C --> V[ModelView + compiled adapter]
    V --> D
    B --> E[resource::protocol::process]
    E --> F[Flat FileSystem]
    F --> G[Custom providers]
    F --> H[DescriptorFile / ValuesFile]
    H --> M[Model + structural registry]
    M --> D
```

For file packets:

```cpp
#include <resource/protocol/Protocol.hpp>
// request/response are the spans of the whole packet and of the output storage.
auto result = resource::protocol::process(device::resources::files(), request, response);
// Send response.first(result.written) after checking result.
```

`device::resources::files()` is an **application facade**, not a global library function.
A complete example of your own table/provider/process is in
[Resources.cpp](examples/user_guide/Resources.cpp). For direct control of
telemetry **without files** there is [Encoded.cpp](examples/user_guide/Encoded.cpp).
The file protocol does LIST/STAT/READ/WRITE/SAVE; writing a Field or calling a
Command/Service is done by the encoded catalog index or the ModelView adapter. The Descriptor/Values providers
are read-only.

TCP/UART chunks are first assembled by your framing layer into a complete packet.
The operations are synchronous; retries, connection state and coherent snapshots belong to the
application. The optional [Bind/Exchange example](examples/structured_protocol/README.md)
shows a bounded connection agreement without a fingerprint in every data packet.

## Settings of your project

The SDK is set up in one file of your project, `telemetry_config.hpp`, as FreeRTOS is in
`FreeRTOSConfig.h` and lwIP in `lwipopts.h`. Copy
[telemetry_config_template.hpp](lib/telemetry/telemetry_config_template.hpp) under that
name: it shows all six switches with their defaults, as comments. Uncomment what you change.

1. Its folder must be on the include path of the **whole** program, the SDK's own sources
   included. A file that does not find it silently takes the defaults.
2. The name is exactly `telemetry_config.hpp`. Without the file every default applies.
3. A compiler option (`-DTELEMETRY_TYPE_NAMES=0`) works too, for one test build for example.
   Set a switch in one of the two places, not in both.

What each switch does and what it means for an installed package:
[Native API](doc/user/NativeApi.md#project-settings-telemetry_confighpp).

<a id="память-і-build-integration"></a>

## Memory and build integration

Immutable metadata can live in Flash, application/slot state in RAM.
The encoded local storage budget is **32 B** by default
(`TELEMETRY_STRUCTURED_LOCAL_BYTES`). The storage is chosen at compile time;
larger objects use a caller-owned `Workspace`. A Service counts the
Request + the actual result object together. The budget changes the storage, not the wire format
or the validation. For a native owning return of a large object, account for the
application's stack; borrowed outputs avoid the result copy.

A project without CMake (for example STM32CubeIDE) adds the SDK by hand from the file list
that CMake generates from its component graph:
[Adding the SDK to a project without CMake](doc/ManualIntegration.md).
The include paths and compiled sources of the model are also described in the
[telemetry README](lib/telemetry/README.md). The generic resource headers do not
depend on telemetry/PFR/Qt; the packet processor is compiled separately.
`Resource.hpp` does not pull in the packet protocol or the telemetry adapter automatically.
The provider flags are independent: a Descriptor/Values-only build does not compile RPC.
For control through a file there is the [RpcMailbox example](examples/rpc_mailbox/README.md).
For typed outgoing calls there is [RpcClient](doc/RpcClientV1.md), and for N
independent server sessions [RpcSessionPool](doc/RpcSessionsV1.md).
A client-only build (the `rpc_client` component) does not compile `RpcMailbox.cpp`,
a server-only build does not compile `RpcClient.cpp`. Files and transport remain optional.
The check results and the limits of the evidence are collected in
[RPC extensions qualification](doc/qualification/RpcExtensionsQualification.md).

For your own Qt application use [ConnectionSession](doc/client/QtConnectionSession.md)
and the ready QML components of Telemetry UX. The SDK does not build a demonstration Widgets window.
For the verified editor executable read the [editor checks](tests/editor/README.md).

The [Qt/QML Universal Inspector](https://github.com/shpegun60/telemetry-ux/blob/main/examples/inspector/README.md) works without a
Generated SDK: an endpoint tree, asynchronous Field reads, exact 64-bit
values and a paged view of arrays. The TCP adapter or the optional UART/COBS adapter
loads the Descriptor through Resource and reads the device's fields through Encoded.
For a check without a board there is a Demo device and a local TCP server with a native Model;
a Descriptor file can be opened separately for metadata. For UART/DMA there is a ready
[NUCLEO-H7S3L8 firmware](examples/nucleo_h7s3l8/README.md).

<a id="перевірки-та-вимірювання"></a>

## Checks and measurements

```sh
python tests/docs/run.py --cxx g++ --build-dir /tmp/telemetry-docs
python tests/core/ids_and_slots/run.py --build-dir /tmp/telemetry-checks
python tests/resources/run.py --build-dir /tmp/telemetry-resources
```

[CI](https://github.com/shpegun60/telemetry-sdk/actions/workflows/ci.yml) checks
GCC/Clang C++20, sanitizers, null-check mode, ARM compile/link/codegen/stack,
Qt consumers, the API/wire freeze and compile/run examples. The badge shows the published
branch; local unpushed changes have separate results.
The [test index](tests/README.md) describes the exact runners. An ARM `.su` frame or
objdump is not a measurement of cycles or live stack: the [H7S qualification](tests/core/mcu/h7s/README.md)
and the [saved receipts](tests/resources/evidence/README.md) explain the source identity
and the limits of the hardware evidence.

<a id="структура-й-ліцензія"></a>

## Structure and licence

| Folder | Purpose |
| --- | --- |
| `lib/telemetry` | The single public namespace `telemetry`: reflection, types, codec, endpoint tables, Model |
| `lib/resource` | Flat files and `resource::protocol` |
| `lib/integration` | Optional Descriptor/Values providers, RPC/TEQ1 servers and client backends |
| `web` | A strict descriptor/value codec for JavaScript |
| `examples` | Native, resource, protocol and Qt/browser clients |
| `doc/user` | The current user guide |
| `tests` | Supported checks and evidence |
| `tools` | Programs for the developer's computer: the [code generator](doc/codegen/CodeGenerator.md) and [its window](doc/codegen/CreateClientCode.md), the command-line client, the repository's own checks |

The own code is [MIT](LICENSE). The included dependencies keep their own unchanged
licences: [Boost.PFR](lib/boost_pfr/VERSION.md) is BSL-1.0,
[magic_enum](lib/magic_enum/README.md) and [delegate](lib/delegate/README.md) are MIT.
[pyserial](tools/pyserial/README.md) is BSD-3-Clause; only the code generator uses it, to read a
device on a serial port, and nothing of it gets into a program made with the SDK.
The [document index](doc/README.md) separates the user guide from the historical reviews,
plans and the [migration](doc/StructuredTelemetryV3MigrationGuide.md).
The current API has no compatibility adapter for the old Scalar/v2.1.
