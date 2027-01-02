# API Map: Native, Encoded, Codec and Resource

[Repository](../../README.md) · [Guide](README.md) ·
[First integration](GettingStarted.md) · [Cheat sheet](API-CHEATSHEET.md)

Choose the route by what you already have where you make the call. These are
four ways to use the library; they can live side by side in one application.
Model/Definitions below is the shared base for endpoints and their description,
not a runtime layer every call must pass through.

## One form: a tree of groups, paths and handles

A device is described by a tree of groups. `ts::group(name, items...)` mixes
subgroups, Fields, Commands and Services; `Model{branches...}` mounts the
branches into one model. An endpoint is addressed by its path,
`group/.../endpoint`, then `.member` and `[i]`. The path is the same on the
device, in the Static C++ client, in TS/JS and in the Dynamic client. A handle
is that path resolved once and kept in a variable.

```cpp
namespace ts = telemetry;
// A branch file: one expression, no tables or IDs; the Adc class knows nothing of telemetry.
inline constexpr auto branch = ts::group("adc",
    ts::group("channel1", ts::field<&gain<0>, &setGain<0>>("Gain")),
    ts::field<&config, &setConfig>("Config"),
    ts::command<&reset>("Reset"),
    ts::service<&calibrate>("Calibrate"));

// The composition file: the Model from branches, then handles; the path is checked here.
inline constexpr ts::Model model{adc::tlm::branch, metrology::tlm::branch};
inline constexpr auto gain1 = ts::endpoint<model, "adc/channel1/Gain">;
```

A complete program with two branches, handles and the descriptor is
[group_tree](../../examples/group_tree/README.md).

<a id="одна-операція-в-чотирьох-місцях"></a>

### One operation in four places

| Operation | Device: the Model's own code | Static C++ client: the generated `device` | TS/JS: the generated `bindDevice(client)` | Dynamic client (C++; JS alike) |
| --- | --- | --- | --- | --- |
| Read a Field | `ts::read<model, "adc/Config">()` | `device.read<"adc/Config">(cb)` | `await device.read('adc/Config')` | `client.endpoint("adc/Config").handle.read(cb)` |
| Write a Field | `ts::write<model, "adc/Config">(config)` | `device.write<"adc/Config">(config, cb)` | `await device.write('adc/Config', config)` | `client.endpoint("adc/Config").handle.write(bytes, cb)` |
| Read a member | `ts::read<model, "adc/Config.rateHz">()` | no member path: read the Field, then `r.value().rateHz` | no member path: `(await device.read('adc/Config')).value.rateHz` | `client.endpoint("adc/Config.rateHz").handle.read(cb)` |
| Call a Command | `ts::call<model, "adc/Reset">()` | `device.call<"adc/Reset">()` | `await device.call('adc/Reset')` | `client.endpoint("adc/Reset").handle.call(cb)` |
| Call a Service | `ts::call<model, "adc/Calibrate">(adc::Reference{1.25f})` | `device.call<"adc/Calibrate">(api::types::adc::Reference{1.25f}, cb)` | `await device.call('adc/Calibrate', {volts: 1.25})` | `client.endpoint("adc/Calibrate").handle.call(bytes, cb)` |
| Keep a handle | `inline constexpr auto gain1 = ts::endpoint<model, "adc/channel1/Gain">;` then `gain1.read()` | `auto gain1 = device.adc.channel1.Gain;` or `api::client::endpoint<"adc/channel1/Gain">(device)`; then `gain1.read(cb)` | `const gain1 = device.adc.channel1.Gain;` then `await gain1.read()` | `auto gain1 = client.endpoint("adc/channel1/Gain").handle;` then `gain1.read(cb)` |
| The ID for a client without the SDK | `ts::idOf<model, "adc/channel1/Gain">()` or `gain1.id` | `gain1.id()` | `gain1.id` | `gain1.id()` |

- `cb` is a `noexcept` callback with the result: `telemetry::client::Result<T>`
  in Static C++, `DynamicResult` in Dynamic. Static C++ `write(value)` and
  `call()` without a callback ignore the result. TS/JS returns a `Promise`.
- `config` is an `adc::Config` on the device, an `api::types::adc::Config` in
  Static C++ (`namespace api = device_api;`) and a plain object in TS/JS.
  Dynamic C++ writes a whole scalar or enum Field as a plain value
  (`handle.write(2.5, cb)`) and a struct or an array as canonical bytes
  (`bytes`); Dynamic JS takes a plain value. A Qt
  program writes a value as a `QVariant` through
  `ConnectionSession::endpoint(path)` ([QtConnectionSession](../client/QtConnectionSession.md#endpoints-by-path-endpoint)); with one
  shape of answer in words: [Values by name in a Qt program](QtByName.md).
- A member is read only as part of the whole Field: the getter runs for the
  whole Field. There is no member write anywhere, as the wire writes whole
  Fields. The Static client has no member path; the Dynamic client and the
  device do.
- Dynamic JS: the same names with `await`, for example
  `await client.endpoint('adc/Config.rateHz').read()`, `.write(value)`,
  `.call(request)`.
- A wrong path on the device and in Static C++ is a build error showing the
  path; in TS a type error; in JS and Dynamic a refusal with the text
  `No endpoint at path "..."` (in a chained Dynamic C++ call,
  `handle.accepts()` says `NoEndpoint`).
- An ID is a position in one descriptor. Keep it with the fingerprint:
  [Reading a Field without the SDK](ReadingAFieldByHand.md),
  [WireV3: PackedId](../WireV3.md#packedid).

The reference of each place: [Model: group tree](Model.md#group-tree-модель-із-файлів-гілок),
[the generated clients' handles and Dynamic `endpoint(path)`](../codegen/GeneratedNamesAndHandles.md),
[DeviceClient](../client/AsyncClient.md), [DynamicClient](../client/DynamicClientUsage.md).
The forms that are gone and what replaces them are in [Gone](#gone).

## Choose in a minute

| You have / need | API | Objects needed | Canonical reference | Complete program |
| --- | --- | --- | --- | --- |
| C++ values; read a Field, run a Command or call a Service | **Native** | A Model of `ts::group` and a path: `ts::read<model, "adc/Config">()`, `ts::call<model, "adc/Reset">()`. Local tables and positions are the lower level | [Model](Model.md#group-tree-модель-із-файлів-гілок), [Native API](NativeApi.md) | [QuickStart.cpp](../../examples/user_guide/QuickStart.cpp), [NativeOnly.cpp](../../examples/user_guide/NativeOnly.cpp) |
| A runtime ID + canonical payload bytes | **Encoded** | A catalog index **or** a ModelView; input and output buffers and a Workspace | [Encoded access](Model.md#encoded-api-catalog-index-або-modelview) | [Encoded.cpp](../../examples/user_guide/Encoded.cpp) |
| Convert a DTO to bytes and back yourself, without endpoints | **Codec** | A C++ object and a byte span; a Workspace only to construct in scratch | [Codec and Workspace](CodecAndWorkspace.md) | [Codec.cpp](../../examples/user_guide/Codec.cpp) |
| Named files, READ/WRITE in portions, or LIST/STAT | **Resource** | Stable providers and paths + a FileSystem; the protocol when needed | [Resource files](Resources.md) | [Resources.cpp](../../examples/user_guide/Resources.cpp) |
| Assemble the shared structural registry and the endpoints' description | **Model / Definitions** | Owner → definitions in `ts::group` → `Model{branches...}` → paths and handles | [Model](Model.md#group-tree-модель-із-файлів-гілок) | [QuickStart.cpp](../../examples/user_guide/QuickStart.cpp), [group_tree](../../examples/group_tree/README.md) |

The first Native example creates no Model, Workspace or files. The standalone
Codec does not even need a Field, Command or Service. Generic Resource works
without telemetry; Descriptor and Values are separate providers added when
needed.

For remote access choose a client over these APIs:

| Case | Entry point |
| --- | --- |
| Known DTOs and Codec, asynchronous calls through Encoded or RPC | [DeviceClient](../client/AsyncClient.md); the generated SDK is optional |
| Types and endpoints taken from the Descriptor at run time | [DynamicClient](../client/DynamicClientUsage.md), [RuntimeSchema](../client/RuntimeSchema.md) |
| A Qt program on an event loop | [Values by name in a Qt program](QtByName.md), then [QtConnectionSession](../client/QtConnectionSession.md): `endpoint(path)`, `watch(paths)`, files |
| A ready read-only GUI for an unknown device | [Qt/QML Inspector](https://github.com/shpegun60/telemetry-ux/blob/main/examples/inspector/README.md) |
| Only the low-level RPC packet engine | [RpcClient](../RpcClientV1.md) |

On the server, [RpcSessionPool](../RpcSessionsV1.md) manages N separate
mailboxes. The application passes whole frames and the time, confirms handoff
and matches replies. The Descriptor describes the structure; live values can be
read through an Encoded FieldRead. A Resource Values provider is a separate
option, not a required data channel.

## Dependencies and entry points

```mermaid
flowchart TD
    A[Application owner / callable / slot] --> B[Definitions]
    B --> N[Native C++ calls]
    B --> T[Local tables]
    T --> N[Native C++ calls]
    T --> C[Catalog tables]
    C --> N
    C --> I[Borrowed catalog indexes]
    I --> E[Encoded calls]
    C --> M[Model + structural TypeRegistry]
    M --> V[ModelView + compiled adapter]
    V --> E
    M --> D[DescriptorFile / ValuesFile]
    P[Custom file providers] --> F[Flat FileSystem]
    D --> F
    F --> R[Generic Resource protocol]
    U[Application framing: complete packet] --> E
    U --> R
    X[Ordinary supported C++ DTO] --> K[Standalone Codec]
    K --> Y[Canonical bytes]
```

Catalogs join local tables. They give a global PackedId and `index()`. Local
`FieldTable`, `CommandTable` and `ServiceTable` have no `index()`; their erased
rows are reached with `operator[]` and the native definition with `get`/`visit`.
The Model assembles one structural TypeRegistry and runtime views. It does not
own data and does not replace the tables' and catalogs' native API.

Below are short fragments of calls. The variables `fields`, `commands` and
`services` mean the local tables in the Native section and the catalog tables in
the Encoded section. The complete declarations and `main()` are in the linked
runnable programs.

## Native: C++ values without byte buffers

The ordinary form is a path in the Model: `ts::read<model, "adc/Config">()`,
`ts::write<model, "adc/Config">(config)`, `ts::call<model, "adc/Reset">()`
([one operation in four places](#one-operation-in-four-places)). Local tables
and positions below are the lower level for code without a Model:

```cpp
const auto value = fields.read<0>();             // Compile-time local position.
const auto write = fields.write<0>(newValue);    // Exact native value.
const auto action = commands.call<0>();
const auto reply = services.call<0>(request);

const auto converted = fields.readAs<std::uint32_t>(position);
const auto applied = fields.writeAs(position, newValue);
const auto called = commands.call(position, request);
const auto response = services.call<Reply>(position, request);
```

Match the request to the callback's real signature: a Command or Service has
zero or one aggregate Request. A runtime Command uses `call(position)` or
`call(position, request)`. A runtime Service uses `call<Reply>(position)` or
`call<Reply>(position, request)`; a borrowed response has `callBorrowed`, and
the exact native result with its routing `callRaw`.

- Static positions and IDs keep the exact definition and native result type.
- A runtime Field's `readAs`/`writeAs` support defined **checked conversions**;
  struct and array access needs the exact type. `readAsResult<T>` gives the
  reason a read was refused.
- A runtime Command or Service needs the **exact request/response signature**.
  Two DTOs with the same layout are not the same C++ type.
- A borrowed `const T&` Field is read without a copy through `read()` or
  `readBorrowed<T>`; a Service has `callBorrowed<T>`. `readAs<T>` returns an
  owning copy.
- `get<Position>()`, typed `forEach` and runtime `visit` work with definitions;
  traversal itself runs no getter or callback. Range-for returns erased
  metadata.

Check a result before reaching its payload. Keep an owning result in a named
variable while you use its reference or pointer. A borrowed result does not
extend the application object's lifetime and guarantees no snapshot or
synchronization.

**Details:** [Fields](Fields.md), [Commands](Commands.md), [Services](Services.md),
[Tables/Catalogs and iteration](../TablesAndCatalogs.md),
[Native results](NativeApi.md#14-status-результат-власника-та-dispatch--різні-рівні),
[flat runtime outcomes](FlatNative.md).

## Encoded: ID + payload

The two current entries use the same checked endpoint boundaries.

**ModelView, for a Model from a group tree, with compiled forwarding:**

```cpp
auto read = telemetry::readFieldEncoded(view, fieldId, output, workspace);
auto write = telemetry::writeFieldEncoded(view, fieldId, input, workspace);
auto execute = telemetry::executeCommandEncoded(view, commandId, input, workspace);
auto call = telemetry::callServiceEncoded(view, serviceId, input, output, workspace);
```

`view` usually comes from `model.view()`. A ModelView borrows indexes and
metadata; a transport can receive this small view through an application
facade. The ID comes from a packet; device code that needs the ID of a known
endpoint takes it from the path: `ts::idOf<model, "adc/Config">()` or
`handle.id`.

**The model's runtime indexes** (the same checks without the compiled adapter):

```cpp
auto fieldIndex = model.fieldIndex();       // or model.view().fields
auto commandIndex = model.commandIndex();
auto serviceIndex = model.serviceIndex();

auto read = fieldIndex.readEncoded(fieldId, output, workspace);
auto write = fieldIndex.writeEncoded(fieldId, input, workspace);
auto execute = commandIndex.executeEncoded(commandId, input, workspace);
auto call = serviceIndex.callEncoded(serviceId, input, output, workspace);
```
A runtime PackedId is a u32: the high 16 bits the group (catalog), the low 16
bits the entry ([WireV3: PackedId](../WireV3.md#packedid)). The Field, Command
and Service address spaces are separate. Lookup checks the bounds and indexes
the arrays directly.

Check `dispatch` first, then the application's outcome where there is one:

| Result | Its fields |
| --- | --- |
| `EncodedReadResult` | `dispatch`, `written` |
| `EncodedWriteResult` | `dispatch`, `endpointStatus` of type `WriteResult` |
| `EncodedCommandResult` | `dispatch`, `endpointStatus` of type `CommandResult` |
| `EncodedCallResult` | `dispatch`, `endpointStatus` of type `ServiceStatus`, `written` |

The input has its exact wire length; the output is a capacity and may be larger
than the payload. `dispatch == Ok` does not mean application success. Wire
decoding does not check whether a voltage, period or mode is acceptable - the
callback does. A local-storage endpoint uses no Workspace; the interface still
takes one. Scratch sizing, status precedence and overlap are in the
[canonical Encoded reference](Model.md#encoded-api-catalog-index-або-modelview).

Encoded sets up no UART or TCP framing, reply envelope, retries or delivery.
Pass an already assembled payload; use the
[transport walkthrough](TransportWalkthrough.md) and the
[complete receiver example](../../examples/device_integration/README.md), or
`tcp::DeviceServer`, which does all of it for the SDK's hosts.

## Codec: standalone DTO to bytes and back

```cpp
auto encoded = telemetry::encode(object, bytes);
auto populated = telemetry::decode(bytes, existingObject);
auto decoded = telemetry::decode<Payload>(bytes, workspace);
auto constructed = telemetry::decode(bytes, lease, pointer);
```

The first two return a `CodecStatus`: you already have the object. The third
returns a scope-bound `Decoded<Payload>`: it constructs the object in the
caller's Workspace and keeps its Lease alive. The fourth returns a
`CodecStatus`; `lease` is an already reserved `Workspace::Lease<Payload>` and
`pointer` an output pointer. The complete declarations of all three decode forms
are in [Codec.cpp](../../examples/user_guide/Codec.cpp).

`wireSize<T>` is the length of the canonical payload, not `sizeof(T)`. Members
and array elements go in declaration and element order, integers and float bits
little-endian, and native padding is not carried. Reflection runs at compile
time; nested aggregates and `std::array` of supported types encode without a
Model or a registry.

Standalone encode and decode need an exact byte-span length. Decode checks the
representation (bool among others), and the application checks the meaning.
Existing-object decode finishes validation before any mutation. References from
`Decoded<T>` live only with the named result; leases are released LIFO.

**Details:** [Codec and Workspace](CodecAndWorkspace.md),
[supported wire types and enums](Model.md).

## Resource: files with your own paths and providers

```cpp
auto fs = resource::filesystem(
    resource::file("/settings.bin", settings),
    resource::file("/log.bin", logger));

for (auto file : fs) {
    const auto path = file.path();
    const auto stat = file.stat(); // Explicit: iteration itself does not call size().
}
auto chunk = fs[0].read(cursor, output);
auto response = resource::protocol::process(fs.view(), packet, reply);
```

`settings` and `logger` are stable provider lvalues with `size()` and at least
one of `read()`/`write()`. `file()` makes a FileEntry; a FileView gives the
public operations. A FileSystem keeps flat entries, not the application's
provider objects. Providers and paths must outlive the use of entries and
views.

A cursor is **opaque u64 provider state**. Continue from the `next` the
provider returned; do not add the byte count yourself unless the provider's
contract says so. A byte offset is the policy of BytesFile and other particular
providers. The generic packet processor takes one whole packet; partial
transfer of a file and a partial UART or TCP frame are different levels.

The telemetry integration adds [DescriptorFile / ValuesFile](DescriptorAndValues.md)
to the same filesystem. Generic settings and log files need no Model. The
fingerprint describes the telemetry descriptor's identity, not a checksum of
live values or of your other files. `WRITE final` and persistence are the
provider's.

**Details:** [Resource files](Resources.md), [packet envelopes](../../lib/resource/protocol/README.md),
[client builders and parsers](TransportAndResources.md#клієнт-зібрати-request-і-перевірити-response),
[COBS integration](COBSIntegration.md).

## Model / Definitions: the shared base

```cpp
inline constexpr telemetry::Model model{adc::tlm::branch, metrology::tlm::branch};
auto view = model.view();
auto types = model.types();
constexpr auto typeId = model.typeId<adc::Config>();
constexpr auto gainId = model.idOf<"adc/channel1/Gain">();
```

A definition binds a name to a getter, setter or callable; `ts::group` gathers
definitions and subgroups; the Model unfolds the tree at compile time, assigns
positions and joins the types into one registry. All these borrowed links must
keep their sources alive.

The TypeRegistry describes structural shape. Ranges, units and defaults are
separate advisory attributes of the descriptor ([Value limits](ValueLimits.md)),
and persistence is the application's. `RootTypes` keeps positional roots with
repeats; deduplicated registry roots do not change the number of Fields or
Values tokens. For the application API use paths and handles, `model.types()`
and `model.typeId<T>()`.

An endpoint is addressed by its path, not by a position:
`telemetry::endpoint<model, "adc/channel1/Gain">` declares a handle
(`gain1.read()`, `gain1.write(2.5f)`), resolved to a PackedId at compile time.
Every enum and struct in the descriptor has its type name from the code
(`adc::Config`); `TELEMETRY_TYPE_NAMES 0` removes the names and the descriptor
stays v3.1. The flat `Model{fields, commands, services}` with catalog tables is
[gone](#gone).

**Details:** [Model](Model.md), [Tables/Catalogs](../TablesAndCatalogs.md),
[bindings/slots](NativeApi.md), [type names](Fields.md#8-імена-типів-у-descriptor),
[architecture](../Architecture.md).

## Headers and compiled sources

Give the include roots `lib`, `lib/boost_pfr/include` and `lib/magic_enum` for
the telemetry C++20 API. Generic Resource needs only `lib`.

| Case | Public include | Compiled sources |
| --- | --- | --- |
| Native declarations and calls | `<telemetry/Telemetry.hpp>`; on their own `<telemetry/field/FieldTable.hpp>`, `<telemetry/command/CommandTable.hpp>`, `<telemetry/service/ServiceTable.hpp>` | Template calls themselves are header-only; the explicit ABI guard needs `lib/telemetry/abi/StructuredAbi.cpp` |
| Encoded through the model's runtime index | `<telemetry/Telemetry.hpp>` (`model.fieldIndex()`, ...) | Header-only index calls; no compiled adapter needed |
| Encoded through a ModelView | `<telemetry/model/Adapter.hpp>`; the Model's declaration in `<telemetry/model/Model.hpp>` | `lib/telemetry/model/Adapter.cpp`; the ABI guard is a separate dependency |
| Standalone Codec | `<telemetry/codec/Codec.hpp>` | Header-only |
| Generic files and providers | `<resource/Resource.hpp>` | Header-only |
| Resource packets | `<resource/protocol/Protocol.hpp>`; the client `<resource/protocol/Packets.hpp>` | `lib/resource/protocol/Protocol.cpp` for `process()`; client helpers header-only |
| Telemetry files | `<integration/telemetry/v3/DescriptorFile.hpp>`, `<integration/telemetry/v3/ValuesFile.hpp>` | `lib/integration/telemetry/v3/detail/Values.cpp` for Values; Descriptor header-only |
| A device on DeviceServer: the set `device` | `<telemetry/Device.hpp>` | Without CMake, one: `lib/telemetry/DeviceSources.cpp`; with CMake, `Telemetry::device` |
| The device server on a TCP stream or COBS frames (`tcp::DeviceServer`, component `device_server`) | `<integration/tcp/DeviceServer.hpp>` | `lib/integration/encoded/Dispatcher.cpp`, `lib/integration/encoded/ReadManyDispatcher.cpp`, `lib/telemetry/encoded/Batch.cpp`, `lib/integration/encoded/BatchDispatcher.cpp`, `lib/resource/protocol/Protocol.cpp`, `lib/integration/telemetry/v3/detail/Values.cpp` and the core (`StructuredAbi.cpp`, `Adapter.cpp`, `ReadMany.cpp`) |
| Device-pushed values on the device (`BasicListEndpoint`, in `DeviceServer` already; `SubscriptionEndpoint` for hosts built before SDK 1.8.0) | `<integration/encoded/ListEndpoint.hpp>`, `<integration/encoded/Subscription.hpp>` | Header-only over the server |
| A portable C++ host without Qt: the set `host` | `<telemetry/Host.hpp>` | Header-only; with CMake, `Telemetry::host` |
| Device-pushed values on a host (`BasicListSubscriber`, `Subscriber` for a device built before SDK 1.8.0, a watch by paths `read_many::WatchPaths`) | `<integration/encoded/ListSubscriber.hpp>`, `<integration/encoded/Subscriber.hpp>`, `<integration/read_many/Watch.hpp>` | Header-only |

Header-only here describes the compiled-source requirement. Native headers may
include codec, type and reflection headers transitively; this is no promise of
automatically smaller Flash. The `core` component includes both
telemetry `.cpp` files; do not add them twice. The ABI configuration must match
between translation units; the exact [ABI boundary contract](Model.md) is not a
fingerprint check in a packet.

<a id="api--довідник--приклад--перевірка"></a>

## API, reference, example and check

| API | Canonical document | Runnable example | Validation |
| --- | --- | --- | --- |
| Native | [NativeApi.md](NativeApi.md) | [NativeOnly.cpp](../../examples/user_guide/NativeOnly.cpp), [Native.cpp](../../examples/user_guide/Native.cpp) | `tests/docs/run.py` runs both; NativeOnly has counted checks |
| Encoded | [Model.md](Model.md#encoded-api-catalog-index-або-modelview) | [Encoded.cpp](../../examples/user_guide/Encoded.cpp) | The same runner: callbacks, exact lengths, refusals, large and borrowed responses |
| Codec | [CodecAndWorkspace.md](CodecAndWorkspace.md) | [Codec.cpp](../../examples/user_guide/Codec.cpp) | The same runner: golden bytes, three decode forms, validation, lifetime and LIFO |
| Resource | [Resources.md](Resources.md) | [Resources.cpp](../../examples/user_guide/Resources.cpp), [ResourceClient.cpp](../../examples/user_guide/ResourceClient.cpp) | The same runner: provider operations, packet processing, client parsing |
| Model / Definitions | [Model.md](Model.md) | [QuickStart.cpp](../../examples/user_guide/QuickStart.cpp), [group_tree](../../examples/group_tree/main.cpp) | The same runner: declarations, handles and paths + exact README/source parity |
| A client without the SDK | [WireV3.md](../WireV3.md), [Reading a Field without the SDK](ReadingAFieldByHand.md) | [field_by_hand](../../tests/field_by_hand/main.cpp) | `tests/field_by_hand/run.py`: every hex block of the walkthrough equals the real server's bytes |
| The device and host sets | [Modules](../Modules.md) | [component_sets](../../tests/component_sets/README.md) | `tests/component_sets/run.py`: a device from one source, both sets installed |

The command, from the repository's root:

```sh
python tests/docs/run.py --cxx g++ --build-dir /tmp/telemetry-doc-examples
```

The [runner's documentation](../../tests/docs/README.md) has the toolchain modes
actually checked, the results and the limits of what they prove. Host execution,
sanitizer execution and ARM compile-and-link are different checks; the ARM docs
runner does not run a board.

<a id="прибрано"></a>

## Gone

One form - a tree of groups, paths and handles. These forms are gone from the
public API (ROADMAP API-1 and API-2); before and after for existing code are in
the [migration guide](../StructuredTelemetryV3MigrationGuide.md#one-way-the-group-tree-paths-and-handles).

| Gone | Instead |
| --- | --- |
| The flat `Model{fields, commands, services}`: `FieldCatalogTable`, `CommandCatalogTable`, `ServiceCatalogTable`, `ts::group(name, table)`, `emptyFields`, `emptyCommands` | `Model{branches...}` with `ts::group(name, items...)` |
| A public `ts::makeId<group, entry>()`, `tryMakeId` and typed access by a compile-time ID: `fields.read<id>()`, `write<id>()`, `get<id>()`, `commands.call<id>()`, `services.call<id>()` | `ts::endpoint<model, "path">` and `ts::read/write/call<model, "path">()`; the ID is `ts::idOf<model, "path">()` or `handle.id` |
| Catalog indexes `fields.index()` without a Model, `model.flat()` | `model.view()`, `model.fieldIndex()`, the compiled adapter |
| Generated symbols by family: `api::device::fields::Config`, `device.motor.fields.Config` | `api::device::Config`, `device.read<"motor/Config">(cb)`, `api::client::endpoint<"motor/Config">(device)`, `device.motor.Config` |
| `callAs`, whose template argument chose the result family (API-2, 11 December 2026) | `commands.call(id[, request])`, `services.call<Reply>(id[, request])`, `services.callBorrowed<Reply>`, and `callRaw` for the exact native result |

Runtime-ID access stays: `model.fields().readAs<T>(id)`, `visit(id, ...)`,
`model.commands().call(id)`, `model.services().call<Reply>(id, request)`. The
catalog engine under the tree is internal (`telemetry::detail`,
[Tables and catalogs](../TablesAndCatalogs.md)); a PackedId stays on the wire and in
the descriptor: [WireV3: PackedId](../WireV3.md#packedid). The descriptor is
v3.1 only: hosts refuse v3.0 with one error, "Descriptor v3.0 is not supported:
this SDK reads descriptor v3.1 only".
