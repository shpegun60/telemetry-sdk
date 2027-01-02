# User guide

[Repository](../../README.md) · [Document index](../README.md) ·
[API cheat sheet](API-CHEATSHEET.md) · [Architecture](../Architecture.md)

**[API Map: choose Native / Encoded / Codec / Resource](APIOverview.md)**
shows the objects, headers, canonical reference and complete program each needs.

This is the entry page of the documentation for the **current C++20 API**. A
first integration does not need the agents' reports or the whole
implementation plan.

**One form everywhere - a tree of groups, paths and handles.**
`ts::group(name, items...)` describes a branch, `Model{branches...}` mounts the
branches, and an endpoint is addressed by its path, `adc/channel1/Gain`, on the
device, in the Static C++ client, in TS/JS and in the Dynamic client:
[one operation in four places](APIOverview.md#одна-операція-в-чотирьох-місцях),
[an example from branch files](../../examples/group_tree/README.md). A client
without the SDK reads a Field by the
[step-by-step example with its bytes](ReadingAFieldByHand.md). Flat catalogs
and a public `makeId` are [gone](APIOverview.md#прибрано).

If you are writing a client rather than a firmware Model, choose the
[typed DeviceClient](../client/AsyncClient.md) or the
[DynamicClient for a runtime schema](../client/DynamicClientUsage.md). For a ready
window, start with the [Qt/QML Inspector](https://github.com/shpegun60/telemetry-ux/blob/main/examples/inspector/README.md),
and to choose a build project, with the [example index](../../examples/README.md).
The route below is about integrating a Model into your own application.

To recall the names of the calls quickly, open the
[one-page API cheat sheet](API-CHEATSHEET.md).

## Navigation

- [The route from a first run to your own firmware](#the-route-from-a-first-run-to-your-own-firmware)
- [Each API by family](#each-api-by-family)
- [Reference by task](#reference-by-task)
- [Three independent ways to use it](#three-independent-ways-to-use-it)
- [Rules to remember](#rules-to-remember)

## The route from a first run to your own firmware

| Order | Practical page | What is ready after it |
| --- | --- | --- |
| 1 | [First integration](GettingStarted.md) | Build settings, your class, a Model group, handles and paths |
| 2 | [Application integration](ApplicationIntegration.md) | Application rules, lifetime, bindings and slots, task synchronization, status handling |
| 3 | [Transport walkthrough](TransportWalkthrough.md) | The whole path: receive, framing, telemetry or resource operation, reply |
| 4 | [Device integration example](../../examples/device_integration/README.md) | A ready project of a few files, with CMake and host checks |
| 5 | [Questions and diagnostics](Troubleshooting.md) | Answers to common build, signature, ID, Workspace and transport problems |

`NativeApi` below is the reference of native calls. For a first integration
start at step 1; the complete declarations and callbacks are in the runnable
programs.

## Each API by family

| Page | What it explains | Next step |
| --- | --- | --- |
| [Model: the group tree](Model.md#group-tree-модель-із-файлів-гілок) | Groups from branch files, the path `group/.../endpoint`, named handles, type names | [group_tree](../../examples/group_tree/README.md) |
| [Fields](Fields.md) | Getter and setter forms, exact and As access, owning and borrowed results, callbacks | [Tables and catalogs](../TablesAndCatalogs.md) |
| [Using only what you need](UsingOnlyWhatYouNeed.md) | The codec, a Service or the dispatch alone, beside the application's own code and transport | [YourOwnParts.cpp](../../examples/user_guide/YourOwnParts.cpp) |
| [Values by name in a Qt program](QtByName.md) | A program on a computer that reads, writes and calls a device by its own names, with one shape of answer | [Runnable example](../../examples/qt_by_name/README.md) |
| [A Qt program with the types of its device](DeviceTypes.md) | `device.room.Limit`, checked by the compiler and made by the build; a device with another firmware is refused as a whole | [Runnable example](../../examples/device_types/README.md) |
| [Value limits](ValueLimits.md) | Ranges, units, defaults and decimals of values in the descriptor: for a struct's members and for a Field, read in C++, JS and Python | [tests/core/value_limits](../../tests/core/value_limits/README.md) |
| [Serving Modbus from the Model](ModbusServer.md) | A Modbus map declared beside the Model, served to SCADA and PLC masters over Modbus TCP and published as `/telemetry/modbus.bin` | [tests/modbus_server](../../tests/modbus_server/README.md) |
| [Fields bound to variables](FieldsBoundToVariables.md) | A Field straight on a variable: read-only by constness, a check and a notification, live or a snapshot under a guard | [tests/core/field_variables](../../tests/core/field_variables/README.md) |
| [Runtime native API and traversal](Ergonomics.md) | callRaw, readBorrowed, readAsResult, flat traversal and caller buffer maxima | [Runnable example](../../examples/user_guide/Ergonomics.cpp) |
| [Command/Service: one runtime result](FlatNative.md) | call, call<Reply>, callBorrowed<Reply>, one status and value, exact ownership | [Runnable example](../../examples/user_guide/FlatNative.cpp) |
| [Commands](Commands.md) | Actions without a response payload, the Request, Executed, Accepted, refusal and repeats | [Tables and catalogs](../TablesAndCatalogs.md) |
| [Services](Services.md) | Request and Response, status, owning and borrowed results, the encoded reply | [Tables and catalogs](../TablesAndCatalogs.md) |
| [Tables and catalogs](../TablesAndCatalogs.md) | The internal catalog engine under the tree: local Position, global PackedId, typed traversal, runtime indexes | [Model](Model.md) |
| [Model](Model.md) | The shared structural registry, ModelView, TypeIds and encoded access | [Codec and Workspace](CodecAndWorkspace.md) |
| [Codec and Workspace](CodecAndWorkspace.md) | Canonical bytes, Lease lifetime, storage budget, scratch and overlap | [Descriptor and Values](DescriptorAndValues.md) |
| [Resource files](Resources.md) | Provider signatures, FileSystem and FileView, the cursor, partial transfer, capability | [Descriptor and Values](DescriptorAndValues.md) |
| [Descriptor and Values](DescriptorAndValues.md) | Model metadata, live Fields, the fingerprint, buffers and token boundaries | [Wire v3.1](../WireV3.md) |
| [Reading a Field without the SDK](ReadingAFieldByHand.md) | One FieldRead over TCP byte by byte: files, descriptor, ID `1:0`, session, request and reply | [Request and reply frames](../WireV3.md#request-and-reply-frames-teq1-v1) |
| [Resource packet protocol](../../lib/resource/protocol/README.md) | The exact LIST, STAT, READ, WRITE and SAVE envelopes and errors | [Transport walkthrough](TransportWalkthrough.md) |
| [COBS integration](COBSIntegration.md) | A real `cobs::Endpoint`, pending TX ownership and a whole resource round trip | [COBS example](../../examples/cobs_integration/README.md) |
| [Native reference](NativeApi.md) | Native calls, bindings, slots, conversions, traversal and lifetime | [API Map](APIOverview.md) |

The pages have the API tables, the meaning of each result and the lifetimes.
Sample statements are marked as fragments; complete translation units and
project sources are in the [examples](../../examples/user_guide/README.md).

## Reference by task

| Task | Where to read | Complete program |
| --- | --- | --- |
| A model from branch files, paths, named handles, type names | [Model: group tree](Model.md#group-tree-модель-із-файлів-гілок), [Fields: type names](Fields.md#8-імена-типів-у-descriptor) | [group_tree](../../examples/group_tree/main.cpp), [QuickStart.cpp](../../examples/user_guide/QuickStart.cpp) |
| The same operation on the device, in Static C++, TS/JS and the Dynamic client | [API Map](APIOverview.md#одна-операція-в-чотирьох-місцях) | [client_handles](../../tests/client_handles/README.md) |
| Read a Field without the SDK, in any language | [Reading a Field without the SDK](ReadingAFieldByHand.md), [WireV3](../WireV3.md) | [field_by_hand](../../tests/field_by_hand/README.md) |
| First native calls without a Model or Workspace | [Native API](NativeApi.md) | [NativeOnly.cpp](../../examples/user_guide/NativeOnly.cpp) |
| Convert a struct or array to bytes and back yourself | [Codec and Workspace](CodecAndWorkspace.md) | [Codec.cpp](../../examples/user_guide/Codec.cpp) |
| Declare a Field, Command or Service; work with native types | [Fields](Fields.md), [Commands](Commands.md), [Services](Services.md) | [Native.cpp](../../examples/user_guide/Native.cpp) |
| Local and global IDs, iteration and indexes (the internal engine) | [Tables and catalogs](../TablesAndCatalogs.md) | [Native.cpp](../../examples/user_guide/Native.cpp) |
| Model, TypeRegistry, runtime view and encoded buffers | [Model](Model.md), [Codec and Workspace](CodecAndWorkspace.md) | [Encoded.cpp](../../examples/user_guide/Encoded.cpp) |
| Declare an array of files and your own provider, choose paths | [Resource files](Resources.md) | [Resources.cpp](../../examples/user_guide/Resources.cpp) |
| Give each board an ID of its own | [Which device it is](GettingStarted.md#step-11-say-which-device-it-is) | [Loop.cpp](../../examples/device_server_loop/Loop.cpp) |
| LIST, STAT, READ, WRITE, SAVE, partial transfer and the cursor | [Resource files](Resources.md), [protocol](../../lib/resource/protocol/README.md) | [Resources.cpp](../../examples/user_guide/Resources.cpp) |
| Take a UART or TCP frame and reach the Model without files | [Transport and resources](TransportAndResources.md) | [Encoded.cpp](../../examples/user_guide/Encoded.cpp) |
| Descriptor and Values, decoding in a browser | [Descriptor and Values](DescriptorAndValues.md) | [Clients](https://github.com/shpegun60/telemetry-ux/blob/a336b8c2984d5adf235b0791b545a37d3da3cc8b/examples/structured_client/README.md) |
| Agree on the descriptor once per connection | [Bind/Exchange example](../../examples/structured_protocol/README.md) | [Transport and resources](TransportAndResources.md) |
| Call a remote endpoint with types | [RpcClient](../RpcClientV1.md) | [Typed client](../../examples/rpc_client/README.md) |
| Serve several independent RPC sessions | [RpcSessionPool](../RpcSessionsV1.md) | [Multi-session setup](../../examples/rpc_multi_session/README.md) |
| Carry resource packets through an existing COBS endpoint | [COBS integration](COBSIntegration.md) | [COBS example](../../examples/cobs_integration/README.md) |
| Build and run the examples | [Guide examples](../../examples/user_guide/README.md) | [Runner](../../tests/docs/README.md) |

## Three independent ways to use it

Beside Native, Encoded and Resource there is the **standalone Codec**. It works
without endpoints. The old heading is kept so links to it keep working; all
four routes are now summarized in the [API Map](APIOverview.md).

```mermaid
flowchart TD
    A[Application C++ objects] --> B[ts::group branches]
    B --> M[Model + structural registry]
    M --> D[Native calls by path or handle]
    M --> V[ModelView + compiled adapter]
    V --> E
    M --> F[Descriptor / Values providers]
    G[Custom file providers] --> H[Flat FileSystem]
    F --> H
    H --> I[resource::protocol::process]
    J[Application UART / TCP framing] --> E
    J --> I
    X[Supported C++ DTO] --> Y[Standalone Codec]
    Y --> Z[Canonical bytes]
```

**Local business logic:** call handles and path functions
(`config.read()`, `ts::read<model, "device/Config">()`). Ordinary typed calls
need no files, protocol or Workspace.

**Your own transport without files:** once a whole frame is assembled, parse the
operation and ID and pass the payload to the ModelView adapter. The endpoint runs
its callback; your transport owns framing, connection state and delivery.

**The standalone Codec:** pass an object and a byte span to `encode`/`decode`.
A Workspace is needed only for the decode form that constructs an object in the
caller's scratch. The real signatures and lifetimes are in the
[Codec reference](CodecAndWorkspace.md).

**The file interface:** add providers to `resource::filesystem(...)` and pass a
whole packet to `resource::protocol::process(...)`. A provider may serve bytes
from Flash or RAM, generate them or reach storage.

## Rules to remember

- Names and borrowed objects outlive the Model. Slots let you rebind a target
  but do not manage outside synchronization.
- An endpoint is addressed by its path `group/.../endpoint`. Its ID on the wire
  is a packed u32 of the group's and the entry's positions: a position in one
  descriptor, so a client keeps the ID with the fingerprint. Runtime lookup
  indexes arrays.
- A Field returns `T` or `const T&`. A setter returns `WriteResult` or nothing, a Command
  `CommandResult`. Callbacks must be `noexcept`.
- The range, unit and default of a Field or a struct's member are described by
  the options `.range()`, `.unit()`, `.defaultValue()` and
  `TypeReflection<T>::limits` ([Value limits](ValueLimits.md)). In the
  descriptor they are only a hint to the client: nothing on the device checks
  a value against them. A setter, or `.check()` on a Field bound to a variable,
  refuses a value; a variable Field with no check stores a value outside its
  range. Persistence is the application's.
- The local storage budget of 32 B is set at compile time; larger encoded
  objects use a caller-owned Workspace. The budget does not change wire
  semantics.
- A UART or TCP callback may receive only part of a packet, or several packets
  at once. Assemble the frame before calling the library's processor.

The API reference is in [telemetry](../../lib/telemetry/README.md),
[resource](../../lib/resource/README.md) and [slot](../../lib/common/Slots.md).
Engineering decisions and historical measurements have their own
[document index](../README.md).
