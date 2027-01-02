<a id="від-байтів-uarttcp-до-значення-або-файла"></a>

# From UART/TCP bytes to a value or a file

Authors: Ruslan Kovtun (shpegun60), codexAi. MIT.

This guide walks the whole path: the client prepares a request, the transport
assembles it from chunks of bytes, the application calls the right handler and
passes the reply back. The endpoint declarations are described in the
[Native API](NativeApi.md), the metadata composition and the encoded
contracts in [Model](Model.md#encoded-api-catalog-index-або-modelview).
[TransportAndResources.md](TransportAndResources.md) explains the transport
and file integration; the [API Overview](APIOverview.md) helps you choose an
entry point.

You can start with one of two routes:

| What the client sends | Where the application passes the complete request |
| --- | --- |
| An operation on a Field, Command or Service, a packed ID and a canonical payload | `telemetry::readFieldEncoded`, `writeFieldEncoded`, `executeCommandEncoded`, `callServiceEncoded` |
| LIST, STAT, READ, WRITE or SAVE for a file | `resource::protocol::process` |

The first route is enough to read a setting, change it or call a method. The
second adds named files: ready bytes, your own storage, the Model descriptor or
the current Field values. Both handlers are synchronous; receiving, sending,
the connection state and the UART/TCP chunks are organized by the application.
The examples below chose the compiled ModelView functions. The same transport
can call the family catalog `index()` without a Model; the real methods and
dependencies are collected in
[Model: Encoded API](Model.md#encoded-api-catalog-index-або-modelview). A
canonical payload is not a UART/TCP frame: the application has to separate the
complete message before any of these synchronous calls.

<a id="1-спочатку-визначте-межі-повідомлення"></a>

## 1. First define the message boundaries

One UART callback or one TCP `recv()` returns a **chunk**, that is, a portion
of bytes. A chunk may hold half of a request, the end of one and the start of
another, or several complete requests. Its size is not the length of a packet.

```text
bytes from UART/TCP
    -> the application's complete-frame assembler
    -> one complete packet
    -> encoded Model handler or resource::protocol::process
    -> reply bytes
    -> reply frame
    -> UART/TCP transmission until it completes
```

A working application example with fixed buffers and a separate Api facade is
[examples/device_integration](../../examples/device_integration/README.md).
Its framing is defined in the example itself. It is application code that can
be adapted to your own callback; the library creates no ready UART/TCP driver.

For this runnable example the frame has this exact form:

```text
u16 LE bodyBytes | body[bodyBytes]
```

`bodyBytes` does not include the two-byte prefix and has to be in the range
1..128. The first byte of the body selects the route:

| Route | Request body after the route byte | Reply body after the route byte |
| --- | --- | --- |
| Direct=1 | `u8 operation, u32 LE packedId, canonical payload` | `u8 dispatch, u8 endpointStatus, response payload` |
| Resource=2 | One generic LIST/STAT/READ/WRITE/SAVE packet | One generic resource reply packet |

An unknown route or an incomplete direct header in an **already complete**
body gets the application error `[route=0, InvalidPacket=1]`: the frame
`02 00 00 01`. This is the example's own error envelope, not a telemetry
dispatch or a resource status.

The reply also has a `u16 LE bodyBytes` prefix. The route and this prefix are
the **application contract of the example**, while the canonical payload and
the resource packet have their own library contracts. For example, a framed
LIST with cursor 0:

```text
0A 00 | 02 | 01 00 00 00 00 00 00 00 00
length   route   LIST + u64 cursor
```

To read Period with `FieldId::Period=0` the frame in the same project is:

```text
06 00 | 01 | 01 | 00 00 00 00
length   route   Read   packed ID
```

When the current Period is 10, its complete framed reply is:

```text
07 00 | 01 | 00 | 00 | 0A 00 00 00
length   route   dispatch   endpointStatus   u32 Period
```

The zero endpointStatus for a Field read is a rule of the application envelope
here; an encoded Field read returns only dispatch and written.

The receiver keeps the incomplete frame in a `std::array`, accepts chunks
through `app::api::StreamReceiver::feed` and calls the sink only for a
complete framed reply. The sink consumes or copies this reply synchronously:
its borrowed span cannot be kept for a future UART DMA, because the receiver
reuses the buffer after the callback. For an asynchronous transmission the
sink copies the bytes into its own TX slot, which lives until the send ends.

`app::api::onCompletePacket` accepts an already complete body **without** the
length prefix. `StreamReceiver::feed` accepts raw chunks **with** the prefix.
Do not strip the prefix twice and do not pass an unfinished chunk straight to
the facade. Check `ReceiveStatus`, and the sink must not call `feed()`
recursively on the same receiver.

The assembler has to do these steps:

1. Keep an incomplete prefix between receive calls.
2. Read the announced length and check it before copying the body.
3. Accumulate exactly that many bytes in a buffer of fixed capacity.
4. Pass one complete body to the handler. No unused tail of the buffer may be
   left in the prefix or body.
5. Start the next prefix and continue with the remainder of the same chunk.

For example, only the prefix and the first three bytes of the body arrived:
the handler is not called yet. The next chunk completes the body: the handler
is called once. If after it the same chunk already holds a second frame, the
assembler handles it separately. The stored receive state belongs to a
specific connection.

An announced length greater than the capacity is a framing error. The
application drops the unfinished frame and restores a known stream boundary:
for TCP this may be a new connection; for UART it needs a boundary-recovery
rule that the application defines. Simply accepting the next byte as a new
prefix is not enough: it may be part of the discarded body. The timeout of an
incomplete frame is also handled by the transport.

In `StreamReceiver` a length of zero or above 128 puts the receiver into the
failed state. Later chunks are rejected until `reset()` on a new known stream
boundary. `reset()` after a disconnect also removes the old incomplete frame;
the receiver does not search at random for the next possible prefix.

An error in the **content of an already complete packet** is handled
separately. For example, an unknown resource operation or `final=2` gives
`InvalidData`; the boundary of the next frame stays known, so a new connection
is not needed for this error.

<a id="2-маршрут-без-файлів-читання-та-зміна-field"></a>

## 2. The route without files: reading and changing a Field

Open [Encoded.cpp](../../examples/user_guide/Encoded.cpp). It has a Device, a
Model, a Workspace, byte-by-byte encoding of the ID and a complete
`onCompletePacket`. Below, the bytes are shown for its separate Model with
Config, Increment and Report. The example's own header looks like this:

```text
u8 operation | u32 LE packedId | canonical payload
Read=1         Write=2           Command=3        Service=4
```

This header belongs to the **example**. Telemetry defines the canonical
payload and the encoded API, while the header, the status envelope and the
framing are chosen by the application. Do not mix these codes with the
resource LIST/STAT/READ/WRITE/SAVE.

| Direct code | Operation | What it does | Request payload | Successful reply |
| --- | --- | --- | --- | --- |
| 1 | Read | Calls the getter of the selected Field | Empty | The canonical Field value |
| 2 | Write | Passes a new value to the setter of the selected Field | A canonical value of the same type as the Field | `WriteResult`, no value payload |
| 3 | Command | Calls an application action, for example Reset or Configure | Empty or one canonical Request according to the signature | `CommandResult`, no response payload |
| 4 | Service | Calls a method with a result, for example ReadReport | Empty or one canonical Request according to the signature | `ServiceStatus` and a canonical Response; for a void response the payload is empty |

Read/Write/Command/Service are **operations of the example's protocol**.
Reset, Configure and the other names are **commands of your Device**, declared
through `command(...)`. The library has no general wire code for Reset: its
packed ID is set by the position in your Command catalogs. The operation
selects the family, the ID selects a specific endpoint inside it.

In the example the Field `Config` has the type:

```cpp
struct Config {
    std::uint32_t limit;
    bool enabled;
};
```

Its payload has five bytes: a u32 LE and one bool byte. The C++ padding does
not get into the payload. The packed ID is zero: group 0, entry 0 in the
Fields family. In a Model built from a tree of groups it is given by a path,
`telemetry::idOf<model, "device/Config">()`, or by a handle (`config.id`).
Command 0 and Service 0 have separate address spaces, so the operation is
needed to select the table.

To read Config the client prepares the complete body `01 00 00 00 00`. The
handler checks the header, rejects an extra payload for Read and calls:

```cpp
namespace ts = telemetry;

// view, workspace and the buffers belong to the application and are already alive.
const auto result = ts::readFieldEncoded(view, id, output, workspace);
if (result.dispatch == ts::DispatchStatus::Ok) {
    const auto payload = output.first(result.written);
    // Encode the status envelope and pass exactly this payload.
    (void)payload;
}
```

Config `{400, true}` returns the canonical bytes `90 01 00 00 01`. The client
decodes them with the [standalone `telemetry::decode`](CodecAndWorkspace.md#public-codec-api-і-statuses):
into an existing `Config`, a scoped Workspace result or an explicit
caller-owned Lease. It checks the dispatch status and the exact length before
decoding.

To set `{900, false}`, the client encodes the payload `84 03 00 00 00` and
sends the body `02 00 00 00 00 84 03 00 00 00`. The handler passes only the
payload:

```cpp
const auto result = ts::writeFieldEncoded(view, id, input, workspace);
if (result.dispatch == ts::DispatchStatus::Ok) {
    const auto setterResult = result.endpointStatus;
    // Applied, InvalidValue, Busy, ReadOnly and so on are the endpoint's result.
    (void)setterResult;
}
```

In `Encoded.cpp` the setter allows `limit` from 1 to 10000. So `{0, false}`
passes the wire decode, calls the setter and returns
`dispatch=Ok, endpointStatus=InvalidValue`. Replacing the bool byte with `02`
gives `dispatch=InvalidPayload` during decode and the setter is not called.
The range policy is implemented by the setter; the descriptor does not hold
this range.

<a id="3-command-та-service-через-той-самий-transport"></a>

## 3. Command and Service through the same transport

After operation, ID and payload are separated, the handler calls the matching
API:

```cpp
const auto command = ts::executeCommandEncoded(view, id, input, workspace);
const auto service = ts::callServiceEncoded(view, id, input, output, workspace);
```

These are two separate examples of a call, for different operations. One
packet calls only its own handler.

In `Encoded.cpp` the Command `Increment` with ID 0 takes `{uint32_t amount;}`.
The body `03 00 00 00 00 07 00 00 00` increases the counter by 7. Sending the
same body again increases it by another 7. The Command `Reset` has ID 1 and an
empty request: after its five-byte header there is no payload.

The Service `CopyReport` with ID 0 takes `Query{true}` as the byte `01` and
returns the 64 canonical bytes of the Report. `ViewReport` with ID 1 returns
the same format, encoding a live borrowed object. The client gets the status
separately from the response payload. With `ServiceStatus::Busy` or another
service refusal, `written=0`: show the refusal, do not decode old output
contents.

| Handler result | What to check before treating the operation as successful |
| --- | --- |
| Field read | `dispatch==Ok`, then use exactly `written` bytes |
| Field write | `dispatch==Ok`, then `endpointStatus==WriteResult::Applied` |
| Command | `dispatch==Ok`, then the matching `CommandResult`; `Accepted` means the owner took it into its queue |
| Service | `dispatch==Ok`, then `endpointStatus==ServiceStatus::Ok`, then the payload `[0, written)` |

`NotFound`, `InvalidPayload`, `BufferTooSmall`, `WorkspaceTooSmall`,
`InternalError` and the dispatch `Unavailable` describe the routing, codec and
storage of the call. The endpoint status has meaning only with dispatch `Ok`.
For example, an absent target gives the dispatch `Unavailable`; a callback
that itself refused may return the endpoint `Unavailable` after a successful
dispatch.

<a id="що-означають-числові-статуси-direct"></a>

### What the numeric Direct statuses mean

In the framed Direct reply of section 1, `route=1` comes first, then
`dispatch`, then `endpointStatus`, and after them the payload. The dispatch
codes given match `telemetry::DispatchStatus` in the current example; the
encoded C++ API itself does not create a response header.

| Dispatch code | Name | Meaning for the client |
| --- | --- | --- |
| 0 | Ok | Routing and encoded handling passed; now check endpointStatus |
| 4 | NotFound | The packed ID does not select an existing endpoint in this family |
| 5 | InvalidPayload | A wrong payload length or representation; a violation of the buffer contract is also possible |
| 6 | BufferTooSmall | The output is too small for a possible successful response |
| 7 | WorkspaceTooSmall | The caller-owned scratch is too small for this endpoint |
| 8 | InternalError | An incorrect result or an internal contract was detected; do not use the payload |
| 9 | Unavailable | The selected endpoint has no current target, for example an empty slot |

Direct does not use dispatch codes 1..3. An unknown route or an incomplete
Direct header gives the separate application error envelope of section 1; an
unknown Direct operation gives the dispatch `InvalidPayload`.

With `dispatch=Ok` the meaning of endpointStatus depends on the operation. The
number 1, for example, means different things for Write, Command and Service.
For Read this byte equals zero and does not denote a separate endpoint status.

| Write endpointStatus | Name | Meaning |
| --- | --- | --- |
| 0 | Applied | The setter confirmed that the value was applied |
| 1 | NotFound | The callback reported that the application object to write was not found |
| 2 | ReadOnly | A write is unavailable; in particular, the Field has no setter |
| 3 | InvalidValue | The value was decoded, but the setter rejected it under application rules |
| 4 | Busy | The application cannot perform the write right now |
| 5 | Unavailable | The callback reported that the application resource is unavailable |

| Command endpointStatus | Name | Meaning |
| --- | --- | --- |
| 0 | Executed | The callback confirmed that the command was performed |
| 1 | Accepted | The owner took the command into its queue; completion is not yet confirmed |
| 2 | NotFound | The callback did not find the application object it needed |
| 3 | Unavailable | The callback reported that the action is unavailable |
| 4 | ArgumentCountMismatch | A retained refusal code of the callback; it does not mean an arbitrary argument list is supported |
| 5 | InvalidValue | The callback rejected the content of the Request under application rules |
| 6 | Busy | The application cannot perform or accept the command right now |
| 7 | Failed | The callback reported an execution error |

| Service endpointStatus | Name | Meaning |
| --- | --- | --- |
| 0 | Ok | The Service succeeded; decode the response according to its type |
| 1 | InvalidArgument | The Service rejected the application content of the Request |
| 2 | Unavailable | The callback reported that the result or resource is unavailable |
| 3 | Busy | The application cannot serve the request right now |
| 4 | Failed | The callback reported an execution error |

These endpoint codes are also used by Exchange. Their values are checked
against the [endpoint enums](../../lib/telemetry/result/EndpointStatus.hpp),
[ServiceStatus](../../lib/telemetry/result/ServiceResult.hpp) and the explicit
[Exchange wire mapping](../../examples/structured_protocol/detail/ExchangeWire.hpp).
The callback itself defines the application consequences of its refusal; a
status creates no automatic rollback, persistence or repeated call.

The output capacity is checked for the **whole possible successful response**
before the callback. 63 bytes are not enough for a 64-byte Report, even if the
Device is Busy right now. An extra byte in the input is not allowed either: a
canonical request has an exact length. A no-request Command/Service gets an
empty input.

<a id="4-buffers-і-workspace-тримає-застосунок"></a>

## 4. The application keeps the buffers and the Workspace

For one serialized call, a sufficient scratch bound can be taken from the
Model:

```cpp
inline std::array<std::byte, model.maxScratch()> scratch{};
inline telemetry::Workspace workspace{scratch};
```

This is room for decoded C++ objects and large owning results. It is separate
from the receive buffer, the packet output and the buffer that UART DMA or a
socket send reads. `model.maxScratch()` does not set the packet capacity;
determine the request/response sizes separately from your own header and
`telemetry::wireSize<T>`. This bound is sufficient for one operation with no
outer live leases, not for an arbitrary number of nested calls. For the
catalog-index path without a Model use the entry `readScratchBytes` /
`writeScratchBytes` / `scratchBytes`; scratch has to be counted separately
from the input/output capacity. A fully local operation can get a Workspace
with an empty backing span. The internal thunks do not repeat the public
length/capacity preflight; do not bypass the public checked methods through raw
callbacks.

The usual scheme for one connection:

```text
RX array       assembles a complete frame
TX array       holds the encoded reply until its transmission completes
scratch array  lent as a Workspace only for the time of the encoded handler
```

When the handler has finished, its operation spans are no longer used by the
library. But the transport send may still be reading the TX array. Keep this
array alive and do not overwrite it until all the bytes have been sent. A TCP
`send()` may also accept only a prefix: the transport repeats the transmission
of the unsent suffix. If the next request is already ready, you need a free TX
slot, a bounded queue or a delay in handling it.

A UART receive callback often lends a DMA buffer that will soon be filled
again. The assembler copies the bytes it needs into its own RX array or
finishes handling them before such reuse. It does not keep the callback's span
for later work. The library's results are also not wire structs: the status
header is encoded explicitly, otherwise the C++ layout and padding would
accidentally become part of the application protocol.

One Workspace cannot be used by two handlers at the same time. Serialize
access, or give independent active handlers separate arrays and Workspaces.
Your own Device also needs the corresponding synchronization. A borrowed
response lives and stays stable while the encoder reads it. Do not place the
request, output or scratch over this object. In particular the **whole**
Values READ or Exchange reply output, headers and status included, has to be
disjoint from the live object: the internal payload overlap check does not
check your external envelope. The Model objects, catalogs, bindings and paths
also have to stay alive behind their borrowed references; a copy of a view
does not extend their life.

<a id="5-маршрут-із-файлами-задайте-path-і-provider"></a>

## 5. The route with files: set the path and the provider

The complete example of the resource API alone is
[Resources.cpp](../../examples/user_guide/Resources.cpp). It has a read-only
version, a custom read/write settings and JSON bytes:

```cpp
#include <resource/Resource.hpp>

inline constexpr std::array versionBytes{
    std::byte{1}, std::byte{0}, std::byte{0}, std::byte{0}};
inline constexpr resource::BytesFile versionFile{versionBytes};

inline constinit const auto files = resource::filesystem(
    resource::file("/device/version.bin", versionFile));
```

This is already a table with one file, index 0. Add the next
`resource::file("/settings.bin", settingsProvider)` to this same
`filesystem(...)` and it will get index 1. There is no `init()`, no catalog
registration and no lookup through a string path here. `/device/version.bin`
is a flat name; the storage and the bytes are defined by the provider. The
`.json` extension is likewise only a name: the provider prepares the JSON
itself, and an HTTP adapter sets the Content-Type if needed.

The table owns the descriptors; the provider, the path text and the byte
storage remain in the application. A string literal is a simple stable path.
The provider and its data must not disappear or move during access.
`BytesFile` borrows the array, has `size()` and `read()`, so the registered
file is read-only. To change the storage you need your own provider with
`write()`.

For a local view you can walk the table without reading the files themselves:

```cpp
for (const auto file : files) {
    // index/path/capabilities read the descriptor, with no provider callbacks.
    const auto index = file.index();
    const auto path = file.path();
    const bool canWrite = file.writable();
    (void)index;
    (void)path;
    (void)canWrite;
}

const auto selected = files.view()[0];
const auto info = selected.stat(); // Only here is provider.size() called.
```

`files.size()` is the number of files. `info.size` is the byte size of a
specific file. `files.view()` and FileView borrow the table. Iteration calls no
`size/read/write`; in particular it does not touch the SD card, the storage or
a telemetry getter. `writable()` checks that a callback exists, and the current
readiness to write is decided by the callback itself. An invalid index gives an
invalid FileView and `InvalidFile` for the operations.

<a id="6-обробіть-один-повний-resource-packet"></a>

## 6. Handle one complete resource packet

After the framing layer, pass the handler only the generic request body:

```cpp
#include <resource/protocol/Protocol.hpp>

const auto reply = resource::protocol::process(
    files.view(), completeRequest, responseBuffer);
const resource::Input encodedReply{responseBuffer.data(), reply.written};
// Add the application frame and pass encodedReply.
(void)encodedReply;
```

`process` has already encoded the response packet into the buffer.
`Reply{status, written}` is a local result for the transport; its C++ bytes
are not transmitted. With `written=0` there is no response packet to send. In
particular, `BufferTooSmall, 0` means that the envelope did not fit; the
provider was not called.

This is the exact **generic resource wire contract** from the
[protocol README](../../lib/resource/protocol/README.md). The outer
application frame shown above is not part of any row:

| Resource code | Operation | What it means |
| --- | --- | --- |
| 1 | LIST | Return a page of paths, starting from the file index in the cursor; the bytes of the files themselves are not read |
| 2 | STAT | Get the current byte size and the Readable/Writable/Savable capabilities of the selected file |
| 3 | READ | Ask the provider to give out the next portion of bytes from its cursor |
| 4 | WRITE | Pass the provider a portion of bytes; it confirms the number consumed and the next cursor |
| 5 | SAVE | Ask the provider to persist what the file holds now, at once or in steps from its cursor |

| Op | Request body | Response body |
| --- | --- | --- |
| LIST=1 | `u8 op, u64 cursor` | `u8 status, u64 next, u8 eof, u16 dataSize, data[]` |
| STAT=2 | `u8 op, u32 index` | `u8 status, u32 size, u8 flags` |
| READ=3 | `u8 op, u32 index, u64 cursor` | `u8 status, u64 next, u8 eof, u16 dataSize, data[]` |
| WRITE=4 | `u8 op, u32 index, u64 cursor, u8 final, u16 dataSize, data[]` | `u8 status, u64 next, u32 consumed, u8 complete` |
| SAVE=5 | `u8 op, u32 index, u64 cursor` | `u8 status, u64 next, u8 complete` |

Numbers are little-endian; bool bytes have to be 0/1. Paths and data have no
terminating NUL, and a packet cannot have an extra tail. A LIST request takes 9
bytes, STAT 5, READ 13, WRITE `16 + dataSize`, SAVE 13. The LIST/READ response
header takes 12 bytes, STAT 6, WRITE 14, SAVE 10.

| Field | Meaning |
| --- | --- |
| index | The u32 position of the file in `filesystem(...)`; not a telemetry packed ID |
| cursor | The starting position of LIST, or the opaque u64 state of a specific provider for READ/WRITE |
| next | The cursor the client passes in the next request of the same operation |
| dataSize | The number of bytes in this packet, without the header; not the total size of the file |
| eof | READ/LIST is finished if the byte equals 1 |
| final | This WRITE input contains the end of the submitted stream; this is not yet a confirmation of completion |
| consumed | How many bytes from the start of the WRITE input the provider accepted |
| complete | The provider confirmed the completion of the WRITE transfer or of SAVE |
| size | The current byte size of the file, obtained through STAT |
| flags | A bitmask of capabilities: Readable=1, Writable=2, Savable=4; a read/write file has 3 |

| Resource status | Name | Meaning |
| --- | --- | --- |
| 0 | Ok | The operation succeeded; the transfer may need the next portion |
| 1 | InvalidFile | The file index is outside the table |
| 2 | NotReadable | The file has no read callback |
| 3 | NotWritable | The file has no write callback |
| 4 | InvalidCursor | The cursor is not a valid position for this operation/provider |
| 5 | CursorExpired | The provider can no longer continue this state, for example the old record is no longer available |
| 6 | BufferTooSmall | The available capacity is insufficient; check the envelope needed and the whole token/path |
| 7 | InvalidData | An invalid packet or data rejected by the provider; also a LIST path beyond the wire limit |
| 8 | InternalError | The provider reported an internal error or the protocol detected a contradictory result |
| 9 | NoRoom | The device has no room for what is written or saved |
| 10 | Busy | Not now: the same request may be good a moment later |
| above | | A device made later than this program refused the request |

The STAT flags describe the presence of callbacks, not a guarantee that the
storage is ready. A custom read/write settings has flags 3; `BytesFile` has
flags 1. The codes are checked against the
[resource Types.hpp](../../lib/resource/Types.hpp).

A malformed packet, an unknown op or a final byte of 2 may get just one status
byte, `InvalidData`. The client first checks the response length and the
status, then parses the envelope of the expected operation. A provider refusal
for a correctly formed request has the usual envelope of this operation.

<a id="7-як-клієнт-знаходить-файл-і-читає-його-порціями"></a>

## 7. How a client finds a file and reads it in portions

The client wants `/device/version.bin`. It does not send this string in READ:

1. It sends LIST with `cursor=0`: nine bytes `01 00 00 00 00 00 00 00 00`.
2. On `status=Ok` it parses `data[]` as a repetition of
   `[u16 pathLength][path bytes]`. The first entry has an index equal to the
   **cursor of this LIST request**; each next one increases the index by one.
3. It stores the index of the path it needs. If `eof=0`, it continues LIST
   with the returned `next` until it finds the file or gets EOF. The list can
   be read in pages.
4. It sends STAT with the index found. It checks `Ok`, `Readable` and the size.
5. It sends READ with this index and the provider `cursor=0`.
6. On `Ok` it appends only `dataSize` bytes to the file received. The next READ
   uses the **returned `next`**, and completion is determined by `eof=1`.

The LIST cursor is a file index. The READ/WRITE cursor is a u64 state that the
provider interprets. These are different values, although both travel as a
u64. A universal client does not do `cursor += dataSize` and does not compare
it with the STAT size: for a provider of your own it may be a state token. The
progress check for an unfinished successful READ: there is data, or the cursor
changed. Without progress the operation has to be ended with an error, not
repeated endlessly.

For a `BytesFile` the cursor is a byte offset. The four version bytes given
above, with a two-byte output, are read like this:

| Request cursor | Data | Returned next | EOF |
| --- | --- | --- | --- |
| 0 | `01 00` | 2 | false |
| 2 | `00 00` | 4 | true |
| 4 | empty | 4 | true |

Cursor 5 gives `InvalidCursor`. An empty output before EOF gives
`BufferTooSmall`. For such a two-byte portion the generic READ needs a response
buffer of at least `12 + 2` bytes. A READ request does not contain the desired
number of bytes; the server sets it through the available response capacity.

LIST returns only whole paths. The response has to hold the header and at
least one needed entry `[u16 length][path]`. `BufferTooSmall` with an unchanged
cursor means that a larger response capacity is needed on the server. The
protocol payload is limited by u16: up to 65535 bytes, and one LIST path up to
65533 bytes. The detailed rule for a longer local path is in the protocol
README.

Changing the order of `file(...)` changes the indexes. After a firmware or
table change the client repeats LIST. A filename index cannot be used as a
telemetry packed ID: a file WRITE selects a provider, an encoded Field write
selects a setter.

<a id="8-custom-settings-provider-та-частковий-write"></a>

## 8. A custom settings provider and a partial WRITE

For storage of your own, an ordinary class with the exact signatures is
enough:

```cpp
class SettingsFile {
public:
    resource::FileSize size() const noexcept;
    resource::ReadResult read(resource::Cursor cursor,
                              resource::Output output) const noexcept;
    resource::WriteResult write(resource::Cursor cursor,
                                resource::Input input, bool final) noexcept;
};
```

`size()` is mandatory; at least `read()` or `write()` has to exist. The
provider itself defines RAM/Flash/SD, the format, the data checks,
synchronization and saving across a reset. `ReadResult` has status, next,
written, eof; `WriteResult` has status, next, consumed, complete. Both are
built as `{status, cursor, count, finished}`; their internal C++ layout is not
a packet.

In [Resources.cpp](../../examples/user_guide/Resources.cpp) the SettingsFile
has 8 RAM bytes and consumes at most two per write. The client has already
found `/settings.bin` through LIST and passes three bytes `0A 14 1E` as the
final input:

| Request | Response | The client's next action |
| --- | --- | --- |
| `cursor=0, data=0A 14 1E, final=1` | `Ok, next=2, consumed=2, complete=0` | Keep only the suffix `1E` |
| `cursor=2, data=1E, final=1` | `Ok, next=3, consumed=1, complete=1` | End the transfer |

`final=true` means that **this input contains the end of the submitted
stream**. If the provider accepted only a prefix, the unconsumed suffix also
contains the end, so the client submits it again with the same `final=true`, a
new `next` and a new `dataSize`. It does not repeat the bytes already consumed.
`complete=true` is a separate confirmation from the provider that the transfer
has ended; it does not follow automatically from final.

If the data is passed in several chunks, the intermediate inputs have
`final=false` and the last one `true`. An empty final input can end a transfer
if the provider supports it. For the SettingsFile of the example,
`write(3, {}, true)` returns `Ok, consumed=0, complete=true`; an empty nonfinal
input returns `BufferTooSmall`. The READ/WRITE spans are valid only during the
synchronous callback. The provider does not keep them for deferred work.

The client checks the status, `consumed <= submittedDataSize` and the progress
on every response. A provider may advance the cursor without consumed bytes,
but `Ok, complete=false, consumed=0, next=oldCursor` is not progress. The
generic protocol checks for contradictory results and returns `InternalError`.
On an error the provider returns the initial cursor, zero bytes and false
completion; its own side effects and their recovery are defined by the
provider. The core adds no transaction and no restoring of the previous
settings. If the read callback managed to write something to the output before
refusing, those bytes are not confirmed and the client discards them.

<a id="9-descriptor-та-values--також-read-only-файли"></a>

## 9. Descriptor and Values are also read-only files

The providers of the current Model can be added to the same table:

```cpp
#include <integration/telemetry/v3/DescriptorFile.hpp>
#include <integration/telemetry/v3/ValuesFile.hpp>

namespace rs = resource::telemetry::v3;

inline constexpr ::telemetry::descriptor::Descriptor descriptor{model};
inline constexpr auto descriptorBytes = ::telemetry::descriptor::packDescriptor<descriptor>();
inline constexpr rs::DescriptorFile descriptorFile{descriptorBytes};
inline constexpr rs::ValuesFile valuesFile{descriptor, workspace};

inline constinit const auto telemetryFiles = resource::filesystem(
    resource::file("/telemetry/descriptor.bin", descriptorFile),
    resource::file("/telemetry/values.bin", valuesFile));
```

The client finds both paths through LIST, reads the descriptor completely and
parses its structural types, catalogs, endpoint positions and names. After
that it reads Values. Its 24-byte `TVL3` header holds the descriptor
fingerprint; the client checks it **before** decoding the values against the
loaded schema. An example of an independent JS reader is
[structured_client](https://github.com/shpegun60/telemetry-ux/blob/a336b8c2984d5adf235b0791b545a37d3da3cc8b/examples/structured_client/README.md).

The Descriptor cursor is a byte offset and allows a record to be split between
READ chunks. Values reads whole tokens `u8 status + canonical Field payload`.
Set the READ payload capacity to at least `valuesFile.maxTokenSize()` for
guaranteed progress on every Field; the generic response needs another 12 bytes
of header. The Values `next` is passed back unchanged. An arbitrary offset
inside a Field payload gives `InvalidCursor`. A token above 65535 bytes will not
fit in a generic protocol READ; repeating the request will not fix this.

Values calls a getter only when its token fits. These are live values, and
chunks may read different Fields at different moments. A shared snapshot of the
whole Model or a freeze of the configuration has to be ensured by the
application. An Unavailable Field has its own token status and a zero payload;
the client does not decode these zeros as a real value. The full format and the
read-scratch bound are in the
[v3 provider README](../../lib/integration/telemetry/v3/README.md).

`DescriptorFile` and `ValuesFile` have no `write()`, so a WRITE to them gives
`NotWritable`. A Config change is made through an encoded Field write or
through a **custom** SettingsFile, if the application explicitly implemented
its conversion of bytes into the configuration. The path
`/telemetry/values.bin` does not create a setter by itself.

<a id="10-коли-додати-bindexchange-та-як-поводитися-після-timeout"></a>

## 10. When to add Bind/Exchange and how to behave after a timeout

If the client and the Device have to agree on the schema before control calls,
there is a separate
[structured_protocol example](../../examples/structured_protocol/README.md). In
it the transport keeps a `Binding` and a Workspace per connection. Bind agrees
the version and fingerprint once for the current session; Exchange then
carries the operation, the packed ID, the canonical payload and a requestId for
matching the reply.

The Bind request `TSBN` has version 3.0 and the descriptor fingerprint; the
response `TSBA` has a separate BindStatus:

| BindStatus code | Name | Meaning |
| --- | --- | --- |
| 0 | Ready | The version and the fingerprint match; the peer is bound to this Model |
| 1 | SchemaMismatch | The client has a different descriptor; Exchange is not allowed |
| 2 | UnsupportedVersion | The version is not the supported 3.0; Exchange is not allowed |
| 3 | InvalidRequest | A wrong magic, or the length of the Bind packet is not 16 bytes; Exchange is not allowed |

After Ready, Exchange uses these operation codes:

| Exchange code | Operation | Meaning |
| --- | --- | --- |
| 1 | FieldWrite | Write a Field by packed ID; return a WriteResult |
| 2 | Command | Call a Command by packed ID; return a CommandResult |
| 3 | Service | Call a Service by packed ID; return a ServiceStatus and a possible response |

**There is no FieldRead in this Exchange.** For it use the Direct Read of
section 2 or a separate ValuesFile. The code 1 here means FieldWrite, while in
Direct it is Read and in the resource protocol it is LIST. First determine the
chosen envelope; the operation digit alone does not select the protocol.

The Exchange dispatch codes 0 and 4..9 have the meanings of the Direct table
above. In addition, `1=InvalidRequest` means an incorrect packet header or
operation, `2=UnsupportedVersion` a different version, and `3=NotReady` that
the peer has no successful Bind. The endpointStatus is read only on dispatch
Ok. The exact offsets of the 24-byte `TSRQ/TSRP` header and the rules for
replies with no bytes are in the
[protocol README](../../examples/structured_protocol/README.md).

```cpp
// modelView has a stable name of its own and lives longer than the binding.
inline constexpr auto modelView = model.view();
example::structured_protocol::Binding binding;

const auto agreement = example::structured_protocol::Bind::process(
    binding, modelView, descriptor.fingerprint(), completeBind, bindOutput);
const auto reply = example::structured_protocol::Exchange::process(
    binding, completeExchange, exchangeOutput, workspace);
```

These calls show two consecutive operations: Exchange is allowed after a
successful Bind. The native and direct encoded APIs, the generic files and the
resource protocol create no sessions themselves and do not require Bind. On a
disconnect or a Model change the transport ends the active work, clears the old
frames and queues and calls `binding.reset()`. A temporary `model.view()` must
not be passed to Bind: the Binding borrows a named ModelView.

Bind/Exchange does not suppress repeated calls. A generic WRITE and an encoded
Command also call the provider/callback again. A timeout means that the client
did not receive a confirmation: the previous call may already have changed the
Device. For Increment this could add 7 once more; for a file WRITE, sending it
again has consequences defined by the provider. Set the retry policy and the
check of the actual result according to your own operation.

In Exchange the requestId is a correlation, so it is not reused while a late
reply may still arrive for an old request. It is not a deduplication key.
Exchange itself forms the packet header in the caller's output. This **whole**
output buffer has to be disjoint from the application objects from which
callbacks borrow a response; a separate payload prefix check does not provide
this transport precondition. The examples are checked on a host with no
UART/TCP and no instrument; the commands to run them and the limits of this
confirmation are in the
[user_guide README](../../examples/user_guide/README.md) and the
[device_integration README](../../examples/device_integration/README.md).
