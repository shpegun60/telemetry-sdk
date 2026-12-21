# The Descriptor and live Values

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.

[API Overview](APIOverview.md) · [Guide](README.md) · [Resource files](Resources.md) ·
[V3 provider API](../../lib/integration/telemetry/v3/README.md) · [Wire v3.1](../WireV3.md)

Before the providers read [Model](Model.md); payload and scratch capacities and
the leases' lifetime have their own page, [Codec and Workspace](CodecAndWorkspace.md).

The Descriptor tells a consumer which types, catalogs and endpoints a Model has.
Values carries the live Field values in the same order. These are two read-only
providers for an independent `resource` filesystem; they are not a transport or
a store of the application's state. The complete Model and provider declarations
are in the [client Device.hpp](../../examples/structured_client/Device.hpp).

This is an optional integration for an existing Model. For a byte or storage
file of your own start with the [generic Resource](Resources.md); for one
endpoint's payload use the [encoded API](Model.md#encoded-api-catalog-index-або-modelview).
Descriptor and Values providers are not needed for native access or the
standalone codec. A device on `tcp::DeviceServer` already serves
`/telemetry/descriptor.bin` (and `values.bin` when it lists it) without these
declarations of your own.

`Descriptor.hpp` and `DescriptorFile.hpp` are implemented in headers. A Values
READ also needs the compiled
[detail/Values.cpp](../../lib/integration/telemetry/v3/detail/Values.cpp).
Generic packet access needs `Protocol.cpp` too. The whole list of include and
link inputs for an application is in
[GettingStarted](GettingStarted.md#крок-2-підключіть-source-та-include-paths).

## Navigation

- [Objects and dependencies](#objects-and-dependencies)
- [A streaming or a packed Descriptor](#a-streaming-or-a-packed-descriptor)
- [The Descriptor API](#the-descriptor-api)
- [Register the Descriptor and Values as files](#register-the-descriptor-and-values-as-files)
- [The Values API and buffer sizes](#the-values-api-and-buffer-sizes)
- [Reading in portions, and snapshots](#reading-in-portions-and-snapshots)
- [The fingerprint and changes of the model](#the-fingerprint-and-changes-of-the-model)
- [Lifetime, concurrency and errors](#lifetime-concurrency-and-errors)
- [JavaScript: Number and exact bits](#javascript-number-and-exact-bits)
- [Clients and examples](#clients-and-examples)

## Objects and dependencies

```mermaid
flowchart TD
    T[Stable endpoint tables and names] --> M[Model and TypeRegistry]
    M --> D[Immutable Descriptor]
    D --> P[Packed descriptor byte array]
    D --> DF[Streaming DescriptorFile]
    P --> PF[Packed DescriptorFile]
    D --> V[ValuesFile copies Field index and fingerprint]
    W[Caller Workspace] --> V
    T --> V
    DF --> F[Resource filesystem]
    PF --> F
    V --> F
    F --> C[Local read or resource packet transport]
```

Descriptor construction, reading and hashing run no getters. The Values
constructor, size and STAT do not read live state either. Only an explicit
Values READ runs a getter, when the output and the scratch are enough for the
token. Services and Commands are described in the descriptor, but Values holds
only Fields.

<a id="streaming-або-packed-descriptor"></a>

## A streaming or a packed Descriptor

A fragment after the current `model` declaration from
[Device.hpp](../../examples/structured_client/Device.hpp):

```cpp
#include <telemetry/descriptor/Descriptor.hpp>
#include <integration/telemetry/v3/DescriptorFile.hpp>

namespace rs = resource::telemetry::v3;
inline constexpr ::telemetry::descriptor::Descriptor descriptor{model};
static_assert(descriptor.valid());

// Option 1: stream directly from immutable metadata.
inline constexpr rs::DescriptorFile streamedDescriptor{descriptor};

// Option 2: serialize during compilation and serve immutable packed bytes.
inline constexpr auto descriptorBytes = ::telemetry::descriptor::packDescriptor<descriptor>();
inline constexpr rs::DescriptorFile packedDescriptor{descriptorBytes};
```

Both forms serve the same canonical bytes and fingerprint. A streaming
Descriptor has a segment index; `Descriptor::indexBytes` shows its size. The
packed variant makes a `std::array<byte, descriptor.size()>` at compile time;
when the streaming object is no longer needed, the finally linked program may
keep only the byte array. The actual sections and Flash size are checked in
your build; there is no automatic universal saving.

`packDescriptor` needs a valid constexpr Descriptor. Check a runtime Descriptor
with `valid()`/`error()` before publishing a provider. A DescriptorFile borrows
a concrete lvalue source: a packed `std::array<std::byte, N>` or an object with
the exact const noexcept operations `std::uint32_t size() const noexcept` and
`telemetry::descriptor::ReadResult read(telemetry::descriptor::Cursor, telemetry::descriptor::Output) const noexcept`.
So the source may be a streaming Descriptor, a named DescriptorView or a
compatible immutable provider of your own. The source and all borrowed metadata
outlive the DescriptorFile and its reads. A temporary source, the result of
`descriptor.view()` included, is rejected; keep the view in a named lvalue first.

A packed array and a canonical Descriptor or DescriptorView use a byte-offset
READ. For a custom streaming source the wrapper delegates `read()` with the
source's cursor and error semantics; a DescriptorFile does not check arbitrary
bytes as a valid schema.

The whole `output` span of a Descriptor READ must be disjoint from the immutable
source and its borrowed metadata: the packed array, tables and names. This is a
caller precondition for the packed and canonical streaming forms, even when the
READ writes only part of the span. Use a separate transport or output buffer.
There is no runtime alias check here: a write into the backing descriptor would
already break its immutability, and `memmove` would not make such a change
allowed. A custom streaming source keeps its own `read()` preconditions too.

## The Descriptor API

The builder and the view belong to `telemetry::descriptor`; direct reads use
`ReadStatus`. Only `DescriptorFile` maps these outcomes to `resource::Status`.
Integration holds the file adapter and live Values, with no Descriptor facade or
former include entry points.

| Object / API | Type and meaning |
| --- | --- |
| `::telemetry::descriptor::Descriptor{model}` | A metadata and offset index and the cached fingerprint for a Model |
| `descriptor.valid()` | `bool`: the model's metadata was accepted |
| `descriptor.error()` | `DescriptorError`, why construction was refused |
| `descriptor.size()` | `uint32_t`, the whole canonical descriptor's byte count |
| `descriptor.fingerprint()` | `uint64_t`, the cached FNV-1a identity |
| `descriptor.fieldIndex()` | A borrowed FieldIndex, no getter call |
| `descriptor.view()` | A borrowed DescriptorView, only from an lvalue descriptor |
| `descriptor.read(cursor, output)` | `telemetry::descriptor::ReadResult`, a byte-offset READ |
| `Descriptor::segmentCount` / `indexBytes` | The compile-time count of emission segments without the sentinel; the index's byte size includes one sentinel: `(segmentCount + 1) * sizeof(Segment)` |
| `::telemetry::descriptor::packDescriptor<descriptor>()` | A consteval packed byte array |
| `rs::DescriptorFile{source}` | A read-only generic resource provider |
| `descriptorFile.size()` / `read(cursor, output)` | FileSize / ReadResult; the same byte-offset rules |
| `DescriptorView::size/fingerprint/error/read` | A runtime borrowed facade; the owning Descriptor outlives it |

An explicit profile for `Descriptor<Fields, Commands, Services, Profile>` changes
the technical parser and model ceilings in the supported profile interface. It
adds no business limits and no unsupported wire types; the ranges, units and
defaults an application writes are attributes ([Value limits](ValueLimits.md)).
The default 11 constants and the descriptor's layout are in
[Wire v3.1](../WireV3.md#default-technical-ceilings).

`DescriptorError` has its own domain, apart from resource and dispatch statuses:

| Enumerator | Meaning |
| --- | --- |
| `None` | The metadata was accepted |
| `InvalidName` | An unacceptable name, UTF-8 or name length |
| `DuplicateName` | A catalog name repeats in its category, or an endpoint name in its catalog; v3.1: two types share one type name (fix: give one `TypeReflection<T>` with `typeName("...")`, or remove it with `noTypeName()`) |
| `TooLarge` | The descriptor's total byte size exceeds `Profile::maxDescriptorBytes` |
| `MetadataMismatch` | Inconsistent type or endpoint metadata, or emission index |

An invalid constexpr Descriptor gives a construction diagnostic. A runtime
Descriptor returns the error, `size()==0`, `fingerprint()==0` and READ
`InvalidData`; do not publish it as a valid schema. The factory name contract is
also checked in the declaration factories, before Descriptor construction.

Type, count and profile ceilings known from the static Model's shape are checked
with `static_assert`; they do not become a runtime `TooLarge`.

## Register the Descriptor and Values as files

An integration fragment after stable Model declarations; a complete executable
consumer also has the include and link sources from
[GettingStarted](GettingStarted.md#крок-2-підключіть-source-та-include-paths):

```cpp
#include <resource/FileSystem.hpp>
#include <telemetry/descriptor/Descriptor.hpp>
#include <integration/telemetry/v3/DescriptorFile.hpp>
#include <integration/telemetry/v3/ValuesFile.hpp>
#include <array>

namespace rs = resource::telemetry::v3;
inline constexpr ::telemetry::descriptor::Descriptor descriptor{model};
inline constexpr auto descriptorBytes = ::telemetry::descriptor::packDescriptor<descriptor>();
inline constexpr rs::DescriptorFile descriptorFile{descriptorBytes};

inline std::array<std::byte, model.maxFieldScratch()> scratch{};
inline telemetry::Workspace workspace{scratch};
inline constexpr rs::ValuesFile values{descriptor, workspace};
inline constexpr auto files = resource::filesystem(
    resource::file("/telemetry/descriptor.bin", descriptorFile),
    resource::file("/telemetry/values.bin", values));
```

The paths are the application's choice. The filesystem creates no data files on
a medium; the providers form bytes during a READ. DescriptorFile and ValuesFile
have no WRITE. To change an endpoint use a native or encoded Field write, a
Command or a Service. A custom writable file needs a separate
[provider](Resources.md).

## The Values API and buffer sizes

| API | Contract |
| --- | --- |
| `rs::ValuesFile{descriptor, workspace}` | Copies the Field index, offsets and fingerprint; the Workspace is a borrowed lvalue |
| `values.size()` | FileSize: `24 + sum(1 + wireSize<T>)`; no getters |
| `values.fingerprint()` | The same cached descriptor hash |
| `values.fieldCount()` | The number of Field tokens, without Commands and Services |
| `values.maxTokenSize()` | The largest `1 + wireSize<T>`; the READ payload capacity needed |
| `values.requiredWorkspace()` | The largest read scratch requirement with an alignment margin |
| `values.read(cursor, output)` | ReadResult; whole-token progression |
| `model.maxFieldScratch()` | The Fields' scratch bound for integration storage |
| `model.maxScratch()` | The scratch bound of one Field, Command or Service operation |

Scratch, wire payload and the transport envelope are three different sizes. The
local payload-object budget of 32 B does not limit a packet to 32 B. A borrowed
getter can be read without an owning DTO scratch, but the same Field's setter
may still need a decoded native object.

A READ's output payload must hold `maxTokenSize()`; the protocol's reply header
and the outer framing are added separately. For a largest token of 4097 B, a
transport with a READ payload of 512 B gives BufferTooSmall on that Field. More
READ calls do not split a token. Descriptor bytes can be read in small chunks of
any size.

Before EOF a nonzero capacity is needed for the progress header too. Even with
no Fields and `maxTokenSize()==0`, Values has its 24-byte header.

The generic resource protocol v1 also limits one READ payload to
`resource::protocol::wire::maxPayloadSize == 65535` B. When you use it, check
`values.maxTokenSize()` against this limit at integration or start-up: a token
over 65535 B does not fit even a larger response buffer. A direct
`values.read(cursor, output)` has no such packet-envelope limit; for such a
large Field the application chooses a fitting way to carry it.

## Reading in portions, and snapshots

A Descriptor cursor is a byte offset; a READ may end inside a record or a
string. A Values cursor allows positions inside the immutable 24-byte header,
the start of a token or EOF. The middle of a token is InvalidCursor. The header
may be partial, a value token is whole.

Before a token the provider checks the output and the scratch needed, runs the
getter once, encodes the whole payload and only then moves the cursor on. On an
Unavailable status the payload stays fixed-size zero bytes, which a consumer
does not treat as a value. EOF returns written=0 / eof=true without getters.

An owning `T` gives a snapshot of one Field. A borrowed `const T&` is encoded
from an existing object the application keeps alive and stable for the
operation. Different Field tokens may be taken at different moments. For a
coherent multi-field result return one coherent aggregate, or provide an outside
serialization or snapshot policy.

A client's reading algorithm:

1. Find the descriptor and Values indexes by their paths through LIST, unless
   the filesystem's ordering is your application contract.
2. Read the whole descriptor; check the version, offsets, counts, references,
   canonical sizes, technical ceilings and the fingerprint.
3. Start Values at cursor=0, with a span capacity ≥ 1 and ≥ maxTokenSize, and
   an envelope budget.
4. Take exactly the written bytes and continue from the returned next.
5. Once the Values header is gathered, compare its fingerprint with the cached
   descriptor's before interpreting tokens. The fingerprint belongs to the
   file's header; a READ packet envelope does not repeat it. End at eof; handle
   the status and an absence of progress.

## The fingerprint and changes of the model

The fingerprint is the FNV-1a-64 of the canonical immutable descriptor. It
includes names, shape, endpoint order and capabilities and the enum dictionary.
It also covers type names and attribute areas, so a renamed type or switching
`TELEMETRY_TYPE_NAMES` changes the fingerprint; names off gives a descriptor
that is still v3.1, without names. Live values, owner and callback pointers and
a slot's Ready or empty state are not included. A slot rebind, a Field mutation
or an owning-to-borrowed output change with the same canonical shape does not
change the descriptor's bytes.

The fingerprint ties the descriptor and Values together. It is not a checksum of
live values and not connection state. The application decides when to refresh
the descriptor: on a connection, new firmware or a new model, or an explicit
mismatch refusal. An offline export must keep both files. A new descriptor
changed after a reordering, a name, type or capability change - the consumer
updates its schema.

The hash is computed once at Descriptor construction, at compile time in a
constexpr declaration. The fingerprint bytes in the header count as zero during
hashing; later reads return the identity already cached. The paths and
declaration order of the outside resource filesystem are not part of this
descriptor hash. A generic LIST/STAT/READ/WRITE/SAVE packet adds no
fingerprint; a one-time agreement between peers, when needed, belongs to the
application, for example [Bind/Exchange](../../examples/structured_protocol/README.md).

## Lifetime, concurrency and errors

A Descriptor borrows the underlying tables and names; a DescriptorView also
borrows the owning Descriptor. A DescriptorFile borrows its source. A ValuesFile
does not borrow the Descriptor itself: it copies the FieldIndex and the
fingerprint, but the underlying tables and names and the Workspace stay external
storage.

Parallel operations through a shared Workspace, copies of one ValuesFile
included, need an outside lock or separate provider and Workspace instances.
Names and metadata do not change; the owner's state is synchronized by the
application. The output does not overlap the Workspace when Values has a
scratch-backed Field.

**The whole** Values READ output span must be disjoint from live application
objects: the provider writes the header, a status and the payload. The payload
overlap guard of one Field does not check the surrounding bytes. This caller
contract holds for a header-only read too; it keeps the owner from being changed
before its getter or encoding.

The Descriptor or DescriptorFile source and metadata stay immutable. A
destination may not overwrite packed source bytes or borrowed metadata; a packed
DescriptorFile read uses `memcpy`. The allowed protocol request/reply overlap
does not allow a response to overlap the provider's source storage.

| Result | Meaning |
| --- | --- |
| Descriptor invalid/error | The metadata or profile was rejected; the provider is not published as a valid schema |
| `BufferTooSmall` | No room for the progress needed / a whole Values token |
| `InvalidCursor` | The cursor is not a valid offset or token boundary |
| `InvalidData` | A forbidden output/scratch overlap for Values |
| `InternalError` | The Values Workspace configuration does not allow the operation |
| A Values token `Unavailable` | The binding or target is unavailable; the token is fixed-size, without a value |

When a prefix is already finished before the problem token, Values returns the
prefix as Ok and the next of exactly that token; the next READ reaches the
problem without repeating getters already run. Dispatch, resource and token
statuses have different domains.

<a id="javascript-number-та-точні-біти"></a>

## JavaScript: Number and exact bits

The [JS client](../../web/telemetry.js) reads F32/F64 through a `DataView` in an
explicit little-endian order and returns a JavaScript `Number`. This is a
numeric API:

| Wire type / case | JS contract |
| --- | --- |
| A finite F32 value | Decode gives the exact binary32 value as a Number; encode rounds the Number to binary32 and rejects a finite overflow |
| A finite F64 value | A Number keeps the binary64 value |
| `-0`, `+Infinity`, `-Infinity` | The category and sign are kept; for negative zero use `Object.is(value, -0)` |
| NaN | Decode and encode keep the numeric category NaN; the exact payload, sign and signaling/quiet bits are not guaranteed |
| U32/S32 | Exact 32-bit integers as a Number |
| U64/S64 | Exact 64-bit integers as a BigInt |

For example, the F32 bytes `01 00 80 7f` mean a signaling NaN with the bits
`0x7f800001`. After `decodeValue()` and `encodeValue()` a JS engine may return
another NaN, a quiet NaN among others. No particular NaN bit pattern after a
Number round trip is part of the contract. Check `Number.isNaN(value)` instead
of comparing with `NaN`.

To forward an IEEE-754 representation exactly, keep and pass the bytes received
without a float decode and encode:

```js
const wireBytes = receivedPayload.slice(); // Your own copy of the payload bytes needed.
const value = ts.decodeFieldValue(model, fieldId, wireBytes); // For the UI / calculations.
// The transport passes wireBytes when the original must be reproduced byte by byte.
```

Another explicit application contract is to declare the raw representation as a
`std::uint32_t` / `std::uint64_t` payload instead of F32/F64. In JS that is a
U32 Number or a U64 BigInt; the matching integer codec keeps every bit, a NaN
payload included. That is another wire type and should not be swapped on the
client side alone. The files, resource READ replies and transport bytes
themselves do not change float bits; the limit is about converting to a Number.
The C++ canonical codec carries the existing floating representation through
`std::bit_cast`, without a JS conversion.

The [client tests](../../tests/structured/client/Check.mjs) check finite extrema,
subnormal values, negative zero, infinities and several positive and negative
signaling and quiet NaN patterns for F32/F64. For NaN they require the numeric
category, and for a U32/U64 relay exact equality of the bytes received.

## Clients and examples

| Task | Complete source / check |
| --- | --- |
| Mixed reflected DTOs, an immutable descriptor and Values | [Device.hpp](../../examples/structured_client/Device.hpp), [client README](https://github.com/shpegun60/telemetry-ux/blob/a336b8c2984d5adf235b0791b545a37d3da3cc8b/examples/structured_client/README.md) |
| An independent JS parser and codec, U64/S64 BigInt and shape-driven payloads | [Client API](../../tests/structured/client/README.md), [telemetry.js](../../web/telemetry.js) |
| Provider internals, the exact default and profile contracts | [V3 README](../../lib/integration/telemetry/v3/README.md) |
| The exact bytes, header, record and fingerprint reference | [Wire v3.1](../WireV3.md) |
| The limits of the host, sanitizer, ARM and H7S evidence | [Descriptor checks](../../tests/structured/descriptor/README.md), [Values checks](../../tests/structured/resources/README.md) |
| Receive framing, LIST and file transfer | [Transport walkthrough](TransportWalkthrough.md) |
