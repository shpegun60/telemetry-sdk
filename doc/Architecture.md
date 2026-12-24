<a id="архітектура-поточного-telemetry-v3"></a>

# Architecture of the current Telemetry v3

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.

[Index](README.md) · [Guide](user/README.md) · [API](../lib/telemetry/README.md) ·
[Wire v3.1](WireV3.md) · [Checks](../tests/README.md)

This is a map of the current implementation: the independent [modules](Modules.md), the native
Field/Command/Service and the format of descriptor v3.1 and Values. Examples, build
commands and the order of the first integration are in the [guide](user/README.md).

<a id="навігація"></a>

## Navigation

- [Module boundaries](#module-boundaries)
- [From a callback to a Model](#from-a-callback-to-a-model)
- [Types, reflection and identity](#types-reflection-and-identity)
- [Native and encoded calls](#native-and-encoded-calls)
- [Memory and lifetime](#memory-and-lifetime)
- [Descriptor and Values](#descriptor-and-values)
- [What the application adds](#what-the-application-adds)
- [Where to find the confirmation](#where-to-find-the-confirmation)

<a id="межі-модулів"></a>

## Module boundaries

| Module | Its responsibility | Entry document |
| --- | --- | --- |
| `lib/telemetry` | Typed declarations, reflection, the type registry, the canonical codec, native/encoded access, slots and the Descriptor core | [Telemetry](../lib/telemetry/README.md) |
| `lib/resource` | Flat file names, providers, opaque cursors, lazy file views and the LIST/STAT/READ/WRITE/SAVE packet protocol | [Resource](../lib/resource/README.md) |
| `lib/client` | The async FIFO client, portable callbacks/deadlines and the optional native RPC packet engine | [Client](../lib/client/README.md) |
| `lib/integration` | The optional Descriptor/Values providers, the TEQ1 server, the RPC mailbox/session pool and the client backends | [Modules](Modules.md) |
| `tools/telemetry_codegen` | A host tool: Descriptor → C++/JS/TS SDK (targets `cpp`, `ts`, `js`) | [Generator](codegen/CodeGenerator.md) |

`lib/wire` and `lib/common` hold the shared byte contracts and callable utilities.
They are low-level dependencies of the five modules, without a Model/Resource runtime.
[Bind/Exchange](../examples/structured_protocol/README.md) remains an example,
and the [web parser](../tests/structured_client/README.md) a consumer of Descriptor/Values.

The generic resource does not depend on the telemetry or reflection libraries.
Its filesystem works with arbitrary byte providers. The CMake component
`resource_adapter` explicitly adds Descriptor/Values; the independent `rpc_server` adds
RpcMailbox. The independent component `rpc_client` adds only the client and the
header-only Codec. Every CMake component pulls in the dependencies of the selected
adapters; the session pool adds the server module.
Bind/Exchange is also connected explicitly and is not part of the components.

```mermaid
flowchart TD
    A[Application objects and callbacks] --> B[Field / Command / Service tables]
    B --> C[Named catalogs and Model]
    C --> D[Native typed calls]
    C --> E[Encoded Model adapter]
    C --> F[Descriptor and Values providers]
    G[Application byte providers] --> H[Flat resource filesystem]
    F --> H
    H --> I[Resource packet processor]
    J[Application framing and transport] --> E
    J --> I
```

<a id="від-callback-до-model"></a>

## From a callback to a Model

1. The application declares ordinary C++ objects, DTOs and `noexcept` callbacks.
2. `field`, `command` and `service` take **name + binding** and derive the
   native types from the callback signatures.
3. Local tables keep the definitions in declaration order. Named catalogs
   group the tables; one `Model` gathers all three categories.
4. The Model builds one type registry of the types reachable through Field values, Command
   Requests and Service Requests/Responses and their members/elements.
5. The consumer chooses a native call, encoded access or a resource provider.

| Endpoint | Request | Native output |
| --- | --- | --- |
| Field | A getter without arguments; an optional setter with exact `T` or `const T&` | An owning `optional<T>` or `BorrowedValue<T>`; the setter returns `WriteResult`, or `void` for always Applied |
| Command | None or one aggregate Request | `CommandResult` |
| Service | None or one aggregate Request | An owning `ServiceResult<Response>`, a borrowed `BorrowedServiceResult<Response>` or a void result |

The callback determines the owning/borrowed form. Returning `const T&` does not add
a new wire type: the canonical payload stays `T`.
Validation of application values is done by the callback. Units, value limits,
defaults, persistence and UI labels are not part of the endpoint declaration or of the
structural descriptor.

<a id="типи-reflection-та-identity"></a>

## Types, reflection and identity

Supported are bool, full-width integers of 1/2/4/8 B, IEEE float/double,
scoped enums, `std::array` and ordinary supported aggregate structs.
A Request/Response may be void. The full rules and the refusals are given in
[Native API](user/NativeApi.md#2-native-type-and-wire-type).

The library reflection facade uses the pinned Boost.PFR and magic_enum and
callable traits. The registry, codec, Model and descriptor use this
facade. C++26 reflection is not needed for an MCU. An exact enum
dictionary can be declared explicitly; its presence does not replace callback validation.

A repeated exact C++ type has one TypeId in the registry. Two different structs with
the same members do not become interchangeable native types. Numeric
`readAs`/`writeAs` explicitly allows a checked conversion; structural access
needs the exact type.

A local Position is the index of a definition in a table. A global PackedId is a u32:
the upper 16 bits select the group, the lower 16 the entry. Field, Command and Service
have separate ID spaces. The endpoint type/category must be known together with the ID.
Runtime routing checks the bounds before narrowing and uses direct indexes.
The ID of a known endpoint is given by a path (`idOf<model, "path">()`) or a handle (`.id`);
the packing helpers (`detail::makeId`) are internal.

<a id="native-та-encoded-виклики"></a>

## Native and encoded calls

The four access levels have different tasks:

| Level | API | Consumer |
| --- | --- | --- |
| Compile-time exact | A handle `endpoint<model, "path">` or `read/write/call<model, "path">()` | Application code with a known endpoint |
| Typed traversal | `forEach` | Traversal of concrete definitions with the types kept |
| Runtime typed | `visit(id, visitor)`, Field `readAs`/`writeAs` | A runtime choice from a typed branch |
| Runtime bytes | `readFieldEncoded`, `writeFieldEncoded`, `executeCommandEncoded`, `callServiceEncoded` | A transport/backend with an ID and payload bytes |

`get`, traversal and range-for do not call an endpoint themselves. Native calls
work without resource files, transport state or a Workspace for encoded DTOs.
The encoded adapter decodes the exact canonical payload, checks the ID, the capability and the
output/scratch capacity, and runs the callback after the corresponding checks.

An encoded result separates the dispatch status, the application endpoint status and the
committed byte count. A dispatch `Ok` does not mean that the setter accepted the value
or that the Command was executed. Send only the committed `written` bytes.
The [API cheat sheet](user/API-CHEATSHEET.md) and [Encoded.cpp](../examples/user_guide/Encoded.cpp)
show the concrete calls.

<a id="память-і-lifetime"></a>

## Memory and lifetime

Names, owners, callable lvalues, slots, tables, catalogs and views are borrowed.
Their backing storage lives until all operations of the consumers finish. Build
the objects in the order owner → bindings/tables → catalogs/Model → providers →
transport. Nonmoving tables and stable addresses are part of the contract.

An owning result holds a copy; a borrowed result holds a const view. The application
keeps the referent alive and stable throughout the whole use, encode included. A lock
only inside the getter does not protect the reference after it returns.
`readAs<T>` always creates an owning copy. The details are in the
[borrowed contract](BorrowedNativeValues.md#lifetime-and-synchronization).

The encoded default local payload-object budget is 32 B. Large owning objects
use a caller-owned Workspace; a borrowed output needs no owning
response copy. `model.maxScratch()` bounds the scratch for one serialized
operation, `model.maxFieldScratch()` for Field access. This is not the size of a packet
and not a bound of the whole task stack. Workspace leases have a LIFO lifetime;
concurrent operations need a separate Workspace or an external lock.

The in-memory structured ABI revision is 6; this is separate from wire 3.0. All translation
units use the same storage configuration. The compiled adapter/ABI
symbols check the exact view layout at the module boundary. Build the consumer
and the library sources together; the [build steps](user/GettingStarted.md#step-2-add-the-sources-and-include-paths)
give the required include paths and `.cpp` files.

## Descriptor and Values

[Wire v3.1](WireV3.md) defines all headers, records, codes and byte orders.
The descriptor is an immutable model structure; creating/reading/hashing it does not call
a getter. The FNV-1a-64 fingerprint ties the descriptor and Values together, includes the metadata
and the shape, and does not include the current values, pointers or slot state.

Values holds the Field values in descriptor order. Every token has a status
and a whole canonical payload; a provider does not cut a token between READ calls.
An owning getter gives a value copy, a borrowed getter a stable reference for the duration of
the encode. Separate tokens do not guarantee a coherent snapshot of the whole file.
The transport READ capacity must be at least `values.maxTokenSize()`.

DescriptorFile and ValuesFile are read-only. To change a Field use the
native/encoded write; a custom writable provider implements its own file format.
The cursor of the generic resource is an opaque u64; the rules for the descriptor's byte offsets and for the
permitted Values token boundaries belong to these providers.

<a id="що-додає-застосунок"></a>

## What the application adds

The transport assembles a complete frame from stream chunks, bounds the buffers,
correlates the reply, decides on retries/reconnects and performs the delivery.
The core owns no connection, peer, Ready or requestId. Retransmitting a
Command into the processor may repeat the callback: deduplication and the rules for
retries belong to the application.

The application also provides synchronized device access, coherent snapshots,
application validation, persistent storage and UI semantics.
[Application integration](user/ApplicationIntegration.md) and the
[transport walkthrough](user/TransportWalkthrough.md) go through these boundaries
on complete examples.

<a id="де-шукати-підтвердження"></a>

## Where to find the confirmation

The [test index](../tests/README.md) routes to the supported runners.
The [freeze contract](../tests/core/freeze/contract.json) fixes the wire constants,
goldens, the 14 default technical ceilings (the `limits` object of that file), the ABI revision and the dependency pins.
Host execution, sanitizer findings, ARM compile/link/disassembly, individual
stack frames and H7S runtime measurements have different limits of evidence.

The [evidence index](README.md#checks-and-measurements) separates current-input
receipts from earlier checkpoints. A dated qualification report describes its
own source identities; the status of a new commit is checked by its exact SHA.
The order of keeping history and artifacts is in
[Repository maintenance](RepositoryMaintenance.md).
