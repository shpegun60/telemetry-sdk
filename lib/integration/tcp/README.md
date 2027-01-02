# Native TCP stream integration

Optional component `tcp_server` supplies no socket, OS, queue, RPC or additional
wire envelope. It carries existing Resource v1 packets and Encoded TEQ1 frames
unchanged. One application owner controls each connection and shared Model/Workspace.

`FrameReader` consumes arbitrary partial or coalesced chunks into caller-owned
storage, returns the consumed prefix, and retains one complete frame until
`release()`. `Server::receive()` dispatches that frame through the existing
Resource or Encoded dispatcher. One pending reply blocks further ingress until
`releaseReply()`. Preserve unconsumed input; no operation execution queue exists.
Input passed to `FrameReader::feed()` must be disjoint from its entire storage
span. An overlapping input is refused with `Invalid` and zero consumed bytes,
before any write; the reader's prior state and storage remain unchanged, so a
disjoint continuation can still complete a partial frame. An already ready or
failed reader keeps its existing status without consuming input.

## The ready way: `DeviceServer`

Component `device_server` puts a device's side together in one object: the
packed descriptor, a Workspace, the `EncodedProfile` (`session.bin`,
`read-many.bin`, `batch.bin`), the application's own files after them,
optional pushes (`subscribe.bin`) and the `Server`, with the order rules
below kept for you. No socket, task or heap; size everything at compile time.

<!-- loop:begin -->
```cpp
#include <integration/tcp/DeviceServer.hpp>
#include <integration/telemetry/v3/IdentityFile.hpp>
namespace tcp = telemetry::integration::tcp;
namespace id = telemetry::protocol::identity;

resource::telemetry::v3::IdentityFile identity;   // which device this is

// Made once, for the device's whole run.
tcp::DeviceServer<model, {.files = 2, .pushFields = 32}> server{
    resource::file(id::path, identity), resource::file("/logs/events.csv", eventLog)};

bool begin() {                                    // once, before the first connection
    // The chip's own number, another one in every STM32: the one place to change for another chip.
    const std::array<std::uint32_t, 3> chip{HAL_GetUIDw0(), HAL_GetUIDw1(), HAL_GetUIDw2()};
    std::array<char, id::maxText> text{};
    return identity.set(id::hexId(std::as_bytes(std::span(chip)), text), "Lamp", "LAMP-1", "1.0");
}

std::array<std::span<const std::byte>, 4> queue;  // chunks received and not yet taken, oldest first
std::size_t queued = 0;                           // each chunk's storage stays valid until taken

void flush() {                                    // sends what is due and waits
    for (auto out = server.outgoing(nowMs(), socketWritable()); !out.empty();
         out = server.outgoing(nowMs(), socketWritable())) {
        socketSend(out);                          // the transport takes a copy
        server.sent();
    }
}

void pump() {                                     // after every receive and from the main loop
    flush();
    while (queued != 0) {
        const auto fed = server.receive(queue[0]);   // at most one request
        queue[0] = queue[0].subspan(fed.consumed);
        flush();
        if (queue[0].empty()) {                   // taken: the next chunk follows it
            for (std::size_t i = 1; i < queued; ++i)
                queue[i - 1] = queue[i];
            --queued;
        }
        if (fed.status == tcp::Status::Blocked)
            return;                               // a reply waits: the rest stays queued
        if (fed.status != tcp::Status::Ready && fed.status != tcp::Status::NeedMore) {
            queued = 0;                           // closed: drop what is left
            return;
        }
    }
}

void accepted() {                                 // each new connection, before its bytes
    server.accept();
    queued = 0;
}

bool received(std::span<const std::byte> chunk) { // false: full, offer it again after pump()
    if (queued == queue.size())
        return false;
    queue[queued++] = chunk;                      // after what is held, never instead of it
    pump();
    return true;
}
```
<!-- loop:end -->

`nowMs()`, `socketWritable()` and `socketSend()` are the application's: the
clock, "the socket can take bytes" and the copy into the transport.
`HAL_GetUIDw0()` to `w2()` are in ST's HAL.
[Loop.cpp](../../../examples/device_server_loop/Loop.cpp) holds this block
byte for byte beside fake ones, and `tests/docs/run.py` compiles it, runs it
(two requests in one chunk and a third in the next, the socket not writable:
all three are answered once it is; another chip's number is another ID) and
fails when the README and the file differ.

- `begin()` gives the device its ID.
  [Which device it is](../../../doc/user/GettingStarted.md#step-11-say-which-device-it-is)
  says what a host does with it, why it is never a constant, and what to do on
  another chip.
- `outgoing()` gives the reply to the last request first, else a push that is
  due, else nothing; the same bytes come back until `sent()`. With
  `writable` false nothing is lost: a reply waits, and so does a push falling
  due, which carries the values of the moment it goes out. Only when a whole
  period passes so does the host count one missed. So a loop may ask all the
  time, as the one above, or only when the transmitter is free.
- `receive()` takes one request at a time. While a reply waits it takes no
  bytes (`Blocked`); keep the rest and feed it after `sent()` - the loop above
  keeps it in `queue` and `pump()` offers it again, from the main loop, once
  the socket is writable. A chunk that arrives meanwhile goes in the queue
  after it, never in its place; when the queue is full `received()` returns
  false and the transport must hold the chunk back (lwIP: keep the pbuf,
  do not call `tcp_recved()`) and offer it again after `pump()`. Dropping
  either would lose a pipelined request.
- `accept()` starts a new connection on the same objects: no session, no
  list of values to push, nothing pending. A firmware's static object therefore serves
  every connection, not only the first.
- `fault()` says why a DeviceServer answers nothing: a buffer empty or shared,
  the file table out of order, the profile inside a buffer, or push limits
  that make no `subscribe.bin` (`PushLimits`).
- Options: `rxBytes` (512) and `txBytes` (2048), the largest request and
  reply with the frame's 32-byte header. `read-many.bin` and `batch.bin`
  announce what they leave for a body - 480 and 2016 bytes for a Batch by
  default - so a host sends no request and asks for no reply over them, and a
  longer ReadMany or Batch goes in several requests. Buffers too small for the
  least the format can say (6 and 10 bytes for ReadMany, 10 and 14 for a
  Batch) announce that least: it holds no Field, no argument and no value.
  `files`, how many files of the application's own the constructor
  takes; `pushFields`, how many values a host may have pushed at once (0 = no pushes), 12 bytes and a half
  of RAM each, and `pushBytes` (546), the largest push: 41 bytes, the values, and two to three bits for each.
  A value is a Field, a member of a struct or an element of an array; `partBytes` is for an array
  larger than `txBytes` whose elements are pushed, and `pushLists` for more than one list at a time
  ([Device-pushed values](../../../doc/DevicePushedValues.md#the-devices-part)). Since SDK 1.8.0; may still change.
- Buffers too small for the Model do not compile. One write, one call and one
  read are never split, so `rxBytes` holds the largest value a host may write,
  the largest arguments of a Command and the largest request of a Service, and
  `txBytes` the largest value read and the largest reply of a Service, each with
  the frame's 32 bytes; at the least 42 and 46 bytes, the smallest Batch. Pushes ask for nothing more: a list
  comes in pieces as long as `rxBytes` takes. The refusal shows the
  bytes given, the bytes needed and what needs them:
  `RxBytes<128, 292, LargestFrame::FieldWrite>`. A link that is meant to serve
  only a part - one Model over Ethernet and over a small UART - says so with
  `.partOfModel = true`; there a request over `rxBytes` ends the connection (a
  frame link gives no reply), and a read over `txBytes` answers `BufferTooSmall`.
- A link that delimits its own frames - COBS over a UART - feeds
  `receiveFrame(frame)` instead, one decoded frame at a time, and sends what
  `outgoing()` gives as one frame. A frame that is not exactly one acceptable
  request gets no reply and the link stays open; while a reply waits, a frame is
  not taken (`Blocked`, nothing consumed) - offer it again after `sent()`. The
  profile is the same as over TCP, so `SerialTransport::open(Opening::encoded(session))`
  opens it the way `ConnectionSession` opens a TCP device.
- Such a link has no connection to accept, so the requests tell one host from
  the next. A host writes `session.bin` once a connection: a second write of it,
  valid as a first one, is the next host. It starts over as `accept()` does - the
  old session, its list and its request ids are gone - and is taken as
  the first. A list of the files is not a new host, so a client may refresh its
  list and keep its session. But the next host lists before it writes, so a
  Resource LIST from cursor 0 quiets the pushes of the session: they go on with
  the next request of that session, or about a second after the last file
  request, and those whose period passed meanwhile count in the sequence as
  missed. A host that only
  reads files and never writes `session.bin` ends no session: when the host before
  it left without a word, its pushes come back until their lease ends, and
  `SerialTransport` drops them. Up to SDK 1.0.2 the list itself started over.
- The parts stay reachable - `profile()`, `server()`, `push()`, `files()` -
  and are still usable on their own, as below. Nothing here is required.

### From a computer: `DeviceListener`

A firmware brings its own transport: lwIP, a UART. On a computer - an emulator,
a simulator, a test - component `qt_device_server` is that part, on Qt Network:

```cpp
#include <integration/qt/DeviceListener.hpp>
namespace qt = telemetry::integration::qt;

tcp::DeviceServer<model, {.pushFields = 32}> server;
qt::DeviceListener listener{server};
if (!listener.listen(5577))                      // this computer only; port 0 takes a free one
    qWarning() << listener.errorString();
```

- One client at a time, as the server has one session and one Workspace. A
  second connection is closed at once (`clientRefused()`) and the first is not
  touched; the next client after it starts over with `accept()`.
- The reply goes before a push, and the socket gets a frame only when it has
  written the last one whole. A client that reads slowly costs one frame of
  memory: it misses pushes, and its requests wait in the network.
- Bytes that are no request end the connection; `clientDisconnected()` says why
  in words. A connection ended while a request runs ends right after it.
- It serves any object with `accept()`, `receive()`, `outgoing()`, `sent()`,
  `close()` and `closed()` (`qt::ServesDevice`): put an object of your own
  around a `DeviceServer` to count, to delay a reply or to write a trace.
- `listen()` opens the port for this computer. `QHostAddress::Any` lets others
  in; the protocol has no login, so that is the application's decision.

The component is an opt-in. `device_server`, `tcp_server` and `core` neither
include nor find Qt, sockets or the heap because of it.

The parts learned the same: `Server::reset()`, `EncodedProfile::reset()` and
`ReadManyProfile::reset()` begin a new connection in place, and
`Server::fault()` tells why a Server closed itself when it was built.

### The stack of the task that owns the server

`receive()` runs the request, and the application's getter, setter or service
inside it, on the caller's stack. That stack is the task's, and an overflow on a
microcontroller is undefined behaviour. The high-water mark of every request
profile was **measured**: the stack painted, the image of
[`tests/stack_measure`](../../../tests/stack_measure/README.md) run on a
Cortex-M7 (QEMU `mps2-an500`, no board), one request of each profile handed to
the owner loop above, STM32CubeIDE's GCC 14.3.1, `-mcpu=cortex-m7
-mfloat-abi=hard -fno-exceptions -fno-rtti`. Bytes, from the call of
`received()` down, that loop's own frames included:

| Request | `-Os` | `-O0` (CubeIDE Debug) |
| --- | --- | --- |
| discovery (Resource LIST, READ of a file), session write | 624 | 1368 |
| plain Field read / write, Command | 1772 | 2600 |
| plain Service (a struct in, a struct out) | 1788 | 2856 |
| ReadMany, 8 Fields | 1568 | 2532 |
| Batch, 32 items (writes, Commands, Services, reads) | **2860** | **4352** |
| a list of 8 values to push, written | 712 | 1308 |
| push (`outgoing()` with that list) | 248 | 644 |

Any host may send a Batch, so size for it. Recommended for the task that calls
`receive()`: the measured worst case, plus a quarter as margin, plus **the
frames of your own getters, setters and services**, plus the exception frame of
the interrupts that can preempt the task (104 bytes with the FPU context
saved):

- `-Os`: 2860 + 25 % = 3575, so **4 KB** (1024 words) at least;
- `-O0`: 4352 + 25 % = 5440, so **6 KB** at least.

What the numbers are and are not:
- **Measured:** this model (a 7-byte struct Field, a Command and a Service over
  it, eight 32-bit Fields), getters that call nothing, the SDK at this revision.
  The method checks itself: a function that touches exactly 1024 bytes reads
  1024 at `-Os`.
- **Measured on a board:** the NUCLEO-H7S3L8, 22 December 2026: a Batch of 32
  took 2860 B at `-Os` and 4352 B at `-O0`. QEMU gave the same figures as the
  board, row for row.
- **Not measured:** another compiler or revision, a model whose
  payload structs are larger (the codec frames are expected to grow with them),
  getters that call into HAL or a filesystem, Modbus (`.modbus = true`). Run
  `tests/stack_measure/run.py` again after changing any of them; on a target,
  paint your own task's stack and read the mark after a Batch.
- **Cross-check, not a bound:** `-fstack-usage` frame sums along the Batch chain
  (`Server::dispatch` 248, the profile's lambda 376, `BatchDispatcher` 1280,
  `batchEncoded` 536, `dispatchEncoded` 192, field read 32 and 24 at `-Os`) give
  2688, 6 % under the measured figure. For a plain request the same sums give
  about 1.2 KB against the measured 1.8 KB, so frame sums are not a safe way to
  size a stack: they miss indirect calls and the application's frames.

## Boundaries and bootstrap

Request first bytes 1–5 select Resource LIST/STAT/READ/WRITE/SAVE. Their sizes
are 9/5/13 bytes, 16 plus the little-endian u16 at offset 14, or 13 for SAVE. First byte `0x54`
selects TEQ1, whose size is 32 plus little-endian u32 `payloadBytes` at offset20.
Full existing TEQ1 validation still applies. Bounds are checked before addition.

Resource replies require one known outstanding operation: STAT6, WRITE14, SAVE10,
LIST/READ12 plus u16 at offset10. A single `InvalidData` byte is never a completed
reply: EOF or timeout closes the connection. A valid normal error envelope can
start with the same byte, so it cannot be classified from that byte alone.
The server closes on malformed input instead of emitting an ambiguous short error.

Bootstrap performs sequential checked LIST/STAT/READ against a configured
Descriptor path, owns copied descriptor bytes and validates them before admission.
There are no packet retries. After one bootstrap reply, reject already-buffered
trailing bytes before issuing another request. Timeout, malformed or unsolicited
input closes the connection; never label an old reply with a new request identity.
After bootstrap the application uses existing `EncodedBackend` and its FIFO.

## Session and lifetime

The first fully validated TEQ1 request binds its nonzero session to this admitted
TCP connection. Later session mismatches and nonincreasing request IDs close it
without endpoint execution. This is connection binding, not authentication or
duplicate suppression across connections. The application validates the peer and
pins the descriptor revision; changing that revision closes the connection.

RX, TX and Workspace storage must be stable and mutually disjoint. Send only
`reply()` bytes, and call `releaseReply()` after the transport owns a full copy or
has finished reading the borrowed buffer. `close()` revokes logical access; it
does not establish physical TX/RX release or erase buffer bytes. Close/drain the
driver before destruction. Reentrant ingress is refused; closure during a native
callback prevents publishing a later reply.

For the initial single-client profile the server finishes synchronous dispatch,
closes the old socket and discards its parser state before admitting a new one:
`reset()` on the Server and its profile, or `DeviceServer::accept()`.
Successful fresh descriptor bootstrap then establishes prior server context
closure. Local socket disconnection alone is not evidence of remote quiescence.

```cpp
#include <integration/tcp/Server.hpp>
// Stable Model/Workspace/files/rx/tx live longer than server and socket operations.
telemetry::integration::tcp::Server server(model.view(), workspace, files.view(), rx, tx);
// Owner retains input.subspan(result.consumed), hands server.reply() to transport,
// and calls releaseReply() only after the transport owns that complete reply.
```

CMake links `Telemetry::tcp_server`.
See the maintained [host tests](../../../tests/tcp_stream/README.md).

For explicit TRM1 and TBM1 discovery together, select
`Telemetry::tcp_encoded_profile` and include `EncodedProfile.hpp` before creating
the optional Server constructor. One Resource session WRITE binds both
capabilities; op5 routes ReadMany and op6 routes Mixed Batch using that same
session and replay guard. The profile does not know the Server's buffers: its
constructor takes the limits the two files announce, first the Batch's items,
request and reply bodies, then ReadMany's. Without them they are the protocol's
largest, 65535 and 65535 bytes for a Batch and 130 and 514 for ReadMany. With rx
or tx under that plus the 32-byte header, name what your buffers take:

```cpp
// rx and tx are 2048 bytes each: ReadMany's largest fits, a Batch is limited.
constexpr std::uint16_t body = 2048 - telemetry::protocol::encoded::headerBytes;
telemetry::integration::tcp::EncodedProfile profile{descriptorBytes, fingerprint, 32, body, body};
```

A request over the receive buffer closes the connection, so a limit too large
costs the host its session. `DeviceServer` names its own buffers.
`ReadManyProfile` keeps its previous read-only profile.
The legacy constructors do not acquire Batch link roots. See
[Qt connection](../../../doc/client/QtConnectionSession.md#optional-mixed-batch) and
[installed consumer tests](../../../tests/qt_batch/README.md).

**The device's own files beside a profile's.**
- A profile serves its own files: the descriptor, `session.bin`,
  `read-many.bin`, and `batch.bin` for the encoded profile.
- To serve logs, settings or data as well, begin a table with the profile's
  files and pass it with the profile. `systemFiles()` names the same providers
  the profile uses, so a session binds the same way:

```cpp
const auto table = resource::filesystem(profile.systemFiles(),
                                        resource::file("/logs/events.csv", eventLog),
                                        resource::file("/config/settings.csv", settings));
telemetry::integration::tcp::Server server(model.view(), workspace, profile, table.view(), rx, tx);
```

- A table that does not begin with the profile's files, in their order, is
  refused: the Server is closed.
- The client lists the profile's files first, then the device's.
  [Device files](../../../tests/device_files/README.md) checks this over a live
  session.
- [Device file conventions](../../../doc/DeviceFileConventions.md) lists every
  `/telemetry/` file, what a host does with each and the rules for the device's
  own file names.

**Which unit it is: `/telemetry/identity.bin`.** The descriptor is the same for
every unit of one firmware, so a client cannot tell two boards apart by it, nor
keep each one's files apart. A device that serves an identity file can be:
- **id:** unique to the unit and never changing - the MCU's unique ID
  (`identity::hexId` formats it) or a serial number from production, never the
  same in every board
  ([why, and how to get one](../../../doc/user/GettingStarted.md#step-11-say-which-device-it-is));
  letters, digits, `.`, `_` and `-`, at most 64 bytes.
- **name:** what its user calls it; may be empty or change.
- **model, firmware:** optional.

```cpp
resource::telemetry::v3::IdentityFile identity; // IdentityFile.hpp, tcp_encoded_profile
std::array<char, 24> text{};
identity.set(telemetry::protocol::identity::hexId(uid, text), savedName, "PA-3", "1.4.2");
const auto table = resource::filesystem(profile.systemFiles(),
                                        resource::file(telemetry::protocol::identity::path, identity),
                                        resource::file("/logs/events.csv", eventLog));
```

- The bytes are defined once, in `wire/IdentityWire.hpp`, writer and reader
  together; at most 512 bytes, so one READ returns the file.
- `rename()` changes the name in place; call it from the context that serves
  the file. Clients read the identity when they connect.
- `qt::ConnectionSession` reads it once a connection is ready or files only, and
  offers `identityState`, `deviceId`, `deviceName`, `deviceModel`,
  `deviceFirmware`; a missing or broken file never refuses a connection.
