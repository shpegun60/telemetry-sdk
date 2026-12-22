# Tables, catalogs and IDs

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.

[API Overview](user/APIOverview.md) · [Guide](user/README.md) · [Native reference](user/NativeApi.md) ·
[API cheat sheet](user/API-CHEATSHEET.md) · [Architecture](Architecture.md)

> **Internal: this page describes the catalog engine under the group tree, not a public API.**
> A device is described by a tree of groups (`ts::group(name, items...)`,
> `Model{branches...}`) and endpoints are addressed by path and handles
> ([Model: group tree](user/Model.md#group-tree-модель-із-файлів-гілок),
> [one operation in four places](user/APIOverview.md#one-operation-in-four-places)).
> `FieldCatalogTable`, `CommandCatalogTable`, `ServiceCatalogTable`,
> `group(name, table)`, `emptyFields`, `emptyCommands`, `makeId` and
> `CatalogModel` live in `telemetry::detail`; only the engine's own checks name
> them. Public here are only the local tables (`FieldTable`, `CommandTable`,
> `ServiceTable`) and the runtime-ID access that `model.fields()`, `commands()`
> and `services()` give to the model's catalogs. A group of the tree is a row of
> each catalog, and `ts::idOf<model, "path">()` gives the PackedId
> ([WireV3: PackedId](WireV3.md#packedid)). [Migration](StructuredTelemetryV3MigrationGuide.md#one-way-the-group-tree-paths-and-handles).

The optional level over catalogs is the [Model](user/Model.md). Local native access
needs no catalogs or Model; global native IDs need catalogs but no Model either.
Canonical byte operations and caller-owned scratch are described in
[Codec and Workspace](user/CodecAndWorkspace.md).

A definition describes one endpoint. A local table keeps definitions in their
declaration order; a catalog table groups named local tables. These objects give
a compile-time typed call and checked runtime selection to the same callbacks.
The complete example with every family is
[Native.cpp](../examples/user_guide/Native.cpp); a multi-file layout,
[Api.cpp](../examples/device_integration/Api.cpp). Start with
[NativeOnly.cpp](../examples/user_guide/NativeOnly.cpp) when you need only C++
read, write and call without a Model, Workspace or encoded dispatch.

## Navigation

- [How the objects connect](#how-the-objects-connect)
- [Declare tables and catalogs](#declare-tables-and-catalogs)
- [The local table API](#the-local-table-api)
- [The catalog table API](#the-catalog-table-api)
- [Build and check IDs](#build-and-check-ids)
- [Walk definitions or metadata](#walk-definitions-or-metadata)
- [Runtime indexes](#runtime-indexes)
- [Lifetime and the order of declarations](#lifetime-and-the-order-of-declarations)
- [Examples and the next step](#examples-and-the-next-step)

## How the objects connect

```mermaid
flowchart LR
    O[Application owner / callable / slot] --> D[Endpoint definitions]
    D --> N[Native C++ read / write / call]
    D --> T[Local table owns definitions and runtime rows]
    T --> N
    T --> G[Named group borrows local table]
    G --> C[Catalog table owns catalog rows]
    C --> N
    C --> M[Optional Model borrows catalogs]
    C --> I[Runtime Index borrows catalog rows]
    M --> R[One reachable TypeRegistry]
```

Fields, Commands and Services have separate table, catalog and index families.
A table keeps no copies of live device values. A catalog creates no new owners;
a group borrows a named lvalue local table. The Model forms the shared
structural registry, and callable access stays in the declarations and indexes.
A runtime Index has encoded access without a Model. The standalone Codec does
not even need definitions, and the generic Resource does not depend on this
chain.

## Declare tables and catalogs

Below are the complete declarations of a simple consumer; the statements in the
following fragments use these named objects. For a runnable `main` and the whole
check use [Native.cpp](../examples/user_guide/Native.cpp).

```cpp
#include <telemetry/Telemetry.hpp>
#include <cstdint>

namespace table_demo {
namespace ts = telemetry;

struct Snapshot { std::uint32_t count; };
inline std::uint32_t count = 7;
inline std::uint32_t readCount() noexcept { return count; }
inline ts::WriteResult writeCount(std::uint32_t next) noexcept {
    count = next;
    return ts::WriteResult::Applied;
}
inline ts::CommandResult reset() noexcept {
    count = 0;
    return ts::CommandResult::Executed;
}
inline Snapshot snapshot() noexcept { return {count}; }

inline constexpr ts::FieldTable localFields{
    ts::field<&readCount, &writeCount>("Count")};
inline constexpr ts::CommandTable localCommands{ts::command<&reset>("Reset")};
inline constexpr ts::ServiceTable localServices{ts::service<&snapshot>("Snapshot")};

inline constexpr ts::FieldCatalogTable fields{ts::group("state", localFields)};
inline constexpr ts::CommandCatalogTable commands{ts::group("control", localCommands)};
inline constexpr ts::ServiceCatalogTable services{ts::group("queries", localServices)};
// Optional for native calls: the shared registry / ModelView adapter.
inline constexpr ts::Model model{fields, commands, services};
} // namespace table_demo
```

The order of entries in a local table decides the Position. The order of
`group` in a catalog decides the Group. Reordering changes IDs and the
descriptor even with unchanged callback names. Keep your own named Position and
Group constants for each category; do not carry a local enum straight into the
runtime packed-ID API.

## The local table API

`Position` below is a compile-time index or a local scoped enum position.
`position` is a runtime integral or local enum input. A typed `get` returns a
const reference to the concrete definition.

| Family | Signature / call form | Result and action |
| --- | --- | --- |
| Field | `read<Position>()` | The exact owning or borrowed getter result |
| Field | `write<Position>(value)` | The exact setter input; `WriteResult` |
| Field | `readAs<To, Position>()`, `readAs<To>(position)` | An owning `optional<To>` with checked numeric or exact structural access |
| Field | `readAsResult<To, Position>()`, `readAsResult<To>(position)` | An owning `FieldReadResult<To>` with the reason of a refusal |
| Field | `readBorrowed<T, Position>()`, `readBorrowed<T>(position)` | The exact borrowed getter, `BorrowedValue<T>` without a copy or conversion |
| Field | `writeAs<Position>(value)`, `writeAs(position, value)` | A checked conversion to the endpoint's T; `WriteResult` |
| Command | `call<Position>()`, `call<Position>(request)` | `CommandResult` |
| Command | `call(position[, request])` | The recommended runtime `CommandCallStatus` |
| Command | The low-level `callRaw(position[, request])` | `NativeCallResult<CommandResult>` with checked exact selection |
| Service | `call<Position>()`, `call<Position>(request)` | The exact owning or borrowed Service result |
| Service | `call<Response>(position[, request])` | The recommended owning `ServiceCallResult<Response>`, also for `void` |
| Service | `callBorrowed<Response>(position[, request])` | The recommended `BorrowedServiceCallResult<Response>` const view |
| Service | The low-level `callRaw<Result>(position[, request])` | `NativeCallResult<Result>` with the exact Request and Result |
| All | `get<Position>()` | The concrete definition; the endpoint does not run |
| All | `forEach(visitor)` | An ordered typed visitor on each definition |
| All | `forEachWhile(visitor)` | An exact-`bool` visitor; false stops the walk, the result means a whole pass |
| All | `visit(position, visitor)` | `bool` found; the visitor receives the concrete definition |
| All | `size()`, `empty()`, `data()`, `begin()`, `end()` | Erased rows and metadata; no callbacks run |
| All | `operator[](std::size_t)` | An unchecked erased row; the caller ensures index < size |

For a runtime ID use the Command `call`, the owning Service `call<Response>` and
the borrowed Service `callBorrowed<Response>`. A Service has one `hasValue()` /
explicit `bool` for routing **and** application success, one `value()` and a
shared `ServiceCallStatus`. A Command returns one `CommandCallStatus`. An exact
Request, Response or ownership mismatch gives `SignatureMismatch` before the
callback; an invalid or absent ID gives `NotFound`. The borrowed lifetime and
synchronization rules are kept, and the facade adds no response copy, move or
heap. Signatures and the mapping: [flat runtime API](user/FlatNative.md).

The low-level Command `callRaw` and Service `callRaw<Result>` take one exact
native Request and the caller's exact result wrapper. `NotFound` means an
invalid or absent position or ID; `SignatureMismatch` another declared Request
or Result, without the callback. A selection `Ok` delivers the endpoint's
result, `Busy` and `Unavailable` too; the outer `hasValue()` is not the Service
payload's `hasValue()`. For custom typed branches there is `visit`; for bytes,
the encoded index. Getter ownership and result handling are in the
[Native API](user/NativeApi.md).

A fragment of an application function after the declarations above:

```cpp
void useLocalTable() {
    using namespace table_demo;
    const auto value = localFields.read<0>();
    const auto written = localFields.write<0>(std::uint32_t{9});
    const auto resetStatus = localCommands.call<0>();
    const auto reply = localServices.call<0>();
    if (value && written == ts::WriteResult::Applied &&
        resetStatus == ts::CommandResult::Executed && reply) {
        const auto observed = reply.value().count;
        (void)observed;
    }
}
```

## The catalog table API

`Id` is a compile-time packed u32 ID; `id` a runtime integral packed ID. In a
table a Position is local; in a catalog an Id is global. The signatures need no
lookup by name.

| Family | Signature / call form | Result |
| --- | --- | --- |
| Field | `read<Id>()`, `write<Id>(value)` | The exact getter result / `WriteResult` |
| Field | `readAs<To, Id>()`, `readAs<To>(id)` | An owning `optional<To>` |
| Field | `readAsResult<To, Id>()`, `readAsResult<To>(id)` | An owning `FieldReadResult<To>` with the reason of a refusal |
| Field | `readBorrowed<T, Id>()`, `readBorrowed<T>(id)` | The exact `BorrowedValue<T>` |
| Field | `writeAs<Id>(value)`, `writeAs(id, value)` | A checked `WriteResult` |
| Command | `call<Id>(request)` or `call<Id>()` | `CommandResult` |
| Command | `call(id[, request])` | The recommended runtime `CommandCallStatus` |
| Command | The low-level `callRaw(id[, request])` | `NativeCallResult<CommandResult>` |
| Service | `call<Id>(request)` or `call<Id>()` | The endpoint-specific Service result |
| Service | `call<Response>(id[, request])` | The recommended owning `ServiceCallResult<Response>` |
| Service | `callBorrowed<Response>(id[, request])` | The recommended borrowed `BorrowedServiceCallResult<Response>` |
| Service | The low-level `callRaw<Result>(id[, request])` | `NativeCallResult<Result>` |
| All | `get<Id>()` | The concrete definition in the chosen local table |
| All | `forEach(visitor)` | The group's name and the concrete definition |
| All | `forEachWhile(visitor)` | The group's name and the concrete definition; exact-`bool` continuation |
| All | `forEachEntry(visitor)` | The packed ID, the group's name and a borrowed erased row |
| All | `forEachEntryWhile(visitor)` | An erased-row visitor with exact-`bool` continuation |
| All | `visit(id, visitor)` | A `bool` selection, the concrete definition |
| All | `index()` | A copyable borrowed FieldIndex/CommandIndex/ServiceIndex |
| All | `size()`, `empty()`, range-for, `operator[]` | The groups' metadata; `size()` counts groups, not endpoints |

A compile-time Group or Position outside the actual tables is rejected at
compilation. A runtime `visit` returns false without the visitor for an invalid
ID. `forEach` and `visit` ignore the callback's result; the `bool` selection of
`visit` is not the endpoint's result.

## Build and check IDs

A `PackedId` is a u32; the high 16 bits are the Group, the low the Position.
Fields, Commands and Services have separate spaces: the same numeric ID may exist
in all three with different meanings.

| API | Contract |
| --- | --- |
| `makeId<Group, Position>()` | A compile-time width check of the components |
| `makeId(group, position)` | Packs valid 16-bit components; wider inputs are checked before narrowing |
| `tryMakeId(group, position)` | `optional<PackedId>`; a refusal for negative or >65535 components |
| `groupOf(id)`, `indexOf(id)` | Decompose a valid u32 ID; an invalid input breaks the contract |
| `tryGroupOf(id)`, `tryIndexOf(id)` | Optional decomposition for an outside input |
| `catalog.index().find(id)` | A pointer to the row or nullptr; checks that the Group and Position exist |

A width check does not check that an endpoint exists. A fragment with the
declarations above:

```cpp
void selectCount(std::uint64_t group, std::uint64_t position) {
    using namespace table_demo;
    constexpr auto countId = ts::makeId<0, 0>();
    const auto exact = fields.read<countId>();
    const auto runtimeId = ts::tryMakeId(group, position);
    if (runtimeId && fields.index().find(*runtimeId)) {
        const auto number = fields.readAs<double>(*runtimeId);
        (void)number;
    }
    (void)exact;
}
```

<a id="обійти-definitions-або-metadata"></a>

## Walk definitions or metadata

Typed traversal keeps the exact native type. An ordinary visitor takes the
definition; a templated visitor also gets the compile-time position. A catalog
visitor receives the group's name and the definition, and may have `<G, I>`.

`forEachWhile` takes the same typed signatures. The visitor returns exactly a
`bool`: `true` continues, `false` stops the following invocations in all
following groups. The method returns `true` after a whole walk, an empty table
or catalog included; a `false` returned by the visitor gives `false`, even on the
last row. All typed branches must compile whatever the runtime stop.

```cpp
void inspectDefinitions() {
    using namespace table_demo;
    localFields.forEach([]<std::size_t I>(const auto& definition) {
        const auto value = definition.read(); // explicit callback
        (void)I;
        (void)value;
    });
    fields.forEach([]<std::size_t G, std::size_t I>(
                       std::string_view group, const auto& definition) {
        constexpr auto id = ts::makeId<G, I>();
        (void)group;
        (void)definition;
        (void)id;
    });
    const bool found = fields.visit(ts::makeId<0, 0>(), [](const auto& definition) {
        const auto result = definition.read();
        (void)result;
    });
    (void)found;
}
```

Range-for gives erased metadata rows. It reads no live values:

```cpp
void inspectRows() {
    for (const auto& group : table_demo::fields) {
        const std::string_view name = group.name;
        for (std::uint32_t i = 0; i < group.count; ++i) {
            const auto& entry = group.entries[i];
            const auto bytes = entry.wireBytes;
            (void)bytes;
        }
        (void)name;
    }
}
```

For a flat walk a catalog and its runtime index have `forEachEntry`. The
callback receives `(PackedId, std::string_view, const Entry&)`; `Entry` is the
family's `FieldEntry`, `CommandEntry` or `ServiceEntry`. Rows go in the group
and entry declaration order; empty groups are skipped, and the ID keeps the
actual group position. The callback's result is ignored. `forEachEntryWhile`
has the same signature and exact-`bool` continuation as the typed
`forEachWhile`.

```cpp
void inspectFlatRows() {
    table_demo::fields.index().forEachEntry(
        [](telemetry::PackedId id, std::string_view group,
           const telemetry::FieldEntry& entry) {
            (void)id;
            (void)group;
            (void)entry.wireBytes;
        });
}
```

Visitors borrow the original definitions and rows, are not copied and do not run
an endpoint by themselves. Table and catalog traversal needs an lvalue; a
copyable runtime index can be used as a temporary while the backing tables live.

Visitor exceptions, when they are enabled, propagate to the caller. Endpoint
callbacks stay `noexcept`. Do not treat erased raw function pointers as a
checked API: the matching `readEncoded`/`writeEncoded`/`executeEncoded`/
`callEncoded` methods make the buffer checks needed.

## Runtime indexes

`index()` exists only in `FieldCatalogTable`, `CommandCatalogTable` and
`ServiceCatalogTable`, not in local tables. This path needs no Model. In a local
table choose an erased row with `operator[]` after your own position check, then
call its checked encoded method.

| Index | Checked method | Input / output |
| --- | --- | --- |
| `FieldIndex` | `readEncoded(id, output, workspace)` | `EncodedReadResult` with the dispatch and written |
| `FieldIndex` | `writeEncoded(id, input, workspace)` | `EncodedWriteResult` with the dispatch and the endpoint's status |
| `CommandIndex` | `executeEncoded(id, input, workspace)` | `EncodedCommandResult` |
| `ServiceIndex` | `callEncoded(id, input, output, workspace)` | `EncodedCallResult` |
| All | `find(id)`, `count()`, `catalogs()` | A lookup pointer; the number of groups; a borrowed metadata array |
| All | `forEachEntry(visitor)`, `forEachEntryWhile(visitor)` | Flat borrowed rows in packed-ID order; continuation only in `While` |

A copy of an index borrows the same backing rows; it does not extend a lifetime
or serialize owners. [Encoded.cpp](../examples/user_guide/Encoded.cpp) shows
the alternative compiled Model adapter and the checks of results. All the
buffer, status and build contracts are gathered in the
[Encoded API](user/Model.md#encoded-api-catalog-index-або-modelview).

## Lifetime and the order of declarations

Local tables and catalog tables are **noncopyable and nonmovable**. Runtime
contexts and indexes may point at their own arrays and definitions. Names, the
owner, callable or slot storage, local tables and catalogs must outlive all the
consumers' views and operations. The APIs that borrow table storage (`get`,
traversal, metadata pointers and `index()`) need lvalue backing tables; no
returned view can extend the lifetime of an object hidden inside an application
helper.

```text
owner / callable / slot storage
    → local tables
    → catalog tables
    → Model / indexes / providers
    → consumers
```

Tables and catalogs can stay in an integration `.cpp` and expose public facade
functions or a `ModelView`. A consumer's compile-time `read<Id>` needs the
concrete declaration; an erased `ModelView` gives runtime access. The
[device integration](../examples/device_integration/README.md) shows such a
facade.

## Examples and the next step

| Task | Complete program / guide |
| --- | --- |
| Every exact, As, traversal and slot form | [Native.cpp](../examples/user_guide/Native.cpp), [Native API](user/NativeApi.md) |
| Hide tables behind a `.hpp/.cpp` facade | [Api.hpp](../examples/device_integration/Api.hpp), [Api.cpp](../examples/device_integration/Api.cpp) |
| Add structural metadata and encoded operations | [Architecture](Architecture.md), [Encoded.cpp](../examples/user_guide/Encoded.cpp) |
| Serve the descriptor and values as files | [Descriptor and Values](user/DescriptorAndValues.md) |
| Run and build commands | [Example README](../examples/user_guide/README.md), [example checks](../tests/docs/README.md) |
