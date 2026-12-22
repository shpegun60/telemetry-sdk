# Codec and Workspace: canonical bytes and payload lifetime

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.

[API Overview](APIOverview.md) · [Guide](README.md) · [Model](Model.md) · [Fields](Fields.md) ·
[Tables and catalogs](../TablesAndCatalogs.md) · [Descriptor and Values](DescriptorAndValues.md)

The codec turns a supported native object into a fixed-size little-endian
payload. An object that already exists can be filled through
`decode(bytes, object)` without a Workspace. `Workspace` provides caller-owned
aligned storage for when a new object has to be created during a decode or an
encoded endpoint call. `decode<T>(bytes, workspace)` hides the Lease inside the
RAII result `Decoded<T>`; the explicit Lease API remains too. The bytes may stay
in the buffer after the object's lifetime ends, but the old references and
pointers must no longer be used.

Public implementation:
[Codec.hpp](../../lib/telemetry/codec/Codec.hpp),
[Workspace.hpp](../../lib/telemetry/codec/Workspace.hpp),
[StoragePolicy.hpp](../../lib/telemetry/codec/StoragePolicy.hpp).
This page describes the current C++20 API and the checks that actually run.

<a id="коли-вибрати-codec"></a>

## When to choose the codec

Choose the standalone codec when the application already knows the type `T` and
needs only `T ↔ bytes`: for example for a DTO in its own packet, or to keep
canonical bytes. Endpoint declarations, tables, catalogs, the TypeRegistry and a
Model are not needed. `<telemetry/codec/Codec.hpp>` and the include paths for its
current reflection dependencies are enough; there is no compiled `.cpp` for this
scenario. If the bytes have to select a Field, Command or Service by a runtime
ID, go to [encoded access](Model.md#encoded-api-catalog-index-або-modelview).

The codec itself allocates no heap. For `decode(bytes, object)` the native
storage already belongs to the caller; for the other two decode forms the
Workspace provides it. The space for the wire bytes is also the caller's in all
forms. The codec does not assemble a packet from UART or TCP chunks: pass the
complete payload of the matching `T`.

<a id="навігація"></a>

## Navigation

- [When to choose the codec](#when-to-choose-the-codec)
- [Wire shape](#wire-shape)
- [A complete standalone example](#a-complete-standalone-example)
- [Public codec API and statuses](#public-codec-api-and-statuses)
- [Decoded result: status and lifetime](#decoded-result-status-and-lifetime)
- [Workspace and Lease API](#workspace-and-lease-api)
- [Alignment, nested leases and lifetime](#alignment-nested-leases-and-lifetime)
- [Local object budget](#local-object-budget)
- [Encoded endpoint boundaries](#encoded-endpoint-boundaries)
- [Overlap rules](#overlap-rules)
- [Construction and structural limits](#construction-and-structural-limits)
- [A practical order of integration](#a-practical-order-of-integration)

## Wire shape

`ts::wireSize<T>` is the compile-time canonical extent. Aggregate padding,
native pointers and object bookkeeping are not transmitted. For a struct the
bytes go in the reflected member declaration order, for a `std::array` in element
order. Every scalar leaf is encoded on its own.

For supported C++20 aggregates the reflection facade uses the pinned Boost.PFR:
it provides the compile-time member count, the types and access to the members.
For enum dictionaries the facade uses the pinned `magic_enum` or explicit
entries. The codec transmits an enum as its underlying integer, not a name or a
dictionary; so decode does not require the code to be among the named entries.
The backend contracts and the full set of supported types are in
[Model: reflection](Model.md).

| Native shape | Canonical payload |
| --- | --- |
| `bool` | One byte: only 0 or 1 |
| Supported unsigned integer | Its fixed-width bytes in little-endian order |
| Supported signed integer | Full-width two's-complement bits in little-endian order |
| `float`, `double` | The IEEE binary32/binary64 bit pattern in little-endian order |
| Scoped enum | The canonical underlying integer; unnamed representable codes are allowed |
| `std::array<E,N>` | N consecutive payloads of `E` |
| Supported aggregate | The consecutive payloads of its members without native padding |
| `void` | No native object; standalone encode and decode are rejected at compile time |

NaN, infinity and unknown enum codes are not a codec error. They have
representable bits; the application's setter or Service checks whether they are
acceptable for its purpose. A non-canonical bool byte, for example 2, gives
`InvalidValue` before construction and before the application callback is
invoked.

An empty aggregate or `std::array<E,0>` may have `wireSize == 0` while keeping
its own native object lifetime. Empty spans overlap no range. This differs from a
missing Command or Service request `void`, for which no object is created at all.

<a id="повний-standalone-приклад"></a>

## A complete standalone example

The program encodes a nested aggregate with a `std::array` into a 17-byte payload
and shows all three decode forms. No Field, Command, Service, Model or compiled
sources are needed. The [complete runnable program](../../examples/user_guide/Codec.cpp)
also checks the golden bytes, that an existing object is unchanged on a refusal,
insufficient storage and LIFO.

```cpp
#include <telemetry/codec/Codec.hpp>

#include <array>
#include <cassert>
#include <cstdint>

namespace ts = telemetry;

struct Channel {
    std::uint16_t adc;
    float rms;
};

struct Measurement {
    std::array<Channel, 2> channels;
    std::uint32_t timestamp;
    bool valid;
};

int main()
{
    static_assert(ts::wireSize<Measurement> == 17);
    const Measurement source{{{{1234, 220.5f}, {2345, 221.75f}}}, 1000, true};
    std::array<std::byte, ts::wireSize<Measurement>> wire{};
    assert(ts::encode(source, wire) == ts::CodecStatus::Ok);

    // Existing object: decode directly, with validation before mutation.
    Measurement existing{};
    assert(ts::decode(wire, existing) == ts::CodecStatus::Ok);
    assert(existing.timestamp == 1000 && existing.valid);

    std::array<std::byte, ts::scratchBytes<Measurement>> storage{};
    ts::Workspace workspace{storage};
    {
        // New object: result owns its lifetime and reservation, not the bytes.
        auto result = ts::decode<Measurement>(wire, workspace);
        assert(result && result.status() == ts::CodecStatus::Ok);
        assert(result.value().channels[0].adc == 1234);
    }
    assert(workspace.used() == 0);

    {
        // Existing low-level API: caller manages the Lease explicitly.
        auto lease = workspace.reserve<Measurement>();
        Measurement* decoded = nullptr;
        assert(ts::decode(wire, lease, decoded) == ts::CodecStatus::Ok);
        assert(decoded == lease.get());
        assert(decoded->channels[1].rms == 221.75f);
    }
    assert(workspace.used() == 0);

    // An invalid bool at the end does not partially overwrite existing.
    wire.back() = std::byte{2};
    assert(ts::decode(wire, existing) == ts::CodecStatus::InvalidValue);
    assert(existing.timestamp == 1000 && existing.valid);
}
```

For both Workspace forms the reservation precedes the decode. If it succeeds but
the decode is refused, the bytes stay reserved until the result or lease is
destroyed. After a success, leaving the scope ends the object's lifetime and
returns the previous cursor.

<a id="public-codec-api-і-statuses"></a>

## Public codec API and statuses

| API | Result | Objects and contract |
| --- | --- | --- |
| `encode(const T& value, span<byte> output)` | `CodecStatus` | The existing T belongs to the caller; `output.size()` equals `wireSize<T>`; the native object and the output are disjoint |
| `decode(span<const byte> input, T& output)` | `CodecStatus` | The existing mutable nonvolatile T belongs to the caller; exact input length; the input is disjoint from all native bytes of the output, padding included; no Workspace needed |
| `decode<T>(span<const byte> input, Workspace& workspace)` | `Decoded<T>` | A new T is created in the Workspace; the noncopyable, nonmovable result holds the reservation and the object's lifetime, the backing bytes belong to the caller |
| `decode(span<const byte> input, Workspace::Lease<T>& lease, T*& output)` | `CodecStatus`; on success `output` points at the T in the Lease | A new T is created in a caller-managed fresh valid lease; exact input length; the input is disjoint from the complete Workspace span |
| `buffersOverlap(a,b)` | `bool` | Checks two byte ranges for overlap; an empty range is always disjoint |
| `buffersDisjoint(input,output,workspace)` | `bool` | Checks all three pairs; a helper for the stronger pairwise-disjoint contract |

All the functions listed are in the namespace `telemetry`; the public codec
operations are `noexcept`. The source object, the input bytes and the destination
stay alive and synchronized throughout the call. Decode copies the semantic
members into the native object, so after it returns it no longer borrows the
input bytes. A new T in a Workspace lives until the result or lease is destroyed,
not until the receive buffer is.

The standalone `encode` does not accept a larger output span automatically. If
the transport provided a big buffer, pass `output.first(ts::wireSize<T>)` after
your own capacity check. The endpoint read and Service APIs below have a
different capacity contract.

An existing-object decode first checks the exact length, the overlap and the
whole canonical representation, and only then writes all the members. A
preflight or representation refusal does not change the semantic values of the
existing object. This is not a CPU-atomic write and not synchronization: the
application provides exclusive access to the object and the input throughout the
call. Decode does not check business constraints, so a live `device.settings`
should usually be changed through a setter after a separate DTO decode.

The low-level `decode(input, lease, output)` checks the length, the Workspace
overlap, the lease capacity and the fresh state. Bool validation finishes before
object construction. `output` receives a pointer to the decoded object on success
or `nullptr` on a refusal, only after the last read of the input on that path.
So the object representation of the output pointer itself may be the input, as
long as it does not intersect the Workspace. An already constructed lease is not
used for a second decode; create a new scope or lease after the previous one is
released.

| `CodecStatus` | When returned | What the caller does |
| --- | --- | --- |
| `Ok` | The exact payload was encoded or decoded | Use the bytes, the existing object or the new object within the result's or lease's lifetime |
| `LengthMismatch` | The span size differs from `wireSize<T>` | Check the expected shape and the payload length |
| `InvalidValue` | Decode found a bool byte outside 0..1 | The existing object is unchanged; a new object is not yet constructed |
| `WorkspaceTooSmall` | Decode received an invalid reservation | Provide enough aligned capacity or release the outer leases |
| `Overlap` | The encode output intersects the native object; the decode input intersects the existing object or the Workspace | Use disjoint storage |
| `InvalidState` | The lease is already constructed, or the codec's internal cursor does not match the exact extent | For a repeated decode create a fresh lease; a cursor mismatch points at a broken implementation invariant |

Encode length and overlap errors do not write the output. Decode preflight and
representation errors create no new object and do not change the existing one; the
low-level output pointer stays null. On a repeated decode an already constructed
lease returns `InvalidState`, but its previous object stays alive until the lease
is destroyed.

<a id="decoded-result-status-і-lifetime"></a>

## Decoded result: status and lifetime

`Decoded<T>` is available through `<telemetry/codec/Codec.hpp>`. It holds a
`Workspace::Lease<T>` and a status, but owns neither the Workspace nor its
backing buffer. `T` is constructed directly in the reserved bytes; the result
holds no second copy of T. Returning an immobile result works through C++20's
guaranteed prvalue construction.

| `Decoded<T>` API | Meaning |
| --- | --- |
| `status()` | The `CodecStatus` of the finished decode |
| `hasValue()`, explicit `bool` | True only for `CodecStatus::Ok` |
| `value() &` | A mutable `T&` for a successful named result |
| `value() const&` | A `const T&` for a successful const named result |
| `value() &&`, `value() const&&` | Deleted: a reference is not taken directly from a temporary result |
| Copy/move | Deleted; the result stays in its scope |
| Destructor | Destroys T if it is constructed and releases the reservation |

There is no nullable pointer accessor; check the result first, then call
`value()`. Access on a failure is a contract violation and ends in `abort`. A
stored `T&` does not extend the result's lifetime. The Workspace and the backing
bytes must outlive the result and all references to its T.

A successful reservation stays active even for `LengthMismatch`, `InvalidValue`
or `Overlap`. On a refusal T is not constructed, but `used()` may be nonzero until
the result's destructor. An invalid reservation consumes no bytes. For several
results or explicit leases in the same Workspace LIFO destruction is needed
whatever the success status. To retry in fresh storage, end the previous result's
scope.

<a id="workspace-та-lease-api"></a>

## Workspace and Lease API

`Workspace` borrows a `span<byte>` without allocating. Its byte span may be in
static RAM, on the caller's stack or in other application-owned storage. The
Workspace itself and the bytes outlive all reservations; the application
serializes access to the cursor.

| `Workspace` API | Meaning |
| --- | --- |
| `Workspace{storage}` | Borrows the whole span, initial `used() == 0` |
| `storage()` | The full backing span, active outer leases and the free tail included |
| `used()` | The cursor of the occupied prefix, alignment gaps included |
| `reserve<T>()` | Returns a noncopyable, nonmovable aligned `Lease<T>` without construction |
| `scratchBytes<T>` | `sizeof(T) + alignof(T) - 1`: a sufficient fresh-span bound without assuming the initial alignment |

| `Workspace::Lease<T>` API | Meaning |
| --- | --- |
| `Lease{workspace}` / `workspace.reserve<T>()` | Reserves aligned native storage after the current cursor |
| `valid()` | The reservation exists; this does not yet mean the object is constructed |
| `constructed()` | T's lifetime has already begun |
| `get()` | A pointer to the constructed T, or null |
| `workspaceStorage()` | The complete Workspace span for overlap checks |
| `constructDefault()` | Default-initializes a trivially default-constructible T; the semantic members must be filled before reading |
| `constructFrom(factory)` | Constructs the exact T prvalue from a factory without a separate named T temporary |
| Destructor | Destroys the constructed object and returns the previous cursor |

The construction methods return null for an invalid or already constructed lease.
They do no wire validation. For bytes use the public `decode`, which checks the
representation before construction. `constructFrom` requires the exact T from the
factory; the Workspace itself does not turn factory exceptions into a status.
Encoded telemetry callbacks have their own `noexcept` contract.

A Workspace Lease supports a mutable object with a nothrow destructor. The
supported wire shape is additionally checked through `Type<T>` in the codec; a
reservation on its own does not make an arbitrary object fit for serialization.

<a id="alignment-nested-leases-і-lifetime"></a>

## Alignment, nested leases and lifetime

On a fresh Workspace `scratchBytes<T>` accounts for the worst-case leading
padding. If the caller explicitly provides `alignas(T)`, `sizeof(T)` bytes are
enough for one reservation. The actual cursor depends on the span's address and
on T's alignment.

```cpp
// Fragment: both leases are released automatically in reverse order.
std::array<std::byte, ts::scratchBytes<Measurement> + ts::scratchBytes<std::uint64_t>> storage{};
ts::Workspace workspace{storage};
{
    auto first = workspace.reserve<Measurement>();
    assert(first.valid());
    const auto outerUsage = workspace.used();
    {
        auto second = workspace.reserve<std::uint64_t>();
        assert(second.valid());
        auto* value = second.constructFrom([]() noexcept -> std::uint64_t {
            return 42;
        });
        assert(value && *value == 42);
    }
    assert(workspace.used() == outerUsage);
}
assert(workspace.used() == 0);
```

Leases and `Decoded<T>` results are released only in LIFO order. Nonmoving
objects and ordinary nested scopes give the needed order. Releasing an outer
lease before an inner one breaks the cursor contract. Do not keep decoded
pointers after leaving the owning lease's scope, and do not destroy the backing
bytes or the Workspace while a lease is active.

One reservation does not pin the value against the application's concurrent
access. The Workspace cursor, construction and destruction, and the use of the
object need agreed caller synchronization. For independent concurrent operations
it is convenient to give each execution context its own Workspace.

## Local object budget

Encoded endpoint thunks may keep small owning or decoded objects locally. By
default `TELEMETRY_STRUCTURED_LOCAL_BYTES == 32`; the public
`ts::maxLocalObjectBytes` has the same value. The macro is set identically in all
translation units before the telemetry headers are included.

| Encoded payload | Compile-time storage choice |
| --- | --- |
| Owning Field read | A native Value locally if `sizeof(Value)` fits the budget; otherwise a leased Value |
| Borrowed Field read | The getter returns `const Value&`; no value storage is created |
| Field write | The decoded native Value locally or leased |
| Command request | Void creates no object; an aggregate request locally or leased |
| Service request | The request gets the budget first |
| Owning Service result | The actual `ServiceResult<Response>` is checked against what is left of the budget after the local request |
| Borrowed / void Service response | No owning response payload storage is created |

The size of the wire payload and the native object size may differ because of
padding. The storage policy uses the native `sizeof`, the transport buffers use
`wireSize`. For a Service the size of the actual owning wrapper matters, because
the request lives during the callback and the response serialization. If the
request is leased, the whole local budget may still be available to the result
wrapper.

A zero budget directs the owning and decoded payload objects into the Workspace.
A borrowed response view or status bookkeeping does not turn into an owning
payload. Native typed returns and the wire bytes do not change with the macro.
The budget does not bound the total stack frame: compiler padding, spills,
wrapper bookkeeping, the callback's stack and nested application calls need their
own estimate.

Use the advertised requirements:

| Metadata | What the operation needs |
| --- | --- |
| `FieldEntry::readScratchBytes` | Owning getter storage; a borrowed getter has 0 |
| `FieldEntry::writeScratchBytes` | The decoded setter value; a read-only Field has 0 |
| `CommandEntry::scratchBytes` | The decoded request storage |
| `ServiceEntry::scratchBytes` | Simultaneous request and owning-result storage with the alignment allowance |
| `model.maxScratch()` | A fresh Workspace bound for one operation of any family |

Fields advertise the read and write requirements separately: a borrowed getter
may need no Workspace, while the setter of the same Field decodes a large Value.
The Values provider needs exactly the Field read scratch; see
[Descriptor and Values](DescriptorAndValues.md).

## Encoded endpoint boundaries

The checked entries in
[FieldTable.hpp](../../lib/telemetry/field/FieldTable.hpp),
[CommandTable.hpp](../../lib/telemetry/command/CommandTable.hpp) and
[ServiceTable.hpp](../../lib/telemetry/service/ServiceTable.hpp) establish the
payload bounds before the typed internal thunk is called.
[Encoded.hpp](../../lib/telemetry/detail/Encoded.hpp) uses the extents already
checked, keeping the bool validation before construction.

| Operation | Input | Output |
| --- | --- | --- |
| Field read | No payload | Capacity not less than `wireBytes`; the canonical prefix is written |
| Writable Field write | Exactly `wireBytes` | No response payload; the setter's status is returned |
| Command | Exactly `requestWireBytes`; a void request has 0 | No response payload; the Command's status is returned |
| Service | Exactly `requestWireBytes` | Capacity not less than `responseWireBytes`; a successful response writes the canonical prefix |

A write to a read-only Field reports `ReadOnly` without a setter callback. An
application refusal by a Service has dispatch `Ok`, the matching `ServiceStatus`
and `written == 0`. The declared successful response size is checked before the
callback, even if the particular callback later refuses or returns a void or
status-only result.

| `DispatchStatus` | Meaning at the endpoint boundary |
| --- | --- |
| `Ok` | Routing and codec finished; evaluate the application endpoint's status |
| `NotFound` | The packed group/entry does not exist |
| `InvalidPayload` | A wrong exact input, a bool representation or a forbidden overlap |
| `BufferTooSmall` | The output capacity is less than the declared successful payload |
| `WorkspaceTooSmall` | The required aligned payload storage is unavailable |
| `Unavailable` | The selected getter, setter, callback or OwnerSlot is empty |
| `InternalError` | An unknown Field or Command callback code, or a broken internal operation invariant |

A native setter with an empty slot returns `WriteResult::Unavailable`. The
encoded adapter detects a missing selected target as `DispatchStatus::Unavailable`.
If an engaged setter itself returned `WriteResult::Unavailable`, the dispatch is
successful and the application status is `Unavailable`. The fields of the result
tell these two cases apart.

The encoded tables release the leases they acquired themselves before returning,
on both success and refusal. The outer caller leases stay active; `used()` returns
to the cursor the operation entered with. A fully local endpoint does not touch
the Workspace storage; its span may be empty.

## Overlap rules

| Path | Allowed | A disjoint area is needed |
| --- | --- | --- |
| Standalone encode | Any valid native object with a separate output | All native bytes of T, padding included, against the output |
| Standalone decode into an existing object | Input from a separate receive buffer | The input against the native bytes of T, padding included |
| Standalone Workspace decode, both forms | Input from a separate receive buffer | The input against the complete Workspace span |
| Endpoint with required scratch | Request and response may be outside the Workspace | The wire spans against the complete Workspace span, active outer leases included |
| Fully local endpoint | The wire storage need not be disjoint from the unused Workspace | A borrowed native response still cannot intersect the output |
| Service request/output | Exact or partial overlap between input and output | The required Workspace scratch and the actual borrowed response against the wire output |

A Service decode finishes before the first response write, so one transport
buffer can be used for the input and the output. This does not allow overwriting
the object the callback returned as a borrowed response: its actual native
address becomes known after the callback and is checked before the encode. A
forbidden overlap gives `InvalidPayload` and zero reported payload bytes.

The complete Workspace span is checked whole, not just the free tail. This
protects the input and output from an active outer object that a nested operation
still uses. `buffersDisjoint` additionally checks the input against the output,
so it is stricter than the Service boundary. Use it when your application's
buffer layout requires exactly three disjoint spans.

<a id="construction-та-structural-limits"></a>

## Construction and structural limits

The codec fills every semantic member and does not treat the application's
default member initializers as telemetry metadata. An existing-object decode does
not construct T again and does not run the DMI. For a new T in a Workspace a
trivially default-constructible T is created without redundant value
initialization, after which the members are overwritten. For an aggregate with a
DMI, neutral construction names every member explicitly before the decode.

`ts::maxNeutralConstructionNodes == 1024` bounds only the construction expansion
of a nontrivial aggregate. A large trivial array is decoded by a loop and is not
expanded as such an initializer. This is a separate bound from
`Limits::maxExpandedValueNodes`.

| Structural bound | Current value |
| --- | ---: |
| Nesting depth | 32 |
| Members of one struct | 256 |
| Elements of one array | 65 536 |
| Canonical value bytes | 1 048 576 |
| Expanded value nodes | 262 144 |
| Nontrivial neutral construction nodes | 1 024 |

The supported representation and the recursive limits are checked through
[Type<T>](../../lib/telemetry/type/Traits.hpp) at compile time. Pointers,
references, raw array members, volatile fields and packed member alignment need a
separate application snapshot or DTO of a supported shape. `Model` and the
reflection roles are described in [Model](Model.md).

<a id="практичний-порядок-інтеграції"></a>

## A practical order of integration

1. Choose the aggregate request and response and check its `wireSize<T>` and the
   native `sizeof(T)`; the application's validator decides which values are
   acceptable.
2. For the standalone codec allocate the exact wire span and choose an existing
   object, a scoped `Decoded<T>` or an explicit fresh lease. For endpoint
   operations use the advertised wire and scratch requirements or the Model's
   maxima.
3. Assemble the complete transport payload and call the checked public boundary.
4. Check the routing and codec status, then the application status. Use only the
   reported `written` bytes and only references and pointers whose owning results
   or leases are alive.
5. End the result or lease scope before reusing the storage; the caller's
   synchronization covers the callback, the borrowed-response encode and the
   lifetime.

Runtime packet framing and delivery are described in the
[Transport walkthrough](TransportWalkthrough.md). Runnable examples of direct
encoded dispatch are in [Encoded.cpp](../../examples/user_guide/Encoded.cpp), and
the maintained codec checks are in the
[codec runner](../../tests/structured/codec/run.py).
