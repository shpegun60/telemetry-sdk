# COBS over Telemetry and resources

Authors: Ruslan Kovtun (shpegun60), codexAi. [MIT](../../LICENSE).

[API Overview](APIOverview.md) · [Codec](CodecAndWorkspace.md) · [Resource](Resources.md)

This page shows how to use [`shpegun60/cobs`](https://github.com/shpegun60/cobs)
to frame your own telemetry and resource messages. The complete program and the
build commands are in the [COBS integration example](../../examples/cobs_integration/README.md).
Your protocol's operations are in [TransportWalkthrough](TransportWalkthrough.md).

A device that serves the SDK's own hosts over a UART does not need a protocol
of its own: `tcp::DeviceServer::receiveFrame()` takes each COBS frame whole and
answers with the same `session.bin` profile as over TCP, and the Qt serial host
and the CLI speak it ([lib/integration/tcp/README.md](../../lib/integration/tcp/README.md#the-ready-way-deviceserver),
the NUCLEO-H7S3L8 demo in `examples/nucleo_h7s3l8`). This page is for your own
route over COBS.

## Two different tasks

| Layer | What it does | Who defines the format |
| --- | --- | --- |
| The telemetry codec | A C++ value to canonical bytes and back, without padding | The current wire v3: fixed scalar widths, LE, bool 0/1, the members' structural order |
| The application protocol | Chooses Read/Write/Command/Service or files, sets IDs and statuses | Your application; here a ready Direct/Resource example is used |
| The resource protocol | LIST/STAT/READ/WRITE/SAVE for a u32 file index | The [resource packet contract](../../lib/resource/protocol/README.md) |
| The COBS endpoint | Assembles bytes into packets, adds length, CRC, encoding and the delimiter, and manages blocks | The `cobs::Format` both peers agree on |
| The byte transport | Sends and receives chunks, reports a physical loss of bytes and TX completion | Your application's UART, TCP or other driver |

LE does not mean "a little-endian processor only". For example, the number
`0x12345678` always has the wire bytes `78 56 34 12`. A little-endian target can
do a fixed-size `memcpy`; on a big-endian target the codec assembles and splits
the bytes explicitly. This is a compile-time choice, with no runtime endian
branch. A floating-point payload has the IEEE binary32/binary64 representation,
a bool a separate byte 0/1. C++ padding is not carried. The Type model rejects
unsupported representations; "any C++ object" is not a wire value.

Our serializer stays the same optimized codec. COBS does not replace
reflection, the TypeRegistry or canonical value encoding. Its
`append_le/read_le` are convenient for **your packet header**, and DTOs are
encoded with `telemetry::encode/decode`.

The standalone codec can also be used in your own COBS packet without a Field,
Command or Service, a Model or a filesystem. The payload's type is then decided
by your application protocol; the [Codec guide](CodecAndWorkspace.md) shows
encode and all three decode forms. The runnable example below chooses a Model
for the Direct route and a filesystem for the Resource route - that is its
application composition, not a dependency of COBS framing.

## Architecture

```mermaid
flowchart TD
    A[UART / TCP bytes] --> B[COBS consume]
    B --> C[Complete immutable Packet]
    C --> D[Application route / operation / ID]
    D --> E[Telemetry encoded Model]
    D --> F[resource protocol process]
    E --> G[Application reply body]
    F --> G
    G --> H[COBS Message + send]
    H --> I[Driver borrows TX bytes]
    I --> J[TX completion + poll]
```

Files are optional here: the Direct route reaches the Model directly. The
Resource route is needed only for files. `DescriptorFile` and `ValuesFile` can
be added to the filesystem like your own version, settings or log providers;
[DescriptorAndValues](DescriptorAndValues.md) explains it.

## 1. Choose bounded storage and the wire format

```cpp
#include <cobs/Cobs.h>

using Link = cobs::Endpoint<wire::Pool<8, 2>,
                            cobs::Format<crc::Crc16Bitwise, 128>>;

Link link;
```

This is a fragment of a declaration; the complete working program is in the
example. The Pool's numbers 8 and 2 are the counts of RX and TX blocks, and 128
the useful payload bytes. The length, the CRC and the encoder's headroom need
not be subtracted from 128 by hand. In the example the length takes 1 byte and
the CRC 2 bytes. Another Format may have another length width; the client and
the Device must use agreed settings. The CRC is not detected automatically.

A Pool gives bounded storage without a heap. Choosing `wire::Heap` is an
explicit application decision. Telemetry tables and the filesystem do not
change with it. An endpoint does not move and outlives its Message and Packet
handles. In firmware put the endpoints and pools in stable storage counted in
the RAM budget; the host example promises no small total task stack.

## 2. Bind your byte transport

An endpoint needs two callbacks:

| Callback | Meaning |
| --- | --- |
| `bool send(span<const uint8_t>)` | true: the transport borrowed **exactly these bytes**; false: it borrowed nothing |
| `bool busy()` | true: the transport may still read the borrowed bytes; false: it no longer touches them |

The example's `Transport` in [main.cpp](../../examples/cobs_integration/main.cpp)
keeps the borrowed span until `finish()`. On a real UART that is the time until
TX DMA has confirmed completion or stopped. The callback does not return false
once DMA has started reading the buffer. Both callbacks are synchronous,
`noexcept`, and do not re-enter the same endpoint.

```cpp
// A fragment: transport and link are already made and stay alive.
const bool bound = link.bind(
    Link::Sender{tiny::bind<&Transport::send>(transport)},
    Link::BusyQuery{tiny::bind<&Transport::busy>(transport)});
```

`bind()` rejects an incomplete pair; check its result. The driver or transport
outlives the last TX borrow, and rebinding is not allowed during an active
transfer. The STM32 UART glue has its own
[COBS integration guide](https://github.com/shpegun60/cobs/blob/2e0abf260848fcb74e4a57b37532188047759643/doc/INTEGRATION.md).
The telemetry library includes no HAL or UART driver.

## 3. Build an application packet

The current example separates the route from the operation:

| Route | The body after the route |
| --- | --- |
| 1 Direct | `u8 operation, u32 LE packedId, canonical payload` |
| 2 Resource | A complete generic LIST/STAT/READ/WRITE/SAVE packet |

For a Field read, Period has ID 0 in our Device:

```cpp
auto message = link.make_message();
// The complete program checks the message and the result of EVERY append.
const bool ok = message
    && message.append_le(std::uint8_t{1}) // Direct route.
    && message.append_le(std::uint8_t{1}) // Read operation.
    && message.append_le(std::uint32_t{0});
```

For a Write, the body after the header holds `telemetry::encode(value, bytes)`.
Pass the bytes obtained through `append_bytes()`, as `appendValue()` in the
example does. Do not use `append_native(struct)` and do not send
`sizeof(Request)` bytes from memory: that puts platform padding and the native
representation back into your wire. `wire::read_le` reads a scalar header with
a bounds check; the telemetry codec reads a struct or array payload by its Type.

The absence of a length prefix in this body is deliberate. COBS is already the
framing layer; do not pass its decoded Packet again through the length-prefix
`StreamReceiver` of device_integration.

## 4. Send and keep ownership

| SendResult | Meaning | The application's action |
| --- | --- | --- |
| Sent | The endpoint took the TX block; the Message is empty | Wait for the borrow to end and call poll |
| Busy | The Message still owns the block; the transport is unavailable | Keep a pending Message and retry once TX is free |
| Unbound | The sender/busy pair is not bound | Set up the transport |
| Failed | Starting the transfer was refused; the prepared Message is kept | Find the reason; do not count the bytes as delivered |
| Invalid | The Message is empty, foreign or has an unacceptable layout | Fix the construction or ownership |

`Sent` is not a confirmation that a setter or Command ran on the Device. The
**application reply** carries that confirmation. On Busy do not destroy the
Message and do not create an unbounded pending queue. One retained Message or a
bounded queue is a decision of the application layer.

Call `link.poll(now)` after the transport has stopped reading the TX bytes.
Poll returns the block to storage. Do not zero or free it by hand. A Message
that has already gone out as Sent cannot be appended to or sent again.

## 5. Take chunks and run one operation

```cpp
// A fragment of the application or task loop; roundTrip() shows building the response.
link.consume(rxChunk);
while (auto packet = link.pop_packet()) {
    const auto completeBody = std::as_bytes(packet.data());
    const auto reply = app::api::onCompletePacket(completeBody, replyBuffer);
    // Encode only replyBuffer[0..reply.written) into a new COBS Message.
    // On Busy keep the Message until the next TX step.
}
```

A Packet is an immutable RAII handle. Its bytes live while the handle and the
underlying endpoint live. In the example the handler decodes the request
synchronously and calls the Device, so the request Packet can be released once
it returns. It does not pass the borrowed request span to a deferred Command
queue: the owner must keep its own Request if it returns Accepted.

The COBS builder copies `append_bytes()` into its block. After a successful
append the local replyBuffer can be reused; the transport then borrows the
endpoint's TX block. An incomplete RX chunk runs no telemetry callback. One
`consume()` may complete several packets - hence the while.

Serialize consume, pop, send, poll and bind and the telemetry or resource
handler in the matching execution context. The host example runs no callbacks
in an ISR. On a UART the ISR driver collects or marks the bytes, and the
application task handles the ready chunks and the business logic by the
driver's contract ([which calls may run in an interrupt](ApplicationIntegration.md#what-may-run-in-an-interrupt)).

## 6. Physical loss and recovering the boundary

On a confirmed loss of bytes call `notify_gap()`. The endpoint drops the
unfinished frame and waits for a delimiter to recover the boundary. Ready queued
packets are kept. **A short chunk, UART IDLE or a temporary absence of bytes is
not a gap by itself.**

In the host example only the first bytes of a frame are given first, then a gap,
then its delimiter `00`, and only then a new whole frame. If the delimiter was
lost after the gap too, the first following frame may serve as the
resynchronization boundary; it cannot be promised as a delivered packet.

## 7. Files and Descriptor/Values

The Resource route passes `packet.data()` after the route to
`resource::protocol::process(files.view(), ...)`. A file of your own needs only
a provider and `resource::file(path, provider)` - the COBS endpoint does not
know the path and does not look the file up. The example checks LIST, STAT, a
version READ and a partial Note WRITE through the same COBS endpoints.

For a generic READ leave room for the route and the 12-byte response header. In
a 128-byte application body that is at most 115 bytes of data. The Descriptor
allows byte chunks; Values needs room for a whole token, so check
`maxTokenSize()` against this capacity. Details:
[Resources](Resources.md), [Descriptor/Values](DescriptorAndValues.md),
[wire v3](../WireV3.md).

COBS does no Bind and does not compare the descriptor's fingerprint. When
needed, the application body can be a separate Bind/Exchange packet instead of
our Direct/Resource route. Then use the
[structured_protocol example](../../examples/structured_protocol/README.md)
explicitly, with its packet sizes; do not mix the headers and operation codes of
the two examples.

## Checks and limits

The [COBS runner](../../tests/cobs/run.py) checks real endpoints, the CRC,
ownership and 368 executed conditions. A separate test changes one payload byte
while keeping the COBS blocks, the length and the delimiter: the receiver
reports a CRC failure, does not pass the packet to the application and takes the
next correct frame. All 128 application bytes in both directions, embedded
zeros, the refusal of 129 bytes and the release of borrowed TX and RX blocks are
checked too. Sanitizers run on Linux; ARM mode checks compiling and linking.
Real UART DMA execution of this telemetry example is not claimed here.

The [cross-endian runner](../../tests/structured/codec/endian.py) runs the same
codec, resource, Descriptor and Values programs on a little-endian host and on a
real s390x target under QEMU. That is a separate check of endian independence,
not a measurement of ARM performance and not a hardware qualification.
