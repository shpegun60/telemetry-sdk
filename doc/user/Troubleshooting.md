# Questions and diagnostics during integration

[User guide](README.md) · [Documentation index](../README.md) · [API cheatsheet](API-CHEATSHEET.md)

This adds to the [first integration](GettingStarted.md). Start from what you see
in the compiler, a status or the transport's reply, and check the contract below.

## Navigation

- [What is ready to use, and what does my application add?](#what-is-ready-to-use-and-what-does-my-application-add)
- [telemetry/Telemetry.hpp or boost/pfr.hpp is not found](#telemetrytelemetryhpp-or-boostpfrhpp-is-not-found)
- [The compiler says there is no span / concepts / consteval](#the-compiler-says-there-is-no-span--concepts--consteval)
- [The linker does not find readFieldEncoded / callServiceEncoded](#the-linker-does-not-find-readfieldencoded--callserviceencoded)
- [field() or command() gives a long template diagnostic](#field-or-command-gives-a-long-template-diagnostic)
- [A large Model hits a compiler depth or memory limit](#a-large-model-hits-a-compiler-depth-or-memory-limit)
- [Why can a Command not take two arguments?](#why-can-a-command-not-take-two-arguments)
- [The UI sends a double and the setter takes a float](#the-ui-sends-a-double-and-the-setter-takes-a-float)
- [readAs<T>(id) returns an empty result](#readastid-returns-an-empty-result)
- [Why do equal IDs work in different families?](#why-do-equal-ids-work-in-different-families)
- [WorkspaceTooSmall or BufferTooSmall](#workspacetoosmall-or-buffertoosmall)
- [Why is a packed struct or a memory dump not serialized?](#why-is-a-packed-struct-or-a-memory-dump-not-serialized)
- [Can I add a string, a vector, a pointer, any class?](#can-i-add-a-string-a-vector-a-pointer-any-class)
- [Does field() take unit, default or limits arguments?](#does-field-take-unit-default-or-limits-arguments)
- [The callback returned Busy / InvalidValue, and dispatch is Ok](#the-callback-returned-busy--invalidvalue-and-dispatch-is-ok)
- [I added /settings.bin. Where was it created on Flash?](#i-added-settingsbin-where-was-it-created-on-flash)
- [Is BytesFile writable, or does the telemetry ValuesFile take a WRITE?](#is-bytesfile-writable-or-does-the-telemetry-valuesfile-take-a-write)
- [Why a u64 cursor when the ID is u32?](#why-a-u64-cursor-when-the-id-is-u32)
- [TCP or UART delivered half a packet, or several at once](#tcp-or-uart-delivered-half-a-packet-or-several-at-once)
- [Will a Command run twice after a retry?](#will-a-command-run-twice-after-a-retry)
- [Another task changes the data during encode](#another-task-changes-the-data-during-encode)
- [What to read next?](#what-to-read-next)

## What is ready to use, and what does my application add?

Ready: native Field, Command and Service declarations, tables, catalogs, the
Model, the type registry, the codec, bounded encoded operations, slots, the
generic resource filesystem and protocol, the Descriptor and Values providers,
and the device server `tcp::DeviceServer` for a TCP stream or COBS frames. The
complete host examples and the ARM compile, link and codegen checks run in CI.

Your application provides the device's methods, the application's rules, a
storage provider for its files, the transport's sockets or UART,
connection state and synchronization. Binding a getter to telemetry does not
start an ADC, a task or a TCP server.

The evidence for a particular revision is in
[CI](https://github.com/shpegun60/telemetry-sdk/actions/workflows/ci.yml),
the [qualification](../qualification/StructuredTelemetryV3FinalQualification.md) and the
[image evidence](../../tests/resources/evidence/README.md). Hardware reports
carry their own source identities. A connected instrument with your callbacks
has to be checked in your integration.

## telemetry/Telemetry.hpp or boost/pfr.hpp is not found

| Missing include | What to add to the include paths |
| --- | --- |
| `telemetry/Telemetry.hpp` | `lib`, not `lib/telemetry` |
| `boost/pfr.hpp` | `lib/boost_pfr/include` |
| `magic_enum.hpp` | `lib/magic_enum` |
| `resource/Resource.hpp` | `lib` |

The paths are relative to your build project, not to this document. For a project
without CMake take the generated [list](../ManualIntegration.md). When you compile by hand, run the complete command
from [GettingStarted](GettingStarted.md) to check the paths apart from the
IDE's integration.

## A large Model hits a compiler depth or memory limit

First tell apart the number of endpoints, root occurrences and unique exact
types. The current tables and catalogs reduce repeated roots through
`RegistryRootTypes` before the Model's registry is built; the positional
`RootTypes` keeps every endpoint. One large local table still makes one large
`std::tuple`. Split tables by module, reuse an exact DTO for a shared contract,
and do not include the whole application Model in every runtime consumer.

The comparison and reproducible commands are in [Scalability](../Scalability.md).
An explicit compiler budget override is a separate, measured decision that does
not remove the need for compiler memory and time or Flash and RAM. Do not raise
numbers without the exact diagnostic. For the pinned C++20 PFR, aggregate201
already exceeds the backend's capacity200 although the normalized
`maxStructMembers` is 256; a compiler-depth override is not the fix there.
Split the DTO into ordinary nested aggregates.

## The compiler says there is no span / concepts / consteval

Check the language mode, **C++20 in every translation unit**, the library's
`.cpp` files included. A modern compiler in C++17 mode rejects this API too.
CMake sets C++20 itself; your own build has to set it.

## The linker does not find readFieldEncoded / callServiceEncoded

Add `lib/telemetry/model/Adapter.cpp` and `lib/telemetry/abi/StructuredAbi.cpp`.
They must be built with the same compiler, ABI options and
`TELEMETRY_STRUCTURED_LOCAL_BYTES` as the application's modules. Do not replace
an ABI symbol with a long template tag by an empty function of your own: it may
point at different settings between modules.

For a missing `resource::protocol::process` add
`lib/resource/protocol/Protocol.cpp`; for a live Values provider,
`lib/integration/telemetry/v3/detail/Values.cpp`. A device on
`tcp::DeviceServer` built without CMake avoids this list: add the one source
`lib/telemetry/DeviceSources.cpp`.

## field() or command() gives a long template diagnostic

Read the first `static_assert` or constraint message. Then compare the
callback's signature:

| Check | The right form |
| --- | --- |
| Getter | `T()` or `const T&()` |
| Setter | `WriteResult(T)` / `WriteResult(const T&)`, or `void` for always Applied |
| Command | `CommandResult()` / `CommandResult(Request)` / `CommandResult(const Request&)`, or `void` for always Executed |
| Service | 0 or 1 aggregate Request; an aggregate or void Response, or a supported Service result wrapper |
| `noexcept` | On each of them where exceptions are on, unless `TELEMETRY_REQUIRE_NOEXCEPT` is 0 ([why](NativeApi.md#noexcept-and-exceptions)) |
| Owner | A live object lvalue; `OwnerSlot<T>` for an explicit rebind |
| Request | One supported aggregate, not a list of numbers and not a raw pointer |

A setter does not take another canonical type just because two numbers convert.
For example, `float getter()` has a setter taking `float` or `const float&`. A
conversion of the user's value is added at the level of `writeAs`, not through
an incompatible binding signature.

Do not pass a temporary owner or a capturing callable to a borrowed binding.
Make a named object that lives long enough, or an owning `DelegateSlot`. The
forms the library rejects are in the [Native API](NativeApi.md).

## Why can a Command not take two arguments?

In the current API a Command has zero or one aggregate Request. Write:

```cpp
struct ConfigureRequest {
    float voltage;
    bool enabled;
};

telemetry::CommandResult configure(const ConfigureRequest& request) noexcept;
```

The call receives one `ConfigureRequest`. The declaration above has no
implementation; your application implements it. Telemetry reflection lays the
request's members out for the codec and the descriptor itself. A scalar
argument without a struct is a question for the protocol review (PR-1).

## The UI sends a double and the setter takes a float

For a numeric Field use the runtime `model.fields().writeAs(id, valueFromUi)`
with an ID from a handle (`gain.id`) or a packet. The value is checked before
the conversion; a refusal does not run the setter. A Qt host writes a
`QVariant` through `ConnectionSession::endpoint(path).write(value)`, which
checks the range and wholeness of a number, an enum's name and a struct's
members before anything is sent.

A Command or Service needs its exact Request. Assemble it in your UI or
application adapter and check the application's rules. The runtime Command
`call(id, request)` and Service `call<Response>(id, request)` /
`callBorrowed<Response>(id, request)` are supported but make no numeric or
structural Request conversions. Their contract is in the
[flat runtime API](FlatNative.md). When the data already arrives in the
canonical wire form, use the encoded operations.

## `readAs<T>(id)` returns an empty result

Check each on its own:

1. The ID belongs to **Fields**, not to Commands, Services or a file table.
2. The group and entry exist; `fields.index().find(id)` returns the endpoint.
3. `T` is numeric and allows a checked conversion, or is the exact structural type.
4. The getter or slot is available, and the referenced owner is alive.

An empty `optional` alone does not tell these reasons apart. For transport
diagnostics check the encoded `dispatch`; for application diagnostics you can
check the index and the slot's availability first. Do not replace an empty read
with 0 when zero means a real measurement.

## Why do equal IDs work in different families?

Fields, Commands and Services have independent packed ID spaces. The operation
decides the family; the ID decides the group and entry inside it. `0` can be a
valid Field, Command and Service at once. A FileIndex is separate too - the
provider's position in the filesystem. A write by file index does not become a
Field write.

## WorkspaceTooSmall or BufferTooSmall

| Status | What to enlarge or check |
| --- | --- |
| `DispatchStatus::WorkspaceTooSmall` | The caller's scratch; for one Model operation the bound is `model.maxScratch()` |
| `DispatchStatus::BufferTooSmall` | The output span for the response or value; the canonical `wireSize<T>` is enough for an exact T |
| `resource::Status::BufferTooSmall` | The READ or LIST buffer, counting a whole token or path and the protocol header |

The 32 B local budget is the encoded endpoint's storage policy, not a packet
size. A small local endpoint can work with an empty Workspace; a large Request
or an owning result needs one. `model.maxScratch()` is not a receive buffer size
and not the size of a Response on the wire. `ts::WorkspaceStorage<model.maxScratch()>`
owns correctly aligned bytes for it.

Use one Workspace for serialized synchronous operations. Parallel calls need
separate buffers and Workspaces or an outside lock. The backing bytes must
outlive the Workspace and every active lease.

## Why is a packed struct or a memory dump not serialized?

The codec works with ordinary C++ members and carries canonical little-endian
values without native padding. A packed member's address may not suit an
ordinary reference; such a type is not a supported reflected DTO.

Convert an outside packed packet to an ordinary aligned aggregate, then pass it
to telemetry. For a ready raw binary file you do not need to lay out into
telemetry types, a `resource::BytesFile` does.

## Can I add a string, a vector, a pointer, any class?

The wire type model is limited to bool, the supported numbers, enums, fixed
arrays, ordinary aggregates and void where it fits. `std::string`,
`std::vector`, a raw pointer and an arbitrary private class do not become a
wire payload by themselves. An application class can own the methods; its
response and request must be supported DTOs. For a file format of your own,
write a provider that works with bytes. The whole list of limits is in the
[Native API](NativeApi.md).

## Does field() take unit, default or limits arguments?

Not arguments, but options after the binding:
`ts::field("Rate", rate).range(100, 10000).unit("Hz").defaultValue(1000)`. For a
struct's members and a Command's or Service's arguments,
`TypeReflection<T>::limits` sets them ([Value limits](ValueLimits.md)). In the
descriptor they are only a hint to the client: the setter, Command or Service
still checks the application's bound. `ts::setting<100, 10000>("Rate", rate)`, or
`ts::setting<100, 10000, &Adc::rate, &Adc::setRate>("Rate", adc)` for a class, does
both: it shows the range and refuses what is outside. Persistence is the application's
storage. The technical `telemetry::Limits` bound the type model's complexity
and size, not an acceptable voltage or current.

## The callback returned Busy / InvalidValue, and dispatch is Ok

These are two levels. `dispatch == Ok` means the library's operation reached
the endpoint's result. `endpointStatus` says whether the application applied
the value or performed the action. Check both; do not show "success" when the
setter returned `Busy` or `InvalidValue`.

A read-only Field may return `WriteResult::ReadOnly` without running the
setter. An encoded read has a dispatch and a byte count, no setter status. A
Service's payload exists only with a successful Service result. Send exactly
the committed `written` bytes, not the whole response array.

## I added /settings.bin. Where was it created on Flash?

`file("/settings.bin", provider)` registers a path and callbacks. It creates no
storage and no file in FatFs. The state is the provider's: a RAM array, a Flash
backend, a logger or a serializer. The filesystem keeps descriptors and routes
by index; the path stays a flat name.

For constant read-only bytes use `BytesFile`. For a writable file implement
`size()` and `write()`; for reading, `read()`. Both report progress and a
cursor; a partial transfer continues from the returned `next`, not necessarily
from `cursor + count`.

## Is BytesFile writable, or does the telemetry ValuesFile take a WRITE?

No. `BytesFile`, DescriptorFile and ValuesFile are read-only providers.
`FileView::writable()` shows the provider's declared capability; `stat()`
returns the flags too. To change a Field use `writeFieldEncoded` or the native
`write/writeAs`, and for a settings file of your own a writable provider.

## Why a u64 cursor when the ID is u32?

They are different things. A FileIndex or PackedId chooses an entry. A cursor
is the opaque state of continuing a read or write. A byte provider may use an
offset; a serializer may encode its state, a logger a sequence. The generic
resource core does not turn a cursor into a byte offset and does not substitute
the cursor the provider returned.

## TCP or UART delivered half a packet, or several at once

Add application framing before the library's processor. The receiver gathers
data in a bounded buffer, separates complete packets and calls the processor
once for each. On a disconnect or lost framing its state is cleared by the
transport's rules. `tcp::DeviceServer` does this for a TCP stream
(`receive()`, which reports how much it took) and takes whole COBS frames on a
UART (`receiveFrame()`). The ready example and its framing format are in the
[transport walkthrough](TransportWalkthrough.md).

## Will a Command run twice after a retry?

A Command may run again if you hand the packet to the processor again. The
callback may refuse or handle repeats itself; the library keeps no dedupe or
exactly-once state. Request correlation and the retry policy belong to the
transport and the application. Mind this especially for commands with side
effects. The SDK's hosts do not retry device work unless you choose the
`RetryingEncodedBackend`, which says it may run an endpoint again.

## Another task changes the data during encode

Serialize access, return a coherent snapshot by value, or give a stable
borrowed object under a lock that covers the whole encode. A lock held only
during the getter does not protect a borrowed reference after it returns.
Separate atomic members do not make a coherent multi-field snapshot. Practical
options, and which calls may run in an interrupt, are in
[ApplicationIntegration](ApplicationIntegration.md).

## What to read next?

| Need | Document |
| --- | --- |
| Repeat the first working integration | [GettingStarted](GettingStarted.md) |
| Methods, business logic, slots, lifetime, concurrency | [ApplicationIntegration](ApplicationIntegration.md) |
| Received chunks to an operation and a reply, files | [TransportWalkthrough](TransportWalkthrough.md) |
| The exact API signatures and every supported binding form | [NativeApi](NativeApi.md) |
| The resource wire contract and the provider API | [TransportAndResources](TransportAndResources.md) |
