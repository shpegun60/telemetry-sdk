# Model: the group tree and structural types

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.

[Guide](README.md) · [API Overview](APIOverview.md) · [Tables and catalogs](../TablesAndCatalogs.md) ·
[Codec and Workspace](CodecAndWorkspace.md) · [Descriptor and Values](DescriptorAndValues.md)

`Model` assembles a tree of groups with Fields, Commands and Services and derives
one `TypeRegistry` from their C++ types. It provides runtime indexes, shared
TypeIds and buffer and scratch bounds for encoded operations. The device's values
stay in the application's owners; the model borrows the catalogs, and the registry
describes only the structure of the types.

This is the canonical page for building a Model, for reflection and type
metadata, and for [encoded access](#encoded-api-a-catalog-index-or-a-modelview). For
local native access to one local table no Model is created. The standalone Codec
and the generic Resource are independent scenarios.

**One form - a tree of groups.** `ts::group(name, items...)` and
`Model{branches...}` describe the device, and paths and handles address the
endpoints ([below](#group-tree-a-model-from-branch-files)). This is the only way: the
flat `Model{fields, commands, services}`, the catalog tables, the public `makeId`
and typed access by ID are gone ([migration](../StructuredTelemetryV3MigrationGuide.md#one-way-the-group-tree-paths-and-handles)). The catalog engine under the
tree is internal ([Tables and catalogs](../TablesAndCatalogs.md)).

The current implementation is in [GroupTree.hpp](../../lib/telemetry/model/GroupTree.hpp),
[TreePath.hpp](../../lib/telemetry/model/TreePath.hpp), [Model.hpp](../../lib/telemetry/model/Model.hpp),
[Registry.hpp](../../lib/telemetry/type/Registry.hpp) and
[Descriptor.hpp](../../lib/telemetry/type/Descriptor.hpp). This page describes the
existing C++20 API.

<a id="навігація"></a>

## Navigation

- [Group tree: a model from branch files](#group-tree-a-model-from-branch-files)
- [Roles of the objects](#roles-of-the-objects)
- [Model API](#model-api)
- [Typed access and runtime access](#typed-access-and-runtime-access)
- [Encoded API: a catalog index or a ModelView](#encoded-api-a-catalog-index-or-a-modelview)
- [Encoded results and the order of checks](#encoded-results-and-the-order-of-checks)
- [Headers, compiled sources and ABI](#headers-compiled-sources-and-abi)
- [ModelView](#modelview)
- [TypeRegistry and TypeDescriptor](#typeregistry-and-typedescriptor)
- [Positional roots and registry roots](#positional-roots-and-registry-roots)
- [Reflection and the payload shape](#reflection-and-the-payload-shape)
- [The order of IDs and declaration changes](#the-order-of-ids-and-declaration-changes)
- [Limits and empty categories](#limits-and-empty-categories)
- [Lifetime, synchronization and ABI](#lifetime-synchronization-and-abi)

<a id="group-tree-модель-із-файлів-гілок"></a>

## Group tree: a model from branch files

A device with many subsystems describes each in its own branch file: one
expression with no tables and no IDs. The branches are mounted into one Model.
`ts::group(name, items...)` accepts subgroups, Fields, Commands and Services in
any mixture; a group may be empty and may mount another branch. A complete example
of such a layout, with classes that know nothing about telemetry, is
[group_tree](../../examples/group_tree/README.md).

```cpp
// adc/AdcTelemetry.hpp - Adc.hpp itself knows nothing about telemetry
inline constexpr auto branch = ts::group("adc",
    ts::group("channel1", ts::field<&Adc::gain<0>, &Adc::setGain<0>>("Gain", instance)),
    ts::group("channel2", ts::field<&Adc::gain<1>, &Adc::setGain<1>>("Gain", instance)),
    ts::field<&Adc::config, &Adc::setConfig>("Config", instance),   // type adc::Config
    ts::command<&Adc::reset>("Reset", instance),
    ts::service<&Adc::calibrate>("Calibrate", instance));

// Telemetry.hpp - the single point of composition
inline constexpr telemetry::Model model{adc::tlm::branch, metrology::tlm::branch};
inline constexpr telemetry::descriptor::Descriptor descriptor{model};   // v3.1, GroupTree

// Named handles: the path is checked here, once.
inline constexpr auto gain1 = telemetry::endpoint<model, "adc/channel1/Gain">;
inline constexpr auto rate = telemetry::endpoint<model, "adc/Config.rateHz">; // read only
inline constexpr auto reset = telemetry::endpoint<model, "adc/Reset">;
inline constexpr auto calibrate = telemetry::endpoint<model, "adc/Calibrate">;

gain1.read();                            // std::optional<float>
gain1.write(2.5f);                       // WriteResult
rate.read();                             // std::optional<std::uint16_t>
reset.call();                            // CommandResult
calibrate.call(adc::Reference{1.25f});   // ServiceResult<adc::Offset>
```

- The tree is expanded in pre-order at compile time: a group, then its subgroups
  in declaration order. A group's position is the group part of every PackedId in
  all three families (`adc` 0, `adc/channel1` 1, ...); entries keep declaration
  order inside their family. Every family has the usual catalog array, now with
  one row per group, empty where the group has no such family. Dispatch stays O(1)
  through the unchanged `ModelView`, and the structured ABI revision stays 6.
- The Model owns the tables of every group and the three internal catalogs; it
  cannot be copied or moved. `model.fields()`, `commands()` and `services()` give
  runtime-ID access and traversal ([below](#typed-access-and-runtime-access)).
- Names in the tree are path segments: without `/`, `.`, `[`, `]` and `\`, and
  unique among everything a group contains (subgroups and the endpoints of all
  three families). Breaking any rule is a build error in the `ts::group` that
  breaks it. The ceilings are set by the descriptor profile: `maxGroupDepth` 8
  levels, `maxNameBytes` 64, `maxPathBytes` 256.

<a id="шлях-до-endpoint"></a>

### The path to an endpoint

One notation for a path serves everyone: groups and the endpoint joined by `/`,
then `.member` and `[i]` if needed: `adc/channel1/Gain`, `adc/Config.rateHz`,
`adc/Status.raw[1]`, `metrology/Config`. A group string has no trailing `/`. The
same text is accepted by the keys of Dynamic clients,
`RuntimeSchema::findEndpoint(path)`, the generator's `inspect` and the device's
compile-time access below. In the tree the names contain no special characters, so
a path is unambiguous; a flat descriptor keeps any UTF-8 in names, and the host
escapes such characters in a path with `\`.

### Named handles

`telemetry::endpoint<model, "path">` resolves the path once, where the handle is
declared, and then works through a dot: `gain1.read()`, `gain1.write(2.5f)`,
`reset.call()`. The Model has to be `constexpr` with static storage, so handles
are declared after it, in the composition file; the branch file does not know the
model.

| Handle member | Meaning |
| --- | --- |
| `id` | The endpoint's `PackedId`, the same as `idOf<model, path>()` gives |
| `kind` | `reflection::EndpointKind::Field`, `Command` or `Service` |
| `member` | `true` for a handle of a member or element of a Field |
| `Value` | The type `read()` selects: the whole Field or a member; `void` for a Command or Service |
| `Definition` | The concrete `FieldDefinition`, `CommandDefinition` or `ServiceDefinition` with its `Value`, `Request`, `Response` |
| `read()` | Field: the same as `read<model, path>()` |
| `write(value)` | Only a whole Field; the value type is checked as in `write<model, path>()` |
| `call(args...)` | A Command or Service with their native arguments |

- A path that names nothing, names a group, a member of a non-struct or an element
  beyond an array is a build error in the handle's declaration line; the trace
  shows the path as `EndpointPath<N>{"..."}`.
- A handle is an empty object: the PackedId and the value type are part of its
  type. A call compiles to the same code as `read<model, path>()` and the engine's
  internal typed access by ID, and the path text does not reach the image. The
  [group-tree suite](../../tests/structured/group_tree/README.md) compares the ARM
  code of all three forms.
- A member handle (`"adc/Config.rateHz"`) only reads: the getter runs for the
  whole Field and the chosen part is returned in a `std::optional`. `write()` on
  it is a build error, because a member write would be a hidden read-modify-write,
  while the wire writes whole Fields. `read()` on a Command, `write()` on a
  Command or Service and `call()` on a Field are likewise build errors with an
  explanation.
- A Field without a setter accepts `write()` and returns `WriteResult::ReadOnly`,
  as `write<model, path>()` does.

<a id="вільні-функції-шляху"></a>

### Free path functions

For a one-off access without a handle the free functions remain, with the same
path:

```cpp
const auto gain = telemetry::read<model, "adc/channel1/Gain">();        // std::optional<float>
const auto rate = telemetry::read<model, "adc/Config.rateHz">();        // a member of a Field
const auto status = telemetry::write<model, "adc/channel2/Gain">(2.5f); // whole Fields only
const auto reset = telemetry::call<model, "adc/Reset">();               // a Command or a Service
static_assert(model.idOf<"adc/channel1/Gain">() == 0x00010000u); // group 1, position 0
```

- `read<>` accepts a Field, its member or an element: it runs the getter of the
  whole Field and returns the chosen part in a `std::optional`, adding neither
  strings nor tables to the image. `write<>` accepts whole Fields, `call<>`
  Commands and Services.
- C++20 cannot read an object's names inside its own member function at compile
  time, so the Model is a template argument in `read`, `write`, `call`, `idOf` and
  `endpoint`; `model.idOf<"...">()` is the only member form, a consteval call on a
  constexpr model.
- There is no public `makeId` and no typed access by a compile-time ID: the ID of
  a known endpoint is given by `idOf<model, path>()` or `handle.id`. An ID is a
  position in one descriptor; a client keeps it together with the fingerprint
  ([WireV3: PackedId](../WireV3.md#packedid)).

<a id="імена-типів-у-дереві"></a>

### Type names in the tree

Every enum and struct gets a name automatically: the nearest scope and the type's
own name. So two `Config`s from different branches become `adc::Config` and
`metrology::Config`, without a single line in the branch files. An override
through `TypeReflection` is written in the file of the branch that owns the type,
before its group expression. The rules, the override and turning names off are in
[Fields: type names in the descriptor](Fields.md#8-імена-типів-у-descriptor).

<a id="ті-самі-шляхи-в-клієнтах"></a>

### The same paths in the clients

The Static C++ client (`device.read<"adc/Config">(cb)`, `device.adc.Config`),
TS/JS (`await device.read('adc/Config')`) and the Dynamic client
(`client.endpoint("adc/Config")`) accept the same path:
[one operation in four places](APIOverview.md#одна-операція-в-чотирьох-місцях).

<a id="ролі-обєктів"></a>

## Roles of the objects

| Object | What it holds | What it is for |
| --- | --- | --- |
| Application owner / callable / slot | Application state or a callback target | Run a getter, setter, Command or Service |
| `FieldDefinition`, `CommandDefinition`, `ServiceDefinition` | A name and a native binding | Keep the exact C++ signature and target |
| `ts::group(name, items...)` | The group name, definitions and subgroups | A branch of the tree; the path `group/.../endpoint` |
| `Model{branches...}` | The expanded tree: the tables of every group, three internal catalogs and the `Registry` type | Match all endpoint types and runtime families; paths and handles |
| `endpoint<model, "path">` | The PackedId, the family and the value type in the handle's type | Native `read()`, `write()`, `call()` without path text in the image |
| `model.fields()`, `commands()`, `services()` | Borrowed access to the model's catalogs | Runtime-ID access (`visit`, `readAs<T>(id)`, `writeAs(id, v)`, `call(id)`, `call<Reply>(id)`, `callRaw`) and traversal |
| Local table (`FieldTable`, ...) | Its own definitions and derived runtime entries without a Model | Typed position access and checked runtime selection |
| `ModelView` | Borrowed runtime indexes and parallel TypeId catalogs | Pass the whole model to a compiled adapter or provider |
| `TypeRegistry` | Static descriptors of the exact C++ types | Assign TypeIds and describe type dependencies |
| `reflection` | Member, enum and callable facts | Check the payload shape and build structural metadata |
| Codec | The canonical bytes of a particular native payload | Encode or decode into an existing object / a scoped Workspace object |

```mermaid
flowchart TD
    O[Application state and callbacks] --> D[Native endpoint definitions]
    D --> G[ts::group branches]
    G --> M[Model owns group tables and internal catalogs]
    M --> N[Native access by path and handle]
    M --> I[Family runtime indexes]
    I --> E[Checked encoded calls]
    M --> R[One static TypeRegistry]
    M --> V[ModelView]
    V --> E
    V --> P[Descriptor and Values providers]
    F[Reflection facts] --> R
    F --> K[Canonical codec]
    K --> E
    A[Independent supported C++ DTO] --> K
```

In the tree a native call goes through a handle or the free path functions:
`ts::endpoint<model, path>`, `ts::read/write/call<model, path>()`. The `Model`
itself has no member `read<...>()`, `write<...>()` or `call<...>()`, because C++20
cannot take a constexpr model from its own `this`; `model.idOf<"...">()` is the
only member form.

| Scenario | Minimum objects needed |
| --- | --- |
| Native access by path | An application owner or binding, `ts::group` and a constexpr `Model` with static storage |
| Native runtime ID | A constexpr `Model`; `model.fields()`, `commands()` or `services()` |
| Native local position | An application owner or binding and a local table, no Model |
| Compiled encoded adapter | A coherent `ModelView`, wire buffers and a Workspace; the usual way to create a view is `model.view()` |
| Standalone Codec | A supported native T and bytes; a Workspace only for a new-object decode |
| Generic Resource | Paths, providers and a filesystem; telemetry tables and a Model are not needed |

<a id="positional-roots-і-registry-roots"></a>

## Positional roots and registry roots

Tables and catalogs have two different compile-time lists:

`RootTypes` and `RegistryRootTypes` are public metadata contracts meant for
authors of adapters and compile-time checks. For reading, writing and calls use
paths and handles; for type information use `model.types()` and
`Model::typeId<T>()`. `RegistryRootTypes` does not define endpoint IDs, the number
of rows or the application's business logic.

| Alias | Order and count | Consumer |
| --- | --- | --- |
| `RootTypes` | All declared roots; repeats are kept | Positional metadata, the number of Field tokens in `ValuesFile` |
| `RegistryRootTypes` | Unique normalized C++ types; the first occurrence is kept | Building `Model::Registry` |

A Field has one value root, a Command one request root, a Service a pair of
request and response roots in the order `Request0, Response0, Request1,
Response1, ...`. `Void` also stays in the positional list. In a catalog the lists
go in group order, and inside groups in the order the endpoints are declared.

For example, 100 Fields of one type have `RootTypes::size == 100` and
`RegistryRootTypes::size == 1`. Values keeps all 100 values and 100 tokens plus
EOF; the Registry describes the shared type once. The number of endpoints, packed
IDs and positional TypeId arrays is not reduced by the deduplication.

Deduplication is done in the local table, then across tables in the catalog. The
`Model` hands the Registry these reduced lists in the order Fields → Commands →
Services. As before, the Registry adds dependencies before the container type; an
identical wire shape does not merge different C++ types. So TypeIds, the canonical
descriptor bytes and the fingerprint do not change from the reduction of repeated
roots alone.

A catalog-like adapter with the former `RootTypes` and no `RegistryRootTypes` is
also accepted: the Model derives the unique registry roots from its positional
list. For an adapter with its own `RegistryRootTypes` this alias has to follow the
same order of first occurrence; it cannot hide endpoint types.

This is an optimization of template computation. It does not change runtime entry
layouts, the storage budget or indexed dispatch, and does not guarantee a
byte-identical ELF: the particular specialization of `Model::Registry` and its
symbol names may change. For large projects see the measurements and the separate
compiler ceilings in [Scalability](../Scalability.md). A direct
`TypeRegistry<Roots...>` still accepts the list the user passed; the hierarchical
reduction concerns tables, catalogs and the Model.

## Model API

| Call | Result / action |
| --- | --- |
| `Model{branches...}` | Expands the `ts::group` branches at compile time and owns their tables; not copyable or movable |
| `model.idOf<"path">()` | A `consteval PackedId` of the endpoint by path; a wrong path gives a compile error |
| `model.fields()`, `model.commands()`, `model.services()` | Runtime-ID access and traversal: `visit(id, visitor)`, `readAs<T>(id)`, `writeAs(id, value)`, `call(id[, request])`, `call<Reply>(id[, request])`, `callRaw`, `forEach` |
| `Model::Registry` | The type of the full registry, derived from the roots of the three families |
| `model.types()` | A `TypeRegistryView` of the immutable type metadata; the method is also available statically |
| `model.typeId<T>()` | A `consteval TypeId` of the exact normalized C++ type; a missing type gives a compile error |
| `model.fieldIndex()` | A borrowed `FieldIndex` of the runtime rows |
| `model.commandIndex()` | A borrowed `CommandIndex` of the runtime rows |
| `model.serviceIndex()` | A borrowed `ServiceIndex` of the runtime rows |
| `model.view()` | A full `ModelView` with the indexes and the matching TypeId catalogs |
| `model.maxFieldScratch()` | The maximum read/write scratch among the Fields |
| `model.maxCommandScratch()` | The maximum request scratch among the Commands |
| `model.maxServiceScratch()` | The maximum simultaneous request/result scratch among the Services |
| `model.maxScratch()` | The maximum of the previous three bounds for one encoded operation |
| `model.maxFieldWireSize()` | The largest Field payload in canonical bytes |
| `model.maxCommandRequestWireSize()` | The largest Command request in canonical bytes; a no-request has 0 |
| `model.maxServiceRequestWireSize()` | The largest Service request in canonical bytes; a no-request has 0 |
| `model.maxServiceResponseWireSize()` | The largest Service response payload in canonical bytes |

`maxScratch()` includes a margin for aligning the byte span. It is sufficient for
one operation per Workspace with no active outer leases. Nested calls need the sum
of all the leases alive at once, or separate Workspaces. The bound does not
describe the callback's stack, compiler spills or transport packet headers.

The wire maxima are `constexpr` and count only canonical payload bytes, without
native padding and framing. An empty family, or only no-request endpoints, gives 0
for the matching request bound.

<a id="typed-access-і-runtime-access"></a>

## Typed access and runtime access

| Path | Example | What is checked |
| --- | --- | --- |
| A handle or a path | `gain1.read()`, `ts::read<model, "adc/Config.rateHz">()`, `ts::call<model, "adc/Reset">()` | The path, the family, the value type and the arguments at compile time |
| Local typed Field | `localFields.read<0>()`, `localFields.write<0>(next)` | The position and the exact native type at compile time |
| Runtime conversion | `model.fields().readAs<Config>(id)`, `model.fields().writeAs(id, next)` | The original integer width, bounds, the exact structural type or a checked numeric conversion |
| Runtime Command and Service | `model.commands().call(id)`, `model.services().call<Response>(id, request)` | Bounds and the request shape; a flat outcome ([FlatNative](FlatNative.md)) |
| Runtime typed selection | `model.fields().visit(id, visitor)` | The original integer width and the catalog bounds before the borrowed definition callback |
| Runtime erased operation | `model.fieldIndex().readEncoded(id, output, workspace)` | The ID, the wire capacity and the scratch rules |
| Compiled erased operation | `ts::readFieldEncoded(model.view(), id, output, workspace)` | The same rules plus the exact ABI tag in the linked symbol |

For runtime Field conversions `model.fields()` has `readAs<To>(id)` and
`writeAs(id, value)`. A mismatched structural type does not call the getter or
setter: a read returns `nullopt`, a write `InvalidValue`. A runtime numeric
conversion finishes before the application mutates anything. The full signatures
and the ordering of the template arguments are in [Fields](Fields.md) and
[TablesAndCatalogs](../TablesAndCatalogs.md).

`forEach` and `visit` borrow definitions; they do not materialize endpoint values
automatically. `visit` returns the selection `bool`: `true` means the visitor
received a definition. The visitor's return value and the status of a particular
endpoint do not determine this `bool`.

The exact encoded calls and their results are described in the next section.
The native methods and conversions are in the [Native API](NativeApi.md),
[Fields](Fields.md), [Commands](Commands.md) and [Services](Services.md).

<a id="encoded-api-catalog-index-або-modelview"></a>

## Encoded API: a catalog index or a ModelView

Encoded access works with a runtime endpoint ID and the canonical payload bytes.
The callback stays the same as in the native definition; there is no second
endpoint implementation and no separate runtime `EncodedApi` object. Framing, the
operation envelope, correlation and delivery are decided by the application.

<a id="a-runtime-indexes-моделі"></a>

### A. The model's runtime indexes

`model.fieldIndex()`, `commandIndex()` and `serviceIndex()` (and also
`model.view().fields`, `.commands`, `.services`) are copyable borrowed views:

| Runtime view | Checked methods |
| --- | --- |
| `FieldIndex` | `readEncoded(id, output, workspace)`, `writeEncoded(id, input, workspace)` |
| `CommandIndex` | `executeEncoded(id, input, workspace)` |
| `ServiceIndex` | `callEncoded(id, input, output, workspace)` |

The index methods accept an integral ID and check the original width before
narrowing. A negative ID, one wider than `PackedId`, or an absent group or entry
gives `NotFound`. The lookup itself is bounds checks and direct indexing; there is
no walk over names. A group and an entry are two zero-based 16-bit positions. The
families have separate ID spaces. A TypeId describes a type and is not used to
select an endpoint. For checked encoded access to one row of a local table without
a Model there are `localFields[position].readEncoded(...)` / `writeEncoded(...)`,
`localCommands[position].executeEncoded(...)` and
`localServices[position].callEncoded(...)`; the caller first ensures
`position < localTable.size()`, because `operator[]` does not check bounds.

<a id="b-modelview-і-compiled-adapter"></a>

### B. ModelView and the compiled adapter

If the transport or module has a full `ModelView`, use the four public functions
from [Adapter.hpp](../../lib/telemetry/model/Adapter.hpp):

| Function | Result |
| --- | --- |
| `readFieldEncoded(ModelView, PackedId, span<byte> output, Workspace&)` | `EncodedReadResult` |
| `writeFieldEncoded(ModelView, PackedId, span<const byte> input, Workspace&)` | `EncodedWriteResult` |
| `executeCommandEncoded(ModelView, PackedId, span<const byte> input, Workspace&)` | `EncodedCommandResult` |
| `callServiceEncoded(ModelView, PackedId, span<const byte> input, span<byte> output, Workspace&)` | `EncodedCallResult` |

```cpp
// Fragments: model, id and buffers are supplied by the caller.
auto read = ts::readFieldEncoded(model.view(), id, output, workspace);
auto write = ts::writeFieldEncoded(model.view(), id, input, workspace);
auto command = ts::executeCommandEncoded(model.view(), id, input, workspace);
auto service = ts::callServiceEncoded(model.view(), id, input, output, workspace);
```

These calls work with a payload span. Assembling a whole UART or TCP frame, the
connection state, request correlation and forming the transport response are done
by the application layer; see the [Transport walkthrough](TransportWalkthrough.md).

`ModelView` is passed by value but borrows the arrays. The usual way to get a
coherent view is `model.view()`. The free functions already accept a `PackedId`
(`u32`): before passing a wider transport number it has to be checked by hand, so
that an implicit narrowing does not select another endpoint. This differs from
the integral-template Index methods, which check the original width themselves.

<a id="encoded-результати-й-порядок-перевірок"></a>

## Encoded results and the order of checks

These C++ result structs are not wire headers. Their names, fields and types
differ:

| Result | Fields | How to check |
| --- | --- | --- |
| `EncodedReadResult` | `DispatchStatus dispatch`, `uint32_t written` | `dispatch == Ok`; the payload takes only the prefix `[0, written)`; there is no application status |
| `EncodedWriteResult` | `DispatchStatus dispatch`, `WriteResult endpointStatus` | The dispatch first, then the setter outcome; no `written` |
| `EncodedCommandResult` | `DispatchStatus dispatch`, `CommandResult endpointStatus` | The dispatch first, then the callback outcome; no `written` |
| `EncodedCallResult` | `DispatchStatus dispatch`, `ServiceStatus endpointStatus`, `uint32_t written` | The dispatch first, then the Service outcome and only the reported response prefix |

`endpointStatus` is meaningful only when `dispatch == Ok`. Its initialized success
value on a dispatch failure does not mean a successful callback. A Service refusal
may have `dispatch == Ok`, `endpointStatus == Busy` and `written == 0`. A
successful void Service also has `written == 0`, so the count alone does not
determine success.

| `DispatchStatus` | Meaning |
| --- | --- |
| `Ok` | Encoded dispatch finished; evaluate the application status, if there is one |
| `NotFound` | The integral ID is invalid or the selected group or entry is absent |
| `InvalidPayload` | A wrong exact input length, a bool representation or a forbidden overlap |
| `BufferTooSmall` | The output is smaller than the advertised successful wire payload |
| `WorkspaceTooSmall` | The required scratch or alignment reservation is unavailable |
| `Unavailable` | A compatible getter, setter or callback binding or slot is unavailable |
| `InternalError` | An unknown Field or Command application status or a broken internal invariant |

| Operation | Input length | Output capacity |
| --- | --- | --- |
| Field read | No input | Not less than `FieldEntry::wireBytes`; the rest of the span is not part of the reported payload |
| Writable Field write | Exactly `wireBytes` | No payload output |
| Command | Exactly `requestWireBytes`; a void request 0 | No payload output |
| Service | Exactly `requestWireBytes`; a void request 0 | Not less than `responseWireBytes`, even if the callback later refuses |

The order of refusals matters for transport diagnostics:

1. The index first selects the endpoint: `NotFound` before the span and scratch
   checks.
2. A write to a read-only Field returns `{Ok, ReadOnly}` before the input
   validation. A writable Field checks the exact input; a Field read checks the
   output capacity.
3. A Command checks the exact input. A Service checks the exact input, then the
   output capacity, then the required Workspace overlap and the remaining scratch
   capacity.
4. If the decoded object is leased, the reservation's capacity and alignment are
   checked before the bool validation. For a local object the representation is
   checked without a reservation. The validation finishes before the callback
   target is resolved and invoked.
5. An empty binding gives dispatch `Unavailable`. An engaged setter, Command or
   Service that itself returned `Unavailable` has dispatch `Ok` and application
   status `Unavailable`. An unknown numeric callback code of a Field or Command
   gives `InternalError`.
6. The actual response address of a borrowed read or Service is checked against the
   output payload prefix after the getter or callback. Such an overlap refusal does
   not roll back its side effects.

For scratch use `FieldEntry::readScratchBytes` / `writeScratchBytes`,
`CommandEntry::scratchBytes` and `ServiceEntry::scratchBytes`, or the Model
maxima. The declared capability and the requirements do not change with an empty
slot. The Model bound is sufficient for one operation on a fresh Workspace, not
for all the nested live objects.

The length and capacity checks run at the public checked boundary. The internal
thin thunks already know the exact extents and use the shared codec kernel without
a repeated standalone preflight. Do not call the raw operation pointers in the
entries as a public API. There is no heap; the local and Workspace storage policy
and the overlap rules have one canonical description in
[Codec and Workspace](CodecAndWorkspace.md#local-object-budget). A fully local
endpoint does not touch the Workspace, and the scratch used has to be disjoint
from the wire buffers. A Service's input and output may overlap, because the
Request is fully decoded before the response is written.

<a id="headers-compiled-sources-та-abi"></a>

## Headers, compiled sources and ABI

The simple public include is `<telemetry/Telemetry.hpp>`. The compiled API is
declared in `<telemetry/model/Adapter.hpp>`. C++20, `lib`, `lib/boost_pfr/include`
and `lib/magic_enum` are the build settings of the current reflection and type
backend.

| Access | Compiled source dependency |
| --- | --- |
| Runtime index / checked local entry | A header-defined operation; `Adapter.cpp` is not needed |
| The four ModelView functions | `lib/telemetry/model/Adapter.cpp`; the exact layout tag is part of the linked symbol |
| An explicit `requireStructuredAbi()` | `lib/telemetry/abi/StructuredAbi.cpp`, which defines the current specialization |

The `core` component in the standard compiled configuration adds both `.cpp` files
for convenience. This does not mean a direct index needs the compiled adapter, or
that every header-only TU automatically refers to the ABI guard. For your own
module boundary the guard is called once from live code the linker does not
remove; it is not added to every native or encoded hot call. The adapter's exact
tag automatically protects this compiled boundary. The revision, the layout and
the configuration macros have to match between modules; see
[Lifetime, synchronization and ABI](#lifetime-synchronization-and-abi).

The complete program of the compiled and transport path is
[Encoded.cpp](../../examples/user_guide/Encoded.cpp). The runtime-ID operations of
the same set of declarations are in [Native.cpp](../../examples/user_guide/Native.cpp).
The framing examples are in the [Transport walkthrough](TransportWalkthrough.md).

## ModelView

`ModelView` is a copyable erased view. It holds the runtime indexes and the TypeId
catalogs for the same rows. Create it through `model.view()` so that the arrays and
counts match each other. The public data members are also needed for exact ABI
layout checks; the library does not check the correctness of arbitrarily created
pointer and count pairs.

| API / member | Meaning |
| --- | --- |
| `types` | A `TypeRegistryView` of the immutable descriptors |
| `fields`, `commands`, `services` | The runtime indexes of the matching families |
| `fieldTypes` / `fieldCatalogCount` | The parallel Field value TypeId catalogs |
| `commandTypes` / `commandCatalogCount` | The parallel Command request TypeId catalogs |
| `serviceTypes` / `serviceCatalogCount` | The parallel request/response TypeId catalogs |
| `fieldTypeId(id)` | An `optional<TypeId>` for a Field value |
| `commandTypeId(id)` | An `optional<TypeId>` for a Command request; a no-request Command has Void |
| `serviceTypeIds(id)` | An `optional<ServiceTypePair>` for a Service's request/response |

A TypeId lookup accepts an integral packed ID, checks it before narrowing and
returns `nullopt` for unknown positions. Looking up metadata does not call an
application callback. A copy of `ModelView` borrows the same arrays and owners and
creates no snapshot of live state.

The runtime indexes also have `forEachEntry(visitor)` and
`forEachEntryWhile(visitor)`. They pass the packed ID, the group name and a
`const FieldEntry&`/`const CommandEntry&`/`const ServiceEntry&` in declaration
order; the callback needs no concrete table type. `forEachEntry` ignores the
result, and `forEachEntryWhile` requires exactly `bool`: false stops the walk and
returns false; a complete or empty walk returns true. These calls borrow rows and
run no endpoint callbacks.

<a id="typeregistry-і-typedescriptor"></a>

## TypeRegistry and TypeDescriptor

`TypeRegistry<Roots...>` can be used on its own. For metadata that travels with the
endpoints of a whole device use `Model::Registry`: a local table does not know all
the roots and cannot assign matching global TypeIds itself.

| Registry API | Result |
| --- | --- |
| `Registry::typeCount` | The number of descriptors, builtins included |
| `Registry::recordsBytes` | The total size of the wire type records for the descriptor |
| `Registry::typeId<T>()` | The compile-time position of the exact `remove_cvref_t<T>` |
| `Registry::descriptor<Id>()` | A reference to the descriptor; a wrong Id is refused at compile time |
| `Registry::view()` | A borrowed `TypeRegistryView` of the static arrays |
| `view.find(id)` | A pointer to the descriptor, or `nullptr` for an unknown TypeId |

`TypeRegistryView` has `data`, `count` and `recordsBytes`. `data` borrows an
immutable array of `count` descriptors; `recordsBytes` counts the type records, not
the whole Descriptor file with its header, catalogs and endpoint records. `find`
accepts an already typed `TypeId` (`uint32_t`); if an external number is wider,
check its range before converting it to this type.

The built-in positions have a fixed order:
`void`, `bool`, U8, S8, U16, S16, U32, S32, U64, S64, F32, F64.
The user's roots are added after them. An enum first adds its underlying type, an
array its element type, a struct its member types in declaration order, and then
the type itself is added. A repeated exact C++ type is added once. Two different
aggregate types with the same shape remain two registry entries.

```cpp
// Standalone metadata fragment; Config, Query and Response are declared above.
using Registry = ts::TypeRegistry<Config, Query, Response>;
constexpr auto configType = Registry::typeId<Config>();
constexpr const auto& descriptor = Registry::descriptor<configType>();
static_assert(descriptor.kind == ts::TypeKind::Struct);
static_assert(descriptor.wireBytes == ts::wireSize<Config>);
```

| `TypeDescriptor` field | For which kind / what it means |
| --- | --- |
| `id`, `kind` | For all types: the registry position and the structural kind |
| `wireBytes` | The canonical value extent without native padding; Void has 0 |
| `recordBytes` | The size of the descriptor type record with the v3 record header |
| `scalarCode` | Scalar: Bool, U8/S8 … F32/F64 |
| `relatedTypeId` | Enum: the underlying type; Array: the element type |
| `elementCount` | Array: the fixed element count |
| `memberData`, `memberCount` | Struct: the type and name records in declaration order |
| `enumData`, `enumCount` | Enum: the numeric-code and name dictionary |
| `member(index)` | A checked member pointer or `nullptr` |
| `enumEntry(index)` | A checked enum-entry pointer or `nullptr` |

`MemberDescriptor` holds a `typeId` and a borrowed `name`. `EnumEntryDescriptor`
holds `codeBits` and a borrowed `name`. The kind-specific counters and pointers
describe only the matching kind; for example a scalar has no struct members.

`EnumEntryDescriptor::codeBits` keeps the unsigned bit pattern of the underlying
value in the low `wireBytes` bytes, negative signed codes included. Descriptors
contain no native field offsets or owner addresses. Their task is the structural
interpretation of bytes. The range, unit and default appear only where they are
written, as advisory attributes of descriptor v3.1
([Value limits](ValueLimits.md)).

<a id="reflection-та-форма-payload"></a>

## Reflection and the payload shape

| Facade | Current public facts | Role |
| --- | --- | --- |
| [`Aggregate.hpp`](../../lib/telemetry/reflection/Aggregate.hpp) | `memberCount<T>`, `MemberType<I,T>`, `memberName<I,T>()`, `get<I>(object)` | The members of an aggregate in declaration order; `get` accepts an lvalue and keeps cv/ref |
| [`Callable.hpp`](../../lib/telemetry/reflection/Callable.hpp) | `Function<Signature>`, `EndpointTraits<Kind,Signature>` | The exact result and arguments, arity, owner qualifiers, noexcept and the owning/borrowed shape |
| [`Enum.hpp`](../../lib/telemetry/reflection/Enum.hpp) | `Enum<E>`, `EnumReflection<E>`, `enumEntry`, `enumCodes`, `enumEntries` | An automatic or explicit dictionary normalized by the underlying value |
| [`Traits.hpp`](../../lib/telemetry/type/Traits.hpp) | `Type<T>`, `typeKind<T>`, `wireSize<T>`, `expandedNodes<T>` | Recursive representation, size, depth and traversal checks |

`Type<T>` normalizes `T` through `remove_cvref_t`. Every supported type has a
`kind`, `wireSize`, `depth` and `expandedNodes`; the variable templates above give
short access to the kind, the wire size and the node count. `void` has zero bytes,
zero depth and zero nodes. A scalar and an enum have depth zero; an array or struct
adds one level to the largest nested depth.

| Shape-specific `Type<T>` facts | Meaning |
| --- | --- |
| Scalar: `code` | The `ScalarCode` of the canonical representation |
| Enum: `EnumType`, `Underlying` | The reflected dictionary facade and the exact underlying integer type |
| Array: `Element`, `count` | The exact element type and the fixed extent |
| Struct: `memberCount`, `Member<I>` | The declaration-order count and the compile-time facts of one member |
| Struct member: `Native`, `name`, `bytes`, `nodes`, `depth` | The member type, the reflected name, the wire extent and the recursive bounds |

`reflection::Function<Signature>` describes an exact function type, a function or
member pointer, an unambiguous callable object or a slot signature. It does not
choose a live slot target and does not check its availability.

| `Function<Signature>` fact | Meaning |
| --- | --- |
| `Result`, `Arguments` | The exact result type and a `std::tuple` of the declared argument types with cv/ref kept |
| `Owner` | The declaring class for a member pointer; `void` for a free function or signature |
| `arity`, `isMember` | The number of declared arguments and whether there is a declaring owner |
| `isConst`, `isVolatile` | The owner method's qualifiers |
| `refQualifier` | `RefQualifier::None`, `LValue` or `RValue` |
| `isNoexcept`, `isVariadic` | The declared invocation qualifiers |

`reflection::EndpointTraits<Kind, Signature>` adds the normalized endpoint shape.
The public aliases are `Callable`, `Result`, `Arguments`, `RequestShape`, `Request`
and `Response`; `Response` is `void` for a Field or Command. The public facts are
`kind`, `wrapsServiceResult`, `wrapsBorrowedServiceResult`, `borrowsResult` and
`borrowsResponse`. RequestShape holds `type` and `supported`. This facade checks
the shared qualifier and arity rules, while the Field, Command and Service
factory additionally checks its own status type and the aggregate contract. A
successful `EndpointTraits` on its own does not replace constructing the matching
definition.

For `reflection::Enum<E>` the public alias is `Underlying`, the public count
`entryCount`. `entryValue<I>()` returns the exact enum code, `entryName<I>()` a
`string_view` of its normalized name; a wrong static index is refused.
`enumEntry(value, name)` creates one named entry; `enumEntries(...)` assembles a
dictionary from such entries, and `enumCodes<...>()` uses the names of the
explicitly chosen named enumerators. `enumEntries<E>()` sets an explicit empty
dictionary. All these factories are `consteval`.

```cpp
// Reflection fragment; Config and Device are declared in the full example.
using GetterFacts = ts::reflection::Function<decltype(&Device::readConfig)>;
static_assert(GetterFacts::isNoexcept && GetterFacts::isConst);
static_assert(GetterFacts::arity == 0);
static_assert(std::is_same_v<typename GetterFacts::Result, const Config&>);
static_assert(ts::reflection::memberCount<Config> == 2);
static_assert(ts::reflection::memberName<0, Config>() == "limit");
static_assert(ts::Type<Config>::memberCount == 2);
static_assert(ts::Type<Config>::depth == 1);
```

Supported are fixed-width binary integers, `bool`, IEEE binary32/binary64, scoped
enums with a supported integer underlying type, `std::array` and standard-layout
trivially copyable and destructible aggregates. Struct members have to be mutable
values; raw arrays, pointers, references, volatile members and packed member
alignment are not part of the supported shape.

A Field getter returns the exact native `T` or `const T&`; the setter returns
`WriteResult`. A Command has zero or one aggregate request and returns
`CommandResult`. A Service's request and response are an aggregate or void; a
Service may return `ServiceResult<T>`, `BorrowedServiceResult<T>` or an exact
`const T&`. Callbacks have to be `noexcept`. Generic or overloaded callbacks can be
adapted through a slot with an exact signature; the
[slot guide](../../lib/common/Slots.md) describes the rules for keeping
mutable references.

Automatic member and enum names are checked as ASCII identifiers. Explicit
endpoint and enum labels have to be valid nonempty UTF-8 without an embedded NUL.
`EnumReflection<E>` has to be specialized before the first use of `Enum<E>`. Even
an explicit empty dictionary leaves all representable underlying codes acceptable
to the value codec: the dictionary describes names, and the application's
validator decides which modes the device can accept.

<a id="порядок-ids-і-зміни-declaration"></a>

## The order of IDs and declaration changes

An endpoint ID holds the group in the high 16 bits and the local entry in the low
16 bits ([WireV3: PackedId](../WireV3.md#packedid)). In the tree the group is the
group's pre-order position, shared by the three families. The group and entry
order and the TypeId order are positional. In a Model the roots are walked in
sequence: Fields, Commands, Services; for a Service the request before the
response.

Reordering groups, entries or reflected members changes the structural meaning,
even when the names have not changed. Adding a new type used earlier may shift the
following user TypeIds. Do not keep a TypeId as an independent permanent type
number: the consumer has to use the descriptor of this very model.

For descriptor agreement and the fingerprint use
[Descriptor and Values](DescriptorAndValues.md) and the
[Bind/Exchange example](../../examples/structured_protocol/README.md).
Binding or resetting a slot does not change the declared capability or the
structural shape.

<a id="межі-та-порожні-категорії"></a>

## Limits and empty categories

| `Limits` member | Current value | Meaning / where it is checked |
| --- | ---: | --- |
| `maxTypeCount` | 4 096 | The type count including builtins; `TypeRegistry` |
| `maxTypeDepth` | 32 | The type nesting depth; recursive `Type<T>` |
| `maxStructMembers` | 256 | Struct members; `Type<T>` and the reflection shape |
| `maxArrayElements` | 65 536 | Array elements; `Type<T>` |
| `maxValueWireBytes` | 1 048 576 | Value wire bytes; `Type<T>` |
| `maxExpandedValueNodes` | 262 144 | Expanded value nodes; `Type<T>` |
| `maxDescriptorBytes` | 4 194 304 | Descriptor bytes; the TypeRegistry type-record sum and the serialized Descriptor validation |
| `maxEnumEntriesTotal` | 65 536 | The total number of enum entries; `TypeRegistry` |
| `maxStringBytes` | 4 096 | Name string bytes; Name and reflection validation |
| `maxCatalogCountTotal` | 65 536 | The total number of catalogs in a serialized descriptor; Descriptor validation |
| `maxEndpointCountTotal` | 65 536 | The total number of endpoints in a serialized descriptor; Descriptor validation |

The local entries or catalog groups of one family have a separate positional
bound of 65 536: the table and catalog static assertions check it, because every
component of a packed ID has 16 bits.

These are the structural ceilings from
[Limits](../../lib/telemetry/type/WireTypes.hpp). The descriptor providers also
check their own aggregate endpoint, catalog and serialized-size limits; their
`valid()` does not replace the application's value validation. The particular
compile-time reflection backend and the compiler have to support the chosen shape.

In the pinned C++20 Boost.PFR backend the practical limit of one aggregate is
**200 direct members**, although the normalized ceiling `maxStructMembers` is 256.
Nested DTOs can split a larger application struct. The compile-time cost also
depends on the number of roots, the exact DTO types and the local table size; see
the separate [scaling measurements](../Scalability.md). The acceptance ceilings do
not promise a successful build within the default compiler budgets or a fit in the
Flash of every MCU.

An empty group in the tree is allowed: `ts::group("spare")`; a family the group
does not have needs nothing. `Model{ts::group("spare")}` still has the built-in
TypeRegistry, zero runtime rows and `maxScratch() == 0`.

<a id="lifetime-synchronization-і-abi"></a>

## Lifetime, synchronization and ABI

Local tables and `Model` are noncopyable and nonmovable: erased contexts or
runtime views may refer to their internal arrays. Names, owners, callable lvalues,
slots and all transitive references outlive every call through these views. The
static registry arrays exist independently of the lifetime of a particular copy of
the Model.

The application layer provides serialization of bind and reset with the calls and
the coherence of live values. `ModelView` does not take an atomic snapshot of
several Fields. A getter may return an application snapshot or borrow a stable
aggregate; a borrowed view does not protect the aggregate from a parallel write by
another task.

The compiled adapters include
[CurrentStructuredAbiTag](../../lib/telemetry/abi/StructuredAbi.hpp) in the symbol
name. The tag covers the revision, the layout and `TELEMETRY_STRUCTURED_LOCAL_BYTES`.
Separately built modules that do not match cannot link this very boundary. For
your own header-only module boundary with in-memory views you can explicitly call
`ts::requireStructuredAbi()` and link `StructuredAbi.cpp`. The value of the storage
macro has to be the same in all translation units.

Next: [Codec and Workspace](CodecAndWorkspace.md) explains the exact spans, payload
construction and status handling; [Descriptor and Values](DescriptorAndValues.md)
shows how to pass the structural metadata and the live Field values to a consumer.
