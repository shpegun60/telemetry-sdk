<a id="файли-ресурсів-пакети-та-encoded-доступ"></a>

# Resource files, packets and encoded access

[Guide](README.md) · [API Overview](APIOverview.md) · [Resource files](Resources.md) ·
[Descriptor and Values](DescriptorAndValues.md) · [Wire v3.1](../WireV3.md) ·
[Transport walkthrough](TransportWalkthrough.md)

The ready [COBS integration](COBSIntegration.md) uses the upstream
`cobs::Endpoint` from the sibling repository; the complete host project and its
checks are described in the [example README](../../examples/cobs_integration/README.md).

The separate [Resource API guide](Resources.md) explains the provider and
FileView signatures and the transfer results; [Descriptor/Values](DescriptorAndValues.md)
explains the Model providers and whole-token reads. This page collects the
whole path from files and encoded operations to packet and transport
integration.

Authors: Ruslan Kovtun (shpegun60), codexAi. MIT.

The native Field/Command/Service declarations are described in
[NativeApi.md](NativeApi.md). This page shows how to pass their values as
bytes, add files of your own and connect the handling to a transport. All the
handlers shown are synchronous. They create no UART, no TCP connection, no
task, no queue and no storage.

<a id="навігація"></a>

## Navigation

- [Which interface you need](#which-interface-you-need)
- [Adding files and setting paths](#adding-files-and-setting-paths)
- [Iterating files and getting a FileView](#iterating-files-and-getting-a-fileview)
- [Ready bytes: BytesFile and JSON](#ready-bytes-bytesfile-and-json)
- [A custom provider with read and write](#a-custom-provider-with-read-and-write)
- [LIST, STAT, READ and WRITE through the generic protocol](#list-stat-read-and-write-through-the-generic-protocol)
- [UART/TCP: a whole packet first](#uarttcp-a-whole-packet-first)
- [Direct encoded Model operations without the file layer](#direct-encoded-model-operations-without-the-file-layer)
- [Encoded without a Model: catalog indexes](#encoded-without-a-model-catalog-indexes)
- [Wire values and checking the results](#wire-values-and-checking-the-results)
- [Workspace, the local budget and a borrowed response](#workspace-the-local-budget-and-a-borrowed-response)
- [DescriptorFile and ValuesFile in the same table](#descriptorfile-and-valuesfile-in-the-same-table)
- [RpcMailbox through Resource WRITE/READ](#rpcmailbox-through-resource-writeread)
- [When the Bind/Exchange example is needed](#when-the-bindexchange-example-is-needed)
- [Building and what the examples check](#building-and-what-the-examples-check)

<a id="який-інтерфейс-потрібен"></a>

## Which interface you need

| Need | Interface | What the addressee selects |
| --- | --- | --- |
| Read/change a C++ value inside the program | The native tables of the [Native API](NativeApi.md) | A position or packed ID and the exact type |
| Pass one value or call as bytes without a Model | Family catalog `index().readEncoded/writeEncoded/executeEncoded/callEncoded` | The operation, the packed ID, the payload |
| Pass the same through the compiled boundary | `readFieldEncoded`, `writeFieldEncoded`, `executeCommandEncoded`, `callServiceEncoded` from a `ModelView` | The operation, the u32 packed ID, the payload |
| Offer a set of files with paths of your own | `resource::filesystem(file(path, provider), ...)` | The u32 file index |
| Pass file operations as packets | `resource::protocol::process(view, request, response)` | LIST/STAT/READ/WRITE/SAVE |
| Read the Model's description and all its Fields | `resource::telemetry::v3::DescriptorFile` and `ValuesFile` | Files added to the ordinary resource table |
| Assemble an RPC request, run one encoded dispatch and read the result | The optional `resource::telemetry::v3::RpcMailbox` | The resource file index, the transaction ID, the operation and the endpoint ID |
| Agree on the Model before control calls | The separate Bind/Exchange example | The connection context, which belongs to the transport |

A file index and a telemetry packed ID are different address spaces. A file
`WRITE` calls `provider.write()`. `ValuesFile` and `DescriptorFile` are
read-only; a change of a Field, Command or Service is routed to the encoded
endpoint indexes, the compiled ModelView adapter or the optional RpcMailbox.

<a id="додати-файли-та-встановити-шляхи"></a>

## Adding files and setting paths

A complete example with local access, JSON text, a partial write and packets
is [Resources.cpp](../../examples/user_guide/Resources.cpp). It uses only the
general resource library:

```cpp
#include <resource/Resource.hpp>

inline constexpr std::array versionBytes{
    std::byte{1}, std::byte{0}, std::byte{0}, std::byte{0}};
inline constexpr resource::BytesFile version{versionBytes};

inline constinit const auto files = resource::filesystem(
    resource::file("/device/version.bin", version));
```

`file("/your/path", provider)` both defines the path and binds a live object.
The next `file(...)` adds the next index. There is no separate registration of
paths, no `init()` for the table and no creation of directories. A file name
does not select a storage device: RAM, Flash, an SD card or the generation of
bytes is implemented by the provider.

A path is a flat label. `/logs/state.json` can be shown to a client as
folders, but the core does not walk a tree. A path starts with `/`, does not
end with `/`, has no empty components, `.`/`..`, backslash or ASCII control
bytes. A table cannot hold two identical paths. An invalid constexpr or
constinit declaration does not compile; an invalid runtime declaration
violates the contract and ends in `abort()`.

A stable string literal is the simplest way to give a path. A `std::string_view`
and an lvalue `std::string` are also borrowed: their text has to stay at the
same address. Keep the path text unchanged: construction checks it once.
`file()` rejects a temporary provider and owning strings. Creating a
`string_view` by hand does not extend the life of its source.

`FileIndex` is a u32 position starting from zero. Changing the order of the
declarations changes the indexes. A client can get the current order through
LIST; the core does no lookup by path. `path(index)` returns an empty view for
an invalid index; `stat/read/write` return `InvalidFile`. The `FileStat`
status distinguishes an empty file from an absent one.

`FileSystem<N>` owns the array of descriptors. The provider, its data and the
path texts remain in the application. `file()` returns an opaque immutable
`FileEntry`: its path, provider context and operation table are private.
Public access to the metadata and the operations is given by FileSystem and
FileView. `files.view()` gives a `FileSystemView`, which borrows exactly this
table. Do not destroy or move the table while a view is in use. Obtaining a
view from a temporary table is rejected. A copy of a view does not copy the
provider and does not extend its life.

<a id="перебрати-файли-та-отримати-fileview"></a>

## Iterating files and getting a FileView

```cpp
for (const auto file : files) {
    const auto index = file.index();
    const auto path = file.path();
    const bool canRead = file.readable();
    const bool canWrite = file.writable();
    // Show index/path. No provider has been called yet.
    (void)index;
    (void)path;
    (void)canRead;
    (void)canWrite;
}

const auto view = files.view();
for (const auto file : view) {
    const auto stat = file.stat(); // Now we explicitly ask for the current size/flags.
    if (stat.status == resource::Status::Ok) {
        // Use stat.size and stat.flags.
    }
}

const auto selected = view[1];
if (selected) {
    // selected.read(cursor, output);
    // selected.write(cursor, input, final);
}
```

`size()` of a table or view is the number of files, `empty()` tells whether
there are no entries. It is not the total amount of data; the byte size of an
individual file is returned by `file.stat().size`. `FileView` has `index()`,
`path()`, `valid()`, an explicit bool, the constexpr `readable()`/`writable()`
and `stat/read/write`. The capability methods check only that a callback
exists, without calling the provider. They do not guarantee that the storage
is ready or that an operation will succeed. Obtaining a facade with
`view[index]` checks the bounds: an absent entry gives `valid()==false`, an
empty path and false in both capabilities; the operations give `InvalidFile`,
and `index()` keeps the requested index.

`begin/end` give forward iterators that return a small FileView by value.
Iteration, `index()`, `path()` and `valid()` read only the descriptor; the same
holds for `readable()`/`writable()`. The provider's `size/read/write` are
called only through explicit operations. So a list of names can be built
without reading the SD card or a telemetry getter.
[Resources.cpp](../../examples/user_guide/Resources.cpp) checks this with a
counter of calls to `size()`.

A FileView or iterator borrows the descriptor table directly, not the small
FileSystemView object. `for (auto file : files.view())` is valid: the
temporary view does not own the table. FileSystemView is also a
`std::ranges::borrowed_range`. This lets you keep an iterator obtained from a
temporary view, but only while the **underlying FileSystem, the paths and the
providers** are alive. A temporary owning FileSystem does not turn into a
long-lived table; its `view/begin/end/operator[]` are rejected for an rvalue.
Do not dereference end and do not advance it further.

In the test example, the runtime facade
[DeviceResources.hpp](../../tests/resources/fixtures/resources/DeviceResources.hpp)
provides `device::resources::files()` of the type `resource::FileSystemView`.
A transport or UI can walk this view without telemetry templates:

```cpp
for (const auto file : device::resources::files()) {
    const auto stat = file.stat();
    // file.index(), file.path(), stat.status, stat.size, stat.flags
}
```

Add the include of this application header for such code. This is a demo
function, not a global registry of the library. It borrows the static table of
Descriptor/Values providers from DeviceResources.cpp. The demo's index names
are in `device::resources::fileIds::Descriptor` and
`device::resources::fileIds::Values`.

<a id="готові-байти-bytesfile-та-json"></a>

## Ready bytes: BytesFile and JSON

`BytesFile` is a read-only provider over a byte span or a live array of
`std::byte`. It does not copy the bytes and does not allocate memory. The
constructor accepts stable C arrays/std::array and explicit byte spans;
owning temporary arrays, conversion wrappers and hidden braced sources are
rejected. An explicit span has a contract of its own for the lifetime of the
backing storage.

```cpp
inline constexpr char text[] = "{\"ready\":true}";
inline const resource::BytesFile json{
    std::as_bytes(std::span{text}).first(sizeof(text) - 1)};
inline constinit const auto textFiles = resource::filesystem(
    resource::file("/status.json", json));
```

Here the application itself prepared the JSON and excluded the terminating
NUL. The `.json` extension does not start telemetry serialization and does not
set an HTTP Content-Type. If needed, the application's HTTP adapter does that.
For a changing JSON, the provider generates the text or takes a stable buffer
and determines its current `size()`. While the buffer changes, the application
ensures the consistency of the read.

In a `BytesFile` the cursor is a byte offset. At EOF a read gives `Ok`,
`written=0`, `eof=true`; past EOF, `InvalidCursor`; an empty output before EOF,
`BufferTooSmall`. A large u64 offset is checked before narrowing. The size of
the source must fit in u32. A copy of the provider borrows the same bytes; it
creates no snapshot. A read allows overlap with a mutable source through
`memmove`; such an output will change the backing bytes, so to keep the source
use a separate buffer.

<a id="власний-provider-із-читанням-та-записом"></a>

## A custom provider with read and write

An ordinary class with the exact `noexcept` signatures is needed. There is no
base class and no registration macro:

```cpp
resource::FileSize size() const noexcept;
resource::ReadResult read(resource::Cursor cursor,
                          resource::Output output) const noexcept;
resource::WriteResult write(resource::Cursor cursor,
                            resource::Input input, bool final) noexcept;
```

`size()` is always required; at least one of `read`/`write` must exist. A
missing `write` makes the file read-only, a missing `read` makes it
write-only. The capabilities are computed from the callbacks that exist, and
`stat()` asks for the current size. A provider may have a startup of its own;
the readiness of an SD driver or of application state is not created by the
resource table.

`Cursor` is a u64 opaque value of the provider. The core does not increment it
and does not compare it with `size()`. For a byte provider it is an offset;
for another format it may be a sequence or state token. Zero starts a
transfer. After that the client passes `result.next`, not a position it
computed itself.

| Result | What the client checks |
| --- | --- |
| `ReadResult{status, next, written, eof}` | The status; use only the first `written` bytes; continue from `next` until `eof` |
| `WriteResult{status, next, consumed, complete}` | The status; drop only `consumed` bytes of the input; continue from `next`; `complete` is the provider's confirmation |
| `FileStat{status, size, flags}` | The status before reading the size/capabilities |

`FileSize`, `written` and `consumed` are u32; `next` is the u64 Cursor. If the
provider computes a count in `std::size_t`, check the span and storage bounds
and that the count can be represented in u32 before converting. A plain cast
does not check for overflow; for a small fixed buffer its capacity already
sets the bound.

On `Ok` the count does not exceed the span provided. An unfinished operation
has to pass bytes or change the cursor. `Ok/0` with the same cursor and
`eof=false`/`complete=false` does not mean "repeat later"; it is a contract
violation. Return a suitable status, for example `BufferTooSmall`. A finished
operation with a zero count is normal.

On an error the provider returns the input cursor, a zero count and false
completion. The client discards the output of that operation. Side effects of
a write that were already made are not rolled back by the core: the provider
has to define that itself. The spans from the arguments of `read()`/`write()`
are valid during one synchronous call; a callback does not keep them for
later.

`final=true` marks the last part of the submitted input, but does not
guarantee that the provider accepted all of it. If `consumed < input.size()`,
submit the suffix again with the same `final=true` and the returned cursor. An
empty final input can end a transfer. `complete` is a separate confirmation;
the semantics of a write to Flash or of applying settings are set by the
provider. In [Resources.cpp](../../examples/user_guide/Resources.cpp) the RAM
provider takes at most two bytes: a three-byte final input needs two calls.
The client checks progress at every step.

<a id="list-stat-read-та-write-через-generic-protocol"></a>

## LIST, STAT, READ and WRITE through the generic protocol

```cpp
#include <resource/protocol/Protocol.hpp>
auto reply = resource::protocol::process(files.view(), completeRequest,
                                         responseBuffer);
// Only responseBuffer[0 .. reply.written) is sent to the transport.
```

`Reply{status, written}` is a local C++ result, not a packet struct. The
function writes the packet bytes into `responseBuffer` itself. Do not pass the
whole buffer with its unused tail, or the memory representation of `Reply`.

All numbers in a packet are little-endian. A u8 bool is only 0 or 1. There is
no NUL after the path or data. A packet has an exact length; extra bytes are
also an error.

| Op | Request | Response |
| --- | --- | --- |
| LIST=1 | `u8 op, u64 cursor` | `u8 status, u64 next, u8 eof, u16 dataSize, data[]` |
| STAT=2 | `u8 op, u32 index` | `u8 status, u32 size, u8 flags` |
| READ=3 | `u8 op, u32 index, u64 cursor` | `u8 status, u64 next, u8 eof, u16 dataSize, data[]` |
| WRITE=4 | `u8 op, u32 index, u64 cursor, u8 final, u16 dataSize, data[]` | `u8 status, u64 next, u32 consumed, u8 complete` |
| SAVE=5 | `u8 op, u32 index, u64 cursor` | `u8 status, u64 next, u8 complete` |

LIST returns `[u16 pathLength][path bytes]` for every whole entry. Its cursor
is the ordinal index of the next file, not a provider cursor. LIST calls
neither `size()` nor a provider read. STAT asks for the current size.
READ/WRITE use the provider cursor and its progress rules.

Request sizes: LIST 9, STAT 5, READ 13, WRITE `16 + dataSize`, SAVE 13 bytes.
The response header is 12 bytes for LIST/READ, 6 for STAT, 14 for WRITE and 10
for SAVE. SAVE asks a Savable provider to persist the file, repeated from
`next` until `complete`. A READ payload does not exceed 65535 bytes. A whole
LIST path together with its u16 length has to fit in 65535, so the maximum
path is 65533 bytes. The core allows longer local paths; a LIST packet will
return `InvalidData` on starting at such an entry. Additional paging rules are
in the [protocol README](../../lib/resource/protocol/README.md).

A malformed packet, a wrong final byte or an unknown operation may get a
one-byte `InvalidData` response. If a normal response header does not fit,
`Reply{BufferTooSmall, 0}` does not call the provider. The client checks
`written` before parsing the response and does not assume that every error has
the usual envelope. A provider result with an impossible count, status or
progress is turned into `InternalError`.

The Resource statuses are `Ok`, `InvalidFile`, `NotReadable`, `NotWritable`,
`InvalidCursor`, `CursorExpired`, `BufferTooSmall`, `InvalidData`,
`InternalError`, `NoRoom` and `Busy`. Their wire codes 0..10 are fixed in that
order; [any other number](Resources.md#status-and-declared-capability) is a refusal
too. `Readable=1`, `Writable=2`, `Savable=4`; a read/write file has flags=3.

<a id="клієнт-зібрати-request-і-перевірити-response"></a>

### Client: build a request and check the response

`<resource/protocol/Packets.hpp>` provides a header-only API in
`resource::protocol::client`. All the builders take a caller-owned `Output` as
the first argument:

```cpp
namespace client = resource::protocol::client;
std::array<std::byte, resource::protocol::wire::readRequestSize> request{};
auto built = client::makeRead(request, fileIndex, cursor);
if (built.status == client::BuildStatus::Ok) {
    // Pass only request[0 .. built.written).
    // The transport returns one fully assembled receivedPacket.
    auto parsed = client::parseRead(receivedPacket);
    if (parsed && !parsed.shortError && parsed.response.status == resource::Status::Ok) {
        consume(parsed.response.data); // Before the receive buffer is reused.
        cursor = parsed.response.next;
    }
}
```

| Builder | The remaining arguments |
| --- | --- |
| `makeList(output, cursor)` | The LIST cursor |
| `makeStat(output, index)` | The file index |
| `makeRead(output, index, cursor)` | The index and the provider cursor |
| `makeWrite(output, index, cursor, data, final)` | The index, the cursor, an `Input`, final |

The result of all the builders is `BuildResult{BuildStatus status, size_t written}`.
`Ok` means a ready prefix for the transport. `BufferTooSmall` and
`PayloadTooLarge` have `written=0` and leave the output unchanged. WRITE
accepts no more than 65535 bytes. Arrays, fixed spans and dynamic spans work
through the same checked API. The packet sizes are available as constexpr in
`resource::protocol::wire` from `Wire.hpp`.

`parseList(reply)`, `parseStat(reply)`, `parseRead(reply)` and
`parseWrite(reply, submittedBytes)` check the exact length, the status codes,
the flags, the boolean bytes and the declared counts. LIST checks all the
length-prefixed paths, their syntax and the maximum length of 65533. For WRITE
pass the payload length of exactly the request the response answers: the
parser checks `consumed <= submittedBytes <= 65535`.

`ParseResult::parsing` (`Ok`/`Malformed`) is kept separate from the remote
`response.status`. `if (parsed)` checks only that the parse was correct; a
provider may answer with an error in a correct packet. A single `InvalidData`
byte is also a correct response to a malformed request and has
`shortError=true`. In it only `response.status` is meaningful: the cursor,
counts and completion fields were not transmitted. A one-byte `Ok` or another
status is rejected by the parser. The caller checks cursor progress and
completion with the earlier request in mind; a READ/WRITE cursor may be
opaque.

**Parsed views borrow the received packet.** `ReadReply::data`, every
`std::string_view` from `ListReply::paths` and its iterators are valid while
the receive buffer is alive and unchanged. Use them before the next packet is
received into this buffer. A copy of a parsed result or of a path view does
not copy the bytes. The client allocates no memory and returns no owning
packet.

A complete runnable example with a local packet exchange:
[ResourceClient.cpp](../../examples/user_guide/ResourceClient.cpp).

<a id="uarttcp-спочатку-повний-packet"></a>

## UART/TCP: a whole packet first

`resource::protocol::process` accepts **one already assembled packet**. It
does not keep unread bytes between calls. One TCP `recv()` may give part of a
packet or several packets together. A UART DMA/IRQ callback does not define
its boundary either. Do not pass such a fragment straight into process.

The application's lower layer defines the boundaries, limits the accumulation,
assembles a complete packet and allocates each packet separately. It also owns
the framing, the integrity check, the timeout, receiving and sending, and the
disconnect. The library offers no hidden `PacketAssembler` and no ready socket
or UART driver. [Resources.cpp](../../examples/user_guide/Resources.cpp) only
demonstrates copying two known fragments into a buffer; the packet length is
known to the harness in advance. A real transport has to determine this length
itself before calling process.

`written=0` means there is no packet to send. After obtaining the response the
transport may need several send/DMA operations to transmit all `written`
bytes. The buffer and its contents stay alive until the physical transmission
ends. The next request does not use this same output while the transmission is
still reading it.

A repeated WRITE calls the provider again. A timeout does not prove that the
previous write did not happen. The retry policy, the repeatability of the
operation and the accounting of the result are defined by the application.
RpcMailbox has its own rules for stored duplicate requests; the generic core
does not carry them over to other providers.

<a id="прямі-encoded-операції-model-без-файлового-шару"></a>

## Direct encoded Model operations without the file layer

When the transport already has an operation, an exact u32 ID and a payload,
files are not needed. Encoded access has two paths: direct catalog indexes
without a Model, or a compiled adapter with a coherent ModelView. The
canonical methods, results and build requirements are in
[Model: Encoded API](Model.md#encoded-api-catalog-index-або-modelview). The
full [Encoded.cpp](../../examples/user_guide/Encoded.cpp) declares a Device,
Field/Command/Service tables, catalogs, a Model, a Workspace and a real
`onCompletePacket` that routes bytes to these APIs:

```cpp
namespace ts = telemetry;
auto field = ts::readFieldEncoded(model.view(), id, output, workspace);
auto write = ts::writeFieldEncoded(model.view(), id, input, workspace);
auto command = ts::executeCommandEncoded(model.view(), id, input, workspace);
auto service = ts::callServiceEncoded(model.view(), id, input, output, workspace);
```

`id` has the type `telemetry::PackedId` (`uint32_t`), output is
`std::span<std::byte>`, input is `std::span<const std::byte>`, and workspace
is `telemetry::Workspace&`. The upper 16 bits of the ID are the catalog
position, the lower ones the entry position. Each family has its own ID space:
Field 0, Command 0 and Service 0 can exist at once and mean different
callbacks. The order of declarations defines the identity; names or a TypeId
do not stand in for it. Before passing a wider external number into the u32 of
the adapter, check that it fits, so that the address is not truncated to a
different endpoint.

The same checked access exists in the runtime indexes:

```cpp
model.fieldIndex().readEncoded(id, output, workspace);
model.fieldIndex().writeEncoded(id, input, workspace);
model.commandIndex().executeEncoded(id, input, workspace);
model.serviceIndex().callEncoded(id, input, output, workspace);
```

The compiled Model adapter takes a `ModelView` by value and borrows its
tables. The four free functions need `model/Adapter.cpp`.
`abi/StructuredAbi.cpp` is needed for the explicit `requireStructuredAbi()`;
the `core` component adds both sources. The exact layout tag in the adapter
symbol and the explicit guard are different linked boundaries, not runtime
checks of every packet. The direct index and header-defined native operations
do not need these object files themselves.

In the example the application chose its own header: `u8 operation + u32 LE
ID`, then the native payload. This is **only the example's format**, not the
telemetry wire protocol or the resource LIST/STAT/READ/WRITE/SAVE.
`onCompletePacket` receives a complete packet; it does not implement UART/TCP
framing. The returned `guide::Reply` is a local result. A real transport
encodes its own response header and status explicitly and passes on only the
payload that was successfully written.

<a id="encoded-без-model-catalog-indexes"></a>

## Encoded without a Model: catalog indexes

A transport can take just the family indexes it needs from the application
facade:

```cpp
// Fragments: catalogs, input/output spans and Workspace are already alive.
auto read = fields.index().readEncoded(id, output, workspace);
auto write = fields.index().writeEncoded(id, input, workspace);
auto command = commands.index().executeEncoded(id, input, workspace);
auto service = services.index().callEncoded(id, input, output, workspace);
```

`fields`, `commands` and `services` here are **catalog tables**. A local
`FieldTable`/`CommandTable`/`ServiceTable` has no `index()`. An index is a
small copyable borrowed view; a facade may return it if the arrays and owners
have a stable, longer lifetime. No Model or registry is created for this call.
The endpoint selection and the canonical bytes are the same as in the compiled
adapter; the transport likewise defines the framing and the response envelope.
The choice between the paths is about module boundary and metadata
requirements, not about a different protocol or different callbacks.

Without a Model, the scratch needed can be taken from the entry metadata after
`index.find(id)`; check the pointer before dereferencing. A Field has separate
read and write requirements, a Command and a Service have `scratchBytes`. For a
direct index `Adapter.cpp` is not needed; the manual explicit ABI guard stays a
separate module-integration decision.

<a id="wire-значення-та-перевірка-результатів"></a>

## Wire values and checking the results

The canonical payload shape, the exact-length codec and the standalone decode
forms are described in [Codec and Workspace](CodecAndWorkspace.md#wire-shape).
The four different encoded results, the meaning of their fields and statuses,
and the refusal ordering have a single reference in
[Model](Model.md#encoded-результати-й-порядок-перевірок).

The transport checks `dispatch` first, and only on `Ok` the `endpointStatus`,
if the result in question has one. A Field read has only dispatch and written;
a Field write and a Command have no written. For a read or a Service, pass on
only the reported payload prefix; the status header belongs to your envelope,
not to the canonical T. Do not send the memory representation of a C++ result
struct.

`Ok + WriteResult::InvalidValue` means an application refusal after decode, so
it should not be shown to the client as a malformed packet. A bad bool or a
length mismatch is rejected before the callback; a borrowed-response overlap
may be detected later, after the getter or Service invocation. A successful
void Service and a Service refusal can both have written=0: the count does not
replace the status check. `CommandResult::Accepted` creates no library queue:
the queue and the establishing of completion belong to the application's
callback or owner.

<a id="workspace-локальний-бюджет-та-borrowed-response"></a>

## Workspace, the local budget and a borrowed response

The default local budget, the shared Service Request/Result storage and the
overlap rules are described in
[Codec and Workspace](CodecAndWorkspace.md#local-object-budget). For a
transport, scratch is not an RX/TX buffer; its lifetime does not set the
lifetime of the packet sent. The Model gives a fresh-operation bound:

```cpp
inline std::array<std::byte, model.maxScratch()> storage;
inline telemetry::Workspace workspace{storage};
```

This is a sufficient bound, alignment included, for one encoded operation.
Nested or concurrent operations need memory for all live leases, or separate
Workspaces. Leases are released in reverse order. The buffer and the Workspace
are borrowed; the application serializes access to them and to the owner
state. The wire buffers have to be disjoint from the Workspace when the
operation uses scratch. A fully local endpoint does not use the Workspace. The
configuration macros have to be the same in all translation units.

A getter `const T&` and a Service `const Response&` or
`BorrowedServiceResult<Response>` encode an existing const object. They do not
copy this response into the Workspace. A borrowed Service spends the payload
budget on the request; the status and the view are not response storage. For a
fallible borrowed Service use `success(existingObject)` or `failure(status)`.
For a large owning response use `ServiceResult<T>::successFrom(factory)`;
`success(value)` is meant for responses of up to 256 native bytes.

In [Encoded.cpp](../../examples/user_guide/Encoded.cpp) the `Report` has 64
wire bytes. The owning `CopyReport` needs a Workspace; the borrowed
`ViewReport` works with an empty Workspace for a small Query. Both have the
same canonical response layout. The `report` variable in Device lives the
whole time the callback or encoder reads it; returning a reference to a local
temporary would not meet this contract.

A borrowed output has to be disjoint from the full native object, padding
included. The address becomes known after the getter or callback, so such an
overlap may be rejected only after its side effects. The transport envelope
must not be written over this object either. A borrowed view captures no
snapshot and gives no cross-field coherence. More in
[BorrowedNativeValues.md](../BorrowedNativeValues.md).

This is also a precondition for the **whole** Values READ or Exchange output,
the token, status and packet headers included. Checking the borrowed payload
prefix in the getter thunk does not protect the caller from writing its own
envelope over a live object. An Exchange header must not be placed over a
borrowed response, even when the payload span itself is disjoint. Keep a
separate TX buffer until the send/DMA completes.

<a id="descriptorfile-та-valuesfile-у-тій-самій-таблиці"></a>

## DescriptorFile and ValuesFile in the same table

Add the providers to an ordinary `filesystem(...)` next to your own files. The
paths are set by the application:

```cpp
namespace rs = resource::telemetry::v3;
inline constexpr ::telemetry::descriptor::Descriptor descriptor{model};
inline constexpr auto descriptorBytes = ::telemetry::descriptor::packDescriptor<descriptor>();
inline constexpr rs::DescriptorFile descriptorFile{descriptorBytes};
inline constexpr rs::ValuesFile valuesFile{descriptor, workspace};
inline constinit const auto telemetryFiles = resource::filesystem(
    resource::file("/telemetry/descriptor.bin", descriptorFile),
    resource::file("/telemetry/values.bin", valuesFile));
```

`v3` names wire 3.0 of the current Model. The Descriptor holds the types,
catalogs, Fields/Commands/Services and the cached fingerprint. The metadata
and names stay unchanged; owners and slot targets are not part of the
fingerprint. For a constexpr Model, packed bytes are a way to keep a ready
descriptor in Flash; a streaming Descriptor is also supported for startup
metadata.

Values holds a 24-byte header with the fingerprint and then, for every Field,
`u8 status + wireSize<T> bytes`. A token has to fit **whole**. A status of
Unavailable has a zero payload, which is not decoded as a value. This is a
coherent returned value of a single getter, but not a shared snapshot of the
whole Model. The provider does not call a getter for a token that will not
fit. A valid Values cursor is a position in the header, the start of a token
or EOF; the interior of a payload gives `InvalidCursor`.

Check `valuesFile.maxTokenSize()` against the output capacity and the
protocol's 65535-byte payload limit. A larger token is not fragmented by this
provider; repeating the same too-small READ makes no progress. For Values only
read scratch is used; `requiredWorkspace()` may be zero even if a large Field
setter needs decoded storage. The underlying tables, the metadata and the
Workspace have to live through all the reads. The format and lifetime details
are in the [v3 provider README](../../lib/integration/telemetry/v3/README.md).

<a id="rpcmailbox-через-resource-writeread"></a>

## RpcMailbox through Resource WRITE/READ

The ready [RpcClient](../RpcClientV1.md) automates the request header,
exact-byte retry, status polling and typed decode, with no TCP/UART
dependency. The application delivers the complete matching replies together
with a local generation/request ticket. For N server channels, an
[RpcSessionPool](../RpcSessionsV1.md) selects a separate mailbox/filesystem
and opens the callback gate after the matching final WRITE ACK is confirmed.
On a single multiplexed transport, pairing and serialization remain an
application contract; there are no new fields in the Resource/RPC wire.

The optional [RpcMailbox](../RpcMailboxV1.md) uses the same packet processor
and file array. Its source is chosen by the separate CMake component
`rpc_server`; the Descriptor/Values `resource_adapter` does not compile the
mailbox. The `rpc_server` component adds the Telemetry and Resource
dependencies. The complete [host example](../../examples/rpc_mailbox/README.md)
publishes `/telemetry/rpc.bin`, assembles an RPC request in caller-owned
bytes, passes it through `client::makeWrite()`, then starts a READ from zero
and checks it through `client::parseRead()`. The internal RPC state and
statuses are a layer separate from the outer Resource status. The client
matches the transaction ID, operation and endpoint, checks Ready, then the
dispatch and endpoint status, and only then decodes the payload with the
canonical codec.

The mailbox has no peer identity or wire session ID. The ingress writes its
own `connectionGeneration` together with the peer into the metadata of
**every** queued packet; the owner drops a mismatching peer/generation before
the Resource processor. A new connection gets a new generation, and the
descriptor fingerprint is agreed before admission. The generation stays off
the wire. A single queue clear does not protect against an old frame that the
ingress enqueues with a delay.

The owner periodically passes `process(nowMs)` the application clock. For the
last WRITE it first forms the ACK and hands it to the transport, and only the
next step lets `process()` run the Pending request. The ACK does not wait for
the callback or for a delivery confirmation. `complete=true` means a seal, and
a disconnect or reset may cancel the Pending request without a dispatch. A
running callback is not interrupted; `resetSession()` while Running is a no-op,
so the owner repeats the reset after the return.

The stored bytes allow an identical retry to be confirmed without a new
callback within one admitted session. After a disconnect or reset the
deduplication history is lost. If the result was not received, the outcome may
be unknown; repeating a non-idempotent operation in a new session may repeat
its effect. The application resolves this uncertainty. The mailbox adds no
mutex, no heap, no task and no parallel processing to the synchronous Model
adapter.

<a id="коли-потрібен-приклад-bindexchange"></a>

## When the Bind/Exchange example is needed

[examples/structured_protocol](../../examples/structured_protocol/README.md) is
a ready, separate example of control packet handlers. It is included
explicitly and is not a requirement of native, encoded or local resource
operations.

The transport keeps a `Binding` per admitted connection and a separate
Workspace. Bind compares the wire version and the descriptor fingerprint once
for the current immutable Model. It borrows a **named live `ModelView`**:

```cpp
#include <structured_protocol/Bind.hpp>
#include <structured_protocol/Exchange.hpp>

inline constexpr auto modelView = model.view();
example::structured_protocol::Binding peer;
auto bind = example::structured_protocol::Bind::process(
    peer, modelView, descriptor.fingerprint(), completeBindPacket, bindOutput);
auto call = example::structured_protocol::Exchange::process(
    peer, completeExchangePacket, exchangeOutput, workspace);
```

Bind has `TSBN/TSBA`, Exchange has `TSRQ/TSRP`. Exchange carries a correlation
requestId, the operation and the packed endpoint ID; the fingerprint is not
added to every call. Check the status and send only the `written` bytes.
`peer.reset()` on a disconnect or model replacement discards the agreement;
clearing old queued frames, admission, serialization and the generation rules
belong to the transport. Do not pass a `model.view()` temporary to Bind.

For this part add `examples` to the include path and explicitly compile
`examples/structured_protocol/Bind.cpp` and `Exchange.cpp`. The ordinary
telemetry/resource components do not pull these handlers in.

Exchange supports FieldWrite, Command and Service; Field reading can be done
by direct encoded access or Values. Correlation is not deduplication: a
repeated packet runs the callback again. The example creates no hidden retry
queue, no persistent owner and no transactions.

<a id="збірка-та-що-перевіряють-приклади"></a>

## Building and what the examples check

The general resource core needs only `-std=c++20 -Ilib`. For resource packets
add `lib/resource/protocol/Protocol.cpp`. The encoded example also needs the
include directories `lib/boost_pfr/include` and `lib/magic_enum`, and
`lib/telemetry/model/Adapter.cpp` for the four ModelView calls. The explicit
ABI guard adds `lib/telemetry/abi/StructuredAbi.cpp`; the `core` component and
the maintained examples include both sources. Direct catalog-index encoded
operations do not need the compiled adapter. Values adds its own
`lib/integration/telemetry/v3/detail/Values.cpp`. For a project without CMake,
CMake generates the list of sources: [Manual integration](../ManualIntegration.md);
see also the [resource README](../../lib/resource/README.md) and the
[telemetry README](../../lib/telemetry/README.md).

Both [user guide examples](../../examples/user_guide/README.md) are
self-contained host programs. Resources checks the table/provider binding,
partial writes, the four resource operations, malformed input and insufficient
reply capacity. Encoded performs routing by ID, a business refusal separately
from a bad bool, a repeated Command, the Workspace preflight and an
owning/borrowed Service. This is the running of the examples on a host, not a
UART/TCP or MCU measurement.
