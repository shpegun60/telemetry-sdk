# Resource files and providers

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.

[API Overview](APIOverview.md) · [Guide](README.md) · [Resource API](../../lib/resource/README.md) ·
[Transport reference](TransportAndResources.md) · [Descriptor/Values](DescriptorAndValues.md)

`resource` registers a flat list of file names and callbacks. A provider decides
where the bytes come from and how they are written: RAM, a Flash backend, a
serializer or other application storage. Registering a path creates no file in
FatFs and no folder on a medium. The generic resource works independently of
telemetry. The complete runnable example is
[Resources.cpp](../../examples/user_guide/Resources.cpp).

For local file access `<resource/Resource.hpp>` is enough: the generic core is
header-only and needs no telemetry Model, Codec, Workspace or endpoint tables.
The packet protocol is added separately through `<resource/protocol/Protocol.hpp>`
with the compiled `Protocol.cpp`. The client builders and parsers are in
`<resource/protocol/Packets.hpp>` and are header-only. Add the telemetry providers
explicitly to publish the descriptor and values or an optional RPC mailbox; the
generic resource core does not depend on them.

## Navigation

- [Public types and headers](#public-types-and-headers)
- [Objects and ownership](#objects-and-ownership)
- [Register read-only bytes](#register-read-only-bytes)
- [Provider signatures](#provider-signatures)
- [ChunkWriter for bounded output](#chunkwriter-for-bounded-output)
- [The Filesystem and FileView API](#the-filesystem-and-fileview-api)
- [Read, the cursor and EOF](#read-the-cursor-and-eof)
- [Write, consumed and final](#write-consumed-and-final)
- [Save](#save)
- [Status and declared capability](#status-and-declared-capability)
- [The path through the packet protocol](#the-path-through-the-packet-protocol)
- [An RPC mailbox as a read/write provider](#an-rpc-mailbox-as-a-readwrite-provider)
- [Examples and checks](#examples-and-checks)

## Public types and headers

The factory `resource::file(path, provider)` returns a `FileEntry`. For
operations a user gets a `FileView` from the filesystem; a path is not the
address of an object on a medium and starts no automatic file creation.

| Public object | Header / source | Role |
| --- | --- | --- |
| `file()`, `FileEntry`, provider concepts | [File.hpp](../../lib/resource/File.hpp) | Bind a path to an outside provider; the descriptor has private internals |
| `FileView`, `FileIterator` | [FileView.hpp](../../lib/resource/FileView.hpp) | Borrowed access to one file and lazy enumeration |
| `FileSystem<N>`, `FileSystemView`, `filesystem()` | [FileSystem.hpp](../../lib/resource/FileSystem.hpp) | A fixed descriptor array and a runtime facade |
| `BytesFile` | [BytesFile.hpp](../../lib/resource/BytesFile.hpp) | A read-only provider over outside bytes |
| `ChunkWriter` | [ChunkWriter.hpp](../../lib/resource/ChunkWriter.hpp) | Bounded byte output for writing your own provider |
| `Status`, transfer results, spans, indexes and the cursor | [Types.hpp](../../lib/resource/Types.hpp) | The shared types of resource operations |
| `resource::protocol::process()` | [Protocol.hpp](../../lib/resource/protocol/Protocol.hpp), [Protocol.cpp](../../lib/resource/protocol/Protocol.cpp) | One whole resource packet → a filesystem operation → a reply |
| `resource::protocol::client` | [Packets.hpp](../../lib/resource/protocol/Packets.hpp) | Request builders and checked borrowed reply parsers |

`<resource/Resource.hpp>` gathers the generic headers of the table's first part;
the protocol and `integration/telemetry/v3` stay separate explicit includes. A
shared namespace does not turn providers or the ChunkWriter into a transport.

## Objects and ownership

```mermaid
flowchart LR
    B[Application bytes / storage] --> P[Provider object]
    P --> D[FileEntry borrows provider and path]
    D --> F[FileSystem owns descriptor array]
    F --> V[FileSystemView / FileView borrow descriptors]
    V --> L[Local stat / read / write]
    V --> R[Resource packet processor]
    T[Application complete-frame receiver] --> R
```

A `FileSystem` owns its descriptor array; the provider and path storage are
outside. Views and iterators borrow that array; copying a view does not copy a
provider. Keep the FileSystem, paths and providers at stable addresses until
every consumer is done. Existing views stay bound to the original descriptor
storage after a copy or move of the filesystem.

The resource core adds no locks. The provider or the application synchronizes
mutable storage, parallel reads and writes and its own continuation state; a
`const read()` alone guarantees no coherent snapshot and no safe concurrent
update of the bytes.

## Register read-only bytes

The complete declarations and a small local read function:

```cpp
#include <resource/Resource.hpp>
#include <array>

namespace file_demo {
inline constexpr std::array versionBytes{
    std::byte{1}, std::byte{0}, std::byte{0}, std::byte{0}};
inline constexpr resource::BytesFile version{versionBytes};
inline constexpr auto files = resource::filesystem(
    resource::file("/device/version.bin", version));

inline bool readVersion(std::array<std::byte, 4>& output) noexcept {
    const auto result = files[0].read(0, output);
    return result.status == resource::Status::Ok &&
           result.written == output.size() && result.eof;
}
} // namespace file_demo
```

A `BytesFile` has a read-only interface, but its source may be mutable. It takes
`std::span<std::byte, N>` or `std::span<const std::byte, N>` (a dynamic extent
too), an lvalue `std::array<std::byte, N>` and an lvalue C array
`std::byte[N]`, const arrays included. Only the span is copied; later changes of
the source are seen on later reads. The byte storage outlives the provider and
every read; the application synchronizes its changes. `read()` uses `memmove`,
so it allows the source and output to overlap, but then a write may change a
mutable source.

Direct owning array temporaries and conversion proxies are rejected. An explicit
span is already a borrowed view, so the caller is responsible for the storage
even when the span itself is passed as a temporary. A size over `FileSize`/u32
is a definition error: constexpr construction does not compile, and runtime
construction ends execution. Do not pass a temporary provider or a path from a
temporary string. A path starts with `/`, does not end with `/`, has no empty
`//`, `.` or `..` components, backslash or control bytes. Paths in a filesystem
are unique. An invalid constexpr definition does not compile; an invalid runtime
definition breaks the contract and ends execution.

Path validation rejects ASCII control bytes, DEL among them, but does not check
UTF-8 for the other bytes. If the UI or your transport needs UTF-8 paths, the
application ensures it. Telemetry endpoint names have their own UTF-8 contract;
it does not carry over to resource paths.

A FileIndex is a u32 position in declaration order. A path is not tree
traversal or an automatic path lookup in a backend. For a remote consumer LIST
ties paths to indexes; a local consumer may pin a named index constant.

## Provider signatures

A provider has exact return types and `noexcept`. `size()` is required; at least
one of the read and write operations is required.

| Signature | When it is called | Contract |
| --- | --- | --- |
| `resource::FileSize size() const noexcept` | An explicit STAT or size operation | The current file size, u32 |
| `resource::ReadResult read(resource::Cursor, resource::Output) const noexcept` | READ | Write a bounded prefix; return `next`, `written`, `eof` |
| `resource::WriteResult write(resource::Cursor, resource::Input, bool final) noexcept` | WRITE | Take a bounded prefix; return `next`, `consumed`, `complete` |
| `resource::SaveResult save(resource::Cursor) noexcept` (optional) | SAVE | Persist what the file holds now, at once or in steps; return `next`, `complete` |

`Cursor` is u64 opaque provider state; `Input` is `span<const byte>`, `Output`
`span<byte>`. A byte provider often uses an offset; a streaming serializer may
use its own state. The generic core does not substitute the returned cursor with
arithmetic.

The operations are synchronous: a provider uses `Input`/`Output` during the
call, and the caller does not free or change these bytes until it returns. If a
backend defers work, it copies the bytes it needs into its own storage before
returning. A `FileEntry`, FileView and the filesystem do not extend a buffer's
lifetime and add no asynchronous transfer state.

A read-only provider may be const. WRITE is possible only when the exact
operation can be called with the provider's real constness. A file that only
writes needs `size()` too. A missing operation callback decides the capability;
no separate runtime flags registry is added.

To check a custom provider at compile time there are five public predicates:

| Predicate | Condition |
| --- | --- |
| `resource::SizedProvider<T>` | The exact const noexcept `size()` from the table above |
| `resource::ReadableProvider<T>` | The exact const noexcept `read(cursor, output)` |
| `resource::WritableProvider<T>` | The exact noexcept `write(cursor, input, final)`, callable on `T&` |
| `resource::SavableProvider<T>` | The exact noexcept `save(cursor)` returning `SaveResult`, callable on `T&` |
| `resource::Provider<T>` | `T` is not volatile, has a size and at least one read or write operation |

For example, `static_assert(resource::Provider<MyProvider>);` checks the
declaration contract before registration. `FileOps` is a generated low-level
record of function pointers; an opaque `FileEntry` is bound through
`resource::file()`, with no hand-made callbacks or descriptor internals.

## ChunkWriter for bounded output

`resource::ChunkWriter` helps a provider compose bytes into a borrowed output.
It counts the committed bytes but keeps no resource cursor: the provider returns
the continuation itself through `ReadResult::next` or `WriteResult::next`.

| API | Contract |
| --- | --- |
| `explicit ChunkWriter(Output output) noexcept` | Borrows the span; its storage stays reachable while the writer is used |
| `std::size_t written() const noexcept` | The total number of committed bytes |
| `std::size_t remaining() const noexcept` | The free capacity in the output |
| `bool empty() const noexcept` | `written()==0`, whatever the whole capacity |
| `bool writeAtomic(Input input) noexcept` | Copies the whole input and returns true; if it does not fit, false with no change of bytes or count |
| `std::size_t writePartial(Input input) noexcept` | Copies the prefix that fits; returns the count of that input |

Both write operations use `memmove` and allow the input and output to overlap.
The atomic operation suits a whole token, the partial one a byte-stream prefix.
The writer adds no allocation, synchronization or commit to a storage backend.

`writeAtomic` means only "the whole input or no byte" for this output span. It
is not a CPU atomic operation, a lock or a filesystem transaction.

## The Filesystem and FileView API

A `FileSystemView` is a small copyable facade; a `FileView` one file
descriptor. Both borrow the backing storage.

| API | Result / callback |
| --- | --- |
| `resource::file(path, provider)` | A borrowed FileEntry; construction does not read storage |
| `resource::filesystem(entries...)` | A FileSystem with a fixed descriptor array |
| `files.view()` | A FileSystemView, borrowing only from an lvalue filesystem |
| `files.fileCount()` / `files.size()` / `files.empty()` | The number of descriptors; no provider callback |
| `files.path(index)` | A string view; an invalid index gives an empty view |
| `files[index]` | A lazy FileView; an invalid index is kept in an invalid view |
| `files.stat(index)` | A FileStat; calls the provider's `size()` only for a valid file |
| `files.read(index, cursor, output)` | ReadResult |
| `files.write(index, cursor, input, final=false)` | WriteResult |
| `FileView::valid()` / explicit bool | The descriptor exists; no provider callback |
| `FileView::index()` / `path()` | Metadata without a provider callback |
| `FileView::readable()` / `writable()` | The declared operation capability without a provider callback |
| `FileView::stat()` / `read(cursor, output)` / `write(cursor, input, final=false)` | An explicit provider operation |
| range-for over files or a view | Lazy FileViews in declaration order; no provider callback |

In the table `files` may be a FileSystem or a FileSystemView. Enumeration calls
no `size`, getter or storage operation. A fragment with the `file_demo`
declarations above:

```cpp
void inspectFiles() {
    for (const auto file : file_demo::files.view()) {
        const auto index = file.index();
        const auto path = file.path();
        const bool readable = file.readable();
        const bool writable = file.writable();
        const auto stat = file.stat(); // explicit provider.size()
        (void)index;
        (void)path;
        (void)readable;
        (void)writable;
        (void)stat;
    }
}
```

## Read, the cursor and EOF

`ReadResult` has the fields `status`, `next`, `written`, `eof`. The constructor's
order is `{status, nextCursor, byteCount, atEnd}`, whatever the in-memory
layout. A successful provider cannot return written > output.size().

Start with cursor 0. Use exactly `written` bytes, then continue from `next`. EOF
may come with the last bytes; it is not a separate empty read. At EOF a byte
provider returns Ok, written=0, eof=true. For a cursor > size a BytesFile gives
InvalidCursor.

```cpp
bool readVersionInParts() {
    resource::Cursor cursor = 0;
    std::array<std::byte, 2> chunk{};
    std::size_t received = 0;
    for (;;) {
        const auto result = file_demo::files[0].read(cursor, chunk);
        if (result.status != resource::Status::Ok || result.written > chunk.size())
            return false;
        received += result.written;
        cursor = result.next;
        if (result.eof) return received == file_demo::versionBytes.size();
        if (result.written == 0) return false; // application avoids a stalled loop
    }
}
```

This is a byte-provider recipe. For Values tokens the chunk must hold
`maxTokenSize()`; the header and a whole value token have different cursor
rules. More in [Descriptor/Values](DescriptorAndValues.md).

## Write, consumed and final

`WriteResult` has the fields `status`, `next`, `consumed`, `complete`. The
constructor: `{status, nextCursor, byteCount, finished}`. `final=true` says the
submitted input ends the transfer; the provider decides when the commit is done.
The generic core adds no transactions, persistence or rollback.

`final` and `complete` are not interchangeable: the caller sets the first, the
provider returns the second. `complete=true` does not by itself mean
`next==size()`; the particular provider decides the cursor and the completion.
Its contract also decides whether the end can be sent as a separate WRITE with
an empty input.

A provider may take only a prefix. Keep the rest of the input and repeat the
WRITE from the returned `next`; send final=true again if the suffix is still the
last. Do not drop unconsumed bytes and do not do cursor += input.size().

The complete [SettingsFile](../../examples/user_guide/Resources.cpp) takes at
most two bytes per WRITE. An excerpt of its local consumer after the
declarations from that file:

```cpp
resource::Cursor cursor = 0;
const std::array data{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}};
resource::Input remaining{data};
while (!remaining.empty()) {
    const auto result = guide::files[guide::Settings].write(cursor, remaining, true);
    if (result.status != resource::Status::Ok || result.consumed == 0 ||
        result.consumed > remaining.size()) break;
    cursor = result.next;
    remaining = remaining.subspan(result.consumed);
    if (result.complete) break;
}
```

This fragment shows progress; a production consumer also reports success only
when every byte was consumed and provider.complete=true. The example's RAM
storage does not survive a reset.
[Device NoteFile](../../examples/device_integration/Api.cpp) shows the same
contract behind an application facade.

## Save

WRITE `final` ends the file; SAVE is a separate request that asks the provider
to keep what the file holds now across a power cut. A provider that has
`save(Cursor)` is Savable; there is nothing else to declare. `SaveResult`
carries `status`, `next` and `complete`; constructor
`{status, nextCursor, finished}`. A provider that persists at once returns
`{Ok, cursor, true}`. Slow storage persists in steps: each unfinished Ok step
returns a moved cursor and `complete=false`, and the client sends SAVE again
from `next` until `complete=true` - so the task serving requests never waits
for a flash erase. An error returns the cursor unchanged and is not complete.
SAVE to a file without `save()` answers `NotWritable`. Cursor 0 starts a new
save: a client whose save was cancelled or timed out starts again from 0, and
the provider must not continue the old one - a WRITE may have changed the
file in between.

```cpp
resource::SaveResult save(resource::Cursor cursor) noexcept
{
    if (cursor == 0)
        flash.begin(bytes);                  // a new save, of what the file holds now
    if (!flash.step())                       // one sector, then return
        return {resource::Status::Ok, cursor + 1, false};
    return {resource::Status::Ok, cursor, true};
}
```

## Status and declared capability

| Status | Meaning |
| --- | --- |
| `Ok` | The operation returned a normal result; check the count and eof/complete |
| `InvalidFile` | The index does not belong to the filesystem |
| `NotReadable` / `NotWritable` | The operation callback is missing |
| `InvalidCursor` | The provider rejected the continuation position or state |
| `CursorExpired` | The provider no longer has the requested continuation state |
| `BufferTooSmall` | The provider or protocol cannot start the progress needed in the span |
| `InvalidData` | The provider or protocol rejected the input |
| `InternalError` | An internal or provider configuration error |
| `NoRoom` | There is no room on the device for what is written or saved. Since 1.8.0; may still change |
| `Busy` | Not now: the same request may be good a moment later. Since 1.8.0; may still change |
| another number | It comes from a device made later than this program. That request failed, and nothing else did |

On a core InvalidFile, NotReadable or NotWritable the provider is not called, the
cursor is unchanged and the byte count is 0. Declared writable does not mean
every request is accepted: a provider may refuse by its own rules.
`resource::WriteResult` and `telemetry::WriteResult` are different types and
domains.

### No room, and not now

These two are yours to say, in `write()` and `save()`, and `Busy` in `read()` too:

```cpp
resource::WriteResult write(resource::Cursor cursor, resource::Input input, bool final) noexcept
{
    if (logging)                                         // the device writes this file itself just now
        return {resource::Status::Busy, cursor};
    if (cursor > room.size() || input.size() > room.size() - cursor)
        return {resource::Status::NoRoom, cursor};
    // ...
}
```

| Return | When |
| --- | --- |
| `NoRoom` | The flash or the buffer is full, and will be in a minute as well. Say it at the first piece if the device knows by then: after a later one the file may be part old and part new |
| `Busy` | Waiting helps, and a person or a program may ask again: the device writes the file itself, or erases a sector. Nothing of this request was done |
| `NotWritable` | It is never written. A file without `write()` answers so by itself |
| `InvalidData` | There is room, and the content is wrong |
| `InternalError` | None of these |

**Programs built before 1.8.0 do not know the two numbers.** Tried with `ConnectionSession` of 1.6.0 and of 1.7.0, a device that answers
`NoRoom` to a piece of a file:

| | What the older program does |
| --- | --- |
| over TCP | **The connection ends**, with "Malformed or oversized TCP frame", and it does not know whether the piece was written |
| over a serial port | That write fails, with an answer that cannot be read. The connection stands |

So where a device is reached over TCP by programs that are not built anew, let it say `InternalError` as before. A program built with
1.8.0 or later takes any number for the refusal of that one request, also of Fields, Commands and Services, so the next
number will not ask this again.

`FileFlags` is an alias of `FileFlag`: `None=0`, `Readable=1`, `Writable=2`,
`Savable=4`. `operator|` joins capabilities; `resource::has(flags, bit)` checks
that all the bits of the argument `bit` are set. For example,
`resource::has(file.stat().flags, resource::FileFlag::Readable)` checks the
declared read capability. For enumeration without a provider `size()` callback
use `FileView::readable()`/`writable()`/`savable()`.

## The path through the packet protocol

`resource::protocol::process(FileSystemView, Input request, Output response)`
takes **one whole packet** and returns `Reply{status, written}`. The processor
supports LIST, STAT, READ, WRITE and SAVE; the transport assembles frames,
decides delivery and retries and sends exactly the written bytes.

A READ request holds a file index and a cursor with no requested byte count. The
response's capacity decides the room for the provider's output; the protocol
limits the payload to 65535 B. A partial READ or WRITE here means part of a file
transfer in a whole packet, not passing an incomplete network frame to the
processor. No resource cursor replaces UART or TCP frame assembly.

```text
Byte stream chunks → application framer → one resource packet
    → protocol::process → filesystem → provider operation
    → committed reply prefix → application transport
```

Before a WRITE the processor checks there is room for the whole reply, so it
does not write when the reply would not fit. Packet encoding, header lengths,
flags and error envelopes belong to the
[resource protocol reference](../../lib/resource/protocol/README.md).
[TransportWalkthrough](TransportWalkthrough.md) walks through client-side LIST,
path selection and READ and WRITE in portions. An incomplete UART or TCP chunk is
not passed straight to the processor. `tcp::DeviceServer` serves the device's
files this way beside telemetry, the application's own files among them.

## An RPC mailbox as a read/write provider

For automatic typed forming of requests and decoding of replies use the
[RpcClient](../RpcClientV1.md). For several admitted clients, the
[RpcSessionPool](../RpcSessionsV1.md): each slot has its own mailbox and
FileSystemView, and the same `/telemetry/rpc.bin` may lead to different
providers. The generic filesystem and the Resource wire do not change with it.

The optional [`RpcMailbox`](../../lib/integration/telemetry/v3/RpcMailbox.hpp)
publishes FieldWrite, Command, Service and FieldRead through ordinary Resource
WRITE and READ. Choose the CMake component `rpc_server`, which adds the Telemetry and Resource
dependencies. It is independent of the Descriptor/Values
`resource_adapter`; both can be chosen. Add the provider to
`resource::filesystem()` under an application path, for example
`/telemetry/rpc.bin`. Unlike an arbitrary RAM file, a WRITE here gathers a whole
request and `final=true` seals it; only the next `process(nowMs)` runs the
checked encoded Model operation. `complete=true` does not prove the callback
finished, or that it will run after a disconnect.

The mailbox borrows a stable lvalue `ModelView`, a mutable lvalue `Workspace`
and two non-overlapping caller-owned byte buffers. The request storage holds the
whole request with its 24-byte header; the result storage only the payload.
`size()` means the current read record: 32 bytes of status, or 32 bytes plus a
Ready payload, not the request capacity. A READ starts at cursor zero, and the
state is checked before the statuses. An EOF status snapshot in Pending does not
mean the RPC finished.

One application task owns the mailbox and the admission of one session. Before
`resource::protocol::process()` it checks the peer and the outside
`connectionGeneration` from the queue's metadata; the generation is not added to
the wire. It hands the final WRITE ACK to the transport before calling
`process()` for Pending. On a disconnect it cuts off the old ingress, changes the
generation and calls `resetSession()` serialized, outside an active callback. A
queue clear without a generation does not cut off a frame the old ingress queues
later.

Repeats of the same stored request do not run the callback a second time in this
session. After a break the operation's result may be unknown, and a retry of a
non-idempotent action in a new session may repeat its effect. The complete
bytes, capacity and lifetime rules and the limits of deduplication are in the
[RPC v1.0 contract](../RpcMailboxV1.md). The compilable
[host example](../../examples/rpc_mailbox/README.md) shows the file array, a
bounded queue, owner steps, delayed rejection of an old generation and the
client's decode.

## Examples and checks

| Need | Example / contract |
| --- | --- |
| Read-only bytes, a writable RAM file, partial transfer and a packet round trip | [Resources.cpp](../../examples/user_guide/Resources.cpp) |
| Files behind a public application facade | [Device integration](../../examples/device_integration/README.md) |
| Resource packets through a real COBS endpoint | [COBS integration](COBSIntegration.md), [host example](../../examples/cobs_integration/README.md) |
| Paths and providers of your own without telemetry | [Custom resources](../../examples/resources/README.md) |
| A Model's read-only descriptor and live values | [Descriptor and Values](DescriptorAndValues.md) |
| RPC through Resource WRITE and READ with one owner task | [RPC mailbox example](../../examples/rpc_mailbox/README.md), [wire contract](../RpcMailboxV1.md) |
| The exact local API and provider signatures | [Resource README](../../lib/resource/README.md) |
| Run the examples / the independent resource suite | [Example checks](../../tests/docs/README.md), [resource checks](../../tests/resources/README.md) |
