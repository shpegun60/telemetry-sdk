# Device file conventions

A device speaks to a host through a flat list of files (the
[Resource protocol](../lib/resource/README.md)). Some of those files have a
fixed path and a fixed format, and every host looks for them by that path. The
rest are the device's own.

This page covers:
- every file the SDK defines, and who makes each one;
- what a host does when a file is there, missing or wrong;
- what a host may change;
- the rules for the device's own files.

The byte layouts are defined elsewhere; each row links to its definition.

## The `/telemetry/` folder

`/telemetry/` belongs to the SDK. A device puts only these files there:

| Path | What it is | Made by | A host | Needed |
|---|---|---|---|---|
| `/telemetry/descriptor.bin` | The device's fields, commands and services: `TDS3`, [WireV3.md](WireV3.md) | The application places a `DescriptorFile` ([v3](../lib/integration/telemetry/v3/README.md)); a TCP profile serves the descriptor it is given | reads | For everything but files |
| `/telemetry/values.bin` | Every field's value at once: `TVL3`, [WireV3.md](WireV3.md), `ValuesFormat.hpp` | The application places a `ValuesFile` | reads | No |
| `/telemetry/identity.bin` | Which unit this is and what its user calls it: `TID1`, [`IdentityWire.hpp`](../lib/wire/IdentityWire.hpp) | The application places an `IdentityFile`, or its own class derived from it to be renamed | reads; changes it only through `rename()` | No |
| `/telemetry/session.bin` | Binds one connection to a session number: four bytes, a little-endian nonzero `u32` | The TCP profile | writes once while connecting | When `read-many.bin` or `batch.bin` is listed |
| `/telemetry/read-many.bin` | What ReadMany admits: `TRM1`, [ReadManyEncoded.md](client/ReadManyEncoded.md) | `ReadManyProfile` and `EncodedProfile` | reads | No |
| `/telemetry/batch.bin` | What Mixed Batch admits: `TBM1`, [MixedBatchEncoded.md](client/MixedBatchEncoded.md) | `EncodedProfile` | reads | No |
| `/telemetry/subscribe.bin` | Device-pushed values: the capability on read, the host's list on write, both `TSB2`, or `TSB1` of a device built before SDK 1.8.0, [DevicePushedValues.md](DevicePushedValues.md) | `DeviceServer` with `.pushFields`, or the application places a `BasicListEndpoint` or `SubscriptionEndpoint` | reads, then writes to begin, renew and end | No |
| `/telemetry/modbus.bin` | The device's Modbus map: `TMB1`, [ModbusMap.md](ModbusMap.md), [`ModbusMapWire.hpp`](../lib/wire/ModbusMapWire.hpp) | `DeviceServer` with `.modbus = true`, or the application places a `modbus::Server`'s `file()` | reads, to show and export the map | No |
| `/telemetry/rpc.bin` | An RPC mailbox: `TRPC` requests, `TRPS` replies, [RpcMailboxV1.md](RpcMailboxV1.md) | The application places an `RpcMailbox`; this path is the convention, and an application may serve it under another path outside `/telemetry/` | an RPC client writes and reads it | No |

The first eight are the protocol's own files; the mailbox is a channel a host
writes to. Every path is exact: a host does not look for a file under another
name or in another folder.

Things to know about some of these files:
- **Session file.** It is written with cursor 0, `final`, and exactly four
  bytes. Its Stat must say four bytes and Writable. The first write binds the
  profile to the session; every later write is refused, and so is a write after
  the profile has served its first encoded request. A profile serves one
  connection: create one per accepted connection
  ([QtConnectionSession.md](client/QtConnectionSession.md)). A serial line has no
  connection to accept: there a `DeviceServer` takes a second write as the next
  host and starts over
  ([DeviceServer](../lib/integration/tcp/README.md#the-ready-way-deviceserver)).
  A host writes `session.bin` before it reads `read-many.bin` and `batch.bin`:
  until then they may still name the session of the host before.
- **Identity file.** An `IdentityFile` that was never `set()` serves an empty
  file. A host reads it to its end and takes no bytes as no identity. The ID in it
  is the chip's own number, or one given at production, and never the same in every
  board ([why, and how](user/GettingStarted.md#step-11-say-which-device-it-is)).
- **Mailbox path.** Several RPC sessions may each serve `/telemetry/rpc.bin` at
  index 0 of their own file view ([RpcSessionsV1.md](RpcSessionsV1.md)).

## What a host does with them

### Over TCP: `qt::ConnectionSession`

`qt::ConnectionSession` connects over TCP. It lists the device's files, then
looks for the descriptor, session, ReadMany and Batch files anywhere in the
list:

| The device | The connection |
|---|---|
| lists no `descriptor.bin` | carries the device's files only: `filesOnly()`, `limitation()` is `NoDescriptor` |
| refuses to stat or read it | files only, `DescriptorUnreadable` |
| serves one under 64 bytes or over 4 MiB (`Limits::maxDescriptorBytes`) | files only, `DescriptorSize` |
| serves one that does not parse, or whose size and header disagree | files only, `DescriptorRejected` |
| lists `read-many.bin` or `batch.bin` without `session.bin`, or `session.bin` without either | files only, `Capability` |
| serves a `session.bin` whose Stat is not four bytes and Writable, or that refuses the write | files only, `Capability` |
| serves a `read-many.bin` or `batch.bin` that is not 24 bytes of `TRM1` or `TBM1`, or whose session or descriptor fingerprint does not match | files only, `Capability` |
| lists none of `session.bin`, `read-many.bin` and `batch.bin` | connects; `readManySupported()` and `batchSupported()` are false |
| lists `descriptor.bin`, `session.bin`, `read-many.bin` or `batch.bin` twice | fails: `lastError()` is "Invalid Descriptor discovery reply" |
| lists no `identity.bin`, or serves it empty | connects; `identityState()` is `Absent` |
| serves an `identity.bin` that is not an identity | connects; `identityState()` is `Unreadable`, and `identityProblem()` says why |
| lists no `modbus.bin`, serves it empty, or connects files only | connects; `modbusMapState()` is `Absent` |
| serves a `modbus.bin` that is not a map, was made for another descriptor, or names a Field the descriptor lacks | connects; `modbusMapState()` is `Unreadable`, and `modbusMapProblem()` says why |

A web client reads the same bytes with `decodeIdentity` in
[web/telemetry.js](../web/README.md), refusing them in the same words.

A `ConnectionSession` keeps the first 4096 listed paths in `discoveredPaths()`.
It finds the descriptor, session, ReadMany and Batch files further down the
list too. But it looks for the identity, and applies the write protection below,
only among those 4096, and it reads the identity from its first entry. List the
SDK's files first. Other hosts have their own limits: the code generator's
`fetch` lists up to 65536 paths.

### Over a serial link: `qt::SerialTransport`

`SerialTransport::setTarget(port, baud)` then `open(Opening::encoded(session))` opens
whatever profile the device lists:

- `session.bin` listed: the profile TCP serves (a `DeviceServer` fed with
  `receiveFrame()`). The session is written to `session.bin`, then
  `read-many.bin` and `batch.bin` are read and must name it.
- `read-many.bin` listed without `session.bin`: the older epoch profile. The
  session is the one `read-many.bin` names, which the device chose;
  `epochSession()` says so. A `batch.bin` without `session.bin` is a broken
  profile.
- Neither: the descriptor alone.

`open(Opening::descriptorOnly())` reads the Descriptor alone and writes nothing to the
device. A device without `read-many.bin` connects: ReadMany is a capability like
Batch, and a caller that requires it checks `readManyCapability()` after `ready`
and closes with its own words. The line may still carry what the device was
sending to the host before - its pushes, a last reply; such frames are dropped
until the connection has its session, and so is all that comes before its first
request. A late reply to a file request of that host that comes after it has nothing
to tell it by: it fails this opening, and the next one succeeds. A list of the files
asked for again goes to the device from the second file on, and the first, known from
the connection's own list, is put back: a firmware with an SDK before 1.1.0 takes a
list from the start for the next host. The
transport itself does not look for `identity.bin`; a `ConnectionSession` over it reads
the identity once it is connected, as over TCP. A
descriptor that is missing, unreadable or rejected leaves the files open
(`filesOnly()`, `filesOnlyReached()`); a capability file that is malformed or does
not match the Descriptor is a `Refusal::Capability`.

### On a microcontroller: `files::DescriptorDiscovery`

The discovery both Qt transports run is `files::DescriptorDiscovery`
(`<integration/files/Discovery.hpp>`, module `files_client`), and a client with
no Qt and no heap runs it as it is. It builds each raw Resource request and takes
each reply; the link, its framing and its timing stay the application's. The
descriptor goes into a buffer the application gives (`useBuffer()`) or into
storage a hook hands out once the descriptor's size is known (`setStorage()`);
the 24-byte capability records are kept in the object; a `Listed` hook sees
every listed path.

```cpp
std::array<std::byte, 4096> descriptor{};
telemetry::integration::files::DescriptorDiscovery discovery;
discovery.useBuffer(descriptor);
discovery.resetSerial(session);          // or resetOptionalEncoded() over TCP
while (!discovery.complete()) {
    const auto built = discovery.request(tx);
    // send tx.first(built.written), receive one reply
    if (!discovery.accept(reply))
        return discovery.refusal();      // DescriptorSize: the buffer is too small
}
// discovery.descriptor(), capability(), batchCapability()
```

The profiles and refusals are the ones above. On a Cortex-M7 (GCC 13.2,
`-fno-exceptions -fno-rtti`) the discovery is about 3.4 KB of code at `-O2` and
3.2 KB at `-Os`, with a 200-216 byte frame, and it references no allocation or
exception support; `tests/files_discovery` holds both to budgets and runs it
against a real `DeviceServer` with the heap trapped.

## Order

- **With a TCP profile and the application's own files,** the table must begin
  with `profile.systemFiles()`: the same paths, in the same order. Otherwise the
  `Server` closes. `resource::filesystem(profile.systemFiles(), ...)` builds
  such a table:

  ```cpp
  const auto table = resource::filesystem(
      profile.systemFiles(),
      resource::file(telemetry::protocol::identity::path, identity),
      resource::file("/logs/events.csv", eventLog));
  ```

- **Then the identity,** by convention, and then the device's own files.
- **A plain `Server(table)`, or a serial link,** checks no order. Keep the same
  order anyway: the descriptor first, the SDK's other files next, the device's
  own files last.

## One request at a time, and the answers in order

A device answers every request, one after the other, in the order in which they came: of the files as of the
Encoded protocol, and across both. `DeviceServer` and `tcp::Server` do, and a loop on them keeps it by itself.
**A server of your own has to keep it too, also one that leaves a file to another task:** the next answer waits
until that one is out. For on a serial line a client since SDK 1.7.0 may send a small request while another is still at
work, a reading of Field `0xffffffff`, which no device has. When that one is answered first it takes the other
answer for lost and asks again, and an answer of a file, which has no number, would then be taken for the next piece.

## What a host may change

- **The eight protocol files.** `ConnectionSession::submitResource` refuses a
  WRITE or a SAVE to `descriptor.bin`, `values.bin`, `identity.bin`,
  `session.bin`, `read-many.bin`, `batch.bin`, `subscribe.bin` and `modbus.bin` with
  `ReadOnly`, before the request leaves. `ConnectionSession::protocolFile(path)` says whether a path is
  one of them, so a program can avoid offering such a write.
  - The identity changes only through `ConnectionSession::rename()`. It is
    written whole in one request, up to 292 bytes; a name that makes it longer
    than the device takes, by the limit in `batch.bin`, is refused before
    anything is sent.
  - A subscription is written only through `ConnectionSession::watch()`.
  - The session file is written only by the session's own connection steps.
- **Every other file** a host may write when its Stat says Writable, and keep
  across a restart (SAVE) when it says Savable. That includes the device's own
  files and an RPC mailbox.
- **What a file allows** comes from its provider's methods:
  - `size()` and `read()` make it Readable;
  - `write()` makes it Writable;
  - `save()` makes it Savable.

  A device that keeps written bytes at once still adds a `save()` that answers
  complete; a file without one keeps a write only until the device restarts.
- **How a host writes a file.** `files::FileWriter` writes a whole file from
  cursor 0, in pieces, with `final` on the last piece, then SAVE when the file
  is Savable. It writes exactly as many bytes as the file's Stat size, and
  stops with `SizeMismatch` otherwise: writing a file does not change its size.
- **How large a piece is.** At most the `chunkBytes` given to `start()`, 1024
  by default. A piece travels with a 16-byte header, and a request over the
  device's receive buffer closes the connection. The default piece is over the
  default buffer of a `DeviceServer`, `rxBytes` 512, so give the size: with both
  defaults a file longer than 496 bytes fails. A device with `batch.bin` says
  how large that is: the largest piece is its request limit + 32 (the Encoded
  frame's header, `protocol::encoded::headerBytes`) - 16
  (`resource::protocol::wire::writeRequestHeaderSize`), 496 bytes for a
  `DeviceServer` of the default 512.
- **A mailbox is not written that way.** An RPC client writes each request at
  its own length, and the mailbox's Stat size is that of its reply
  ([RpcMailboxV1.md](RpcMailboxV1.md)).

## The device's own files

- **Location.** Outside `/telemetry/`.
- **Valid path** (`resource::detail::validPath`):
  - at least two bytes, a leading `/` and no trailing `/`;
  - no empty, `.` or `..` component;
  - no byte below 0x20, no 0x7f, no `\`.

  An invalid path stops the program in `resource::file()`, or fails to compile
  when the table is `constexpr`.
- **Unique.** A path listed twice also stops the program, in the `FileSystem`
  constructor.
- **UTF-8.** The SDK does not check it, and every client decodes paths as UTF-8.
- **Flat names.** A path such as `/logs/2026/events.csv` is one name. The
  device has no folders. A client shows the slashes as folders and saves the
  file at that relative path under the device's folder.
- **Short names.** A LIST reply carries a path of up to 65533 bytes, but a local
  copy has to fit a file system.
- **Names a desktop can keep.** Avoid:
  - `< > : " | ? *`;
  - a component ending in a dot or a space;
  - the Windows device names `CON`, `PRN`, `AUX`, `NUL`, `COM1`-`COM9`,
    `LPT1`-`LPT9`.

  telemetry-ux rewrites such names when it saves a copy, so the local name no
  longer matches the device's.
- **Sizes.**
  - A file is at most 4 GiB - 1 bytes (`FileSize` is a `u32`).
  - One READ or WRITE carries at most 65535 bytes; a transport's buffers may
    carry fewer: see "How large a piece is" above.
  - A file whose size changes, such as a log that grows, is read to its end;
    its Stat size is a snapshot.

## Limits in one place

| What | Limit | Where |
|---|---|---|
| Paths a `ConnectionSession` keeps | 4096 | `DescriptorBootstrap::maxPaths`; telemetry-ux `DeviceFilesModel` too |
| Path bytes in a LIST reply | 65533 | `protocol/Wire.hpp` |
| Bytes in one operation | 65535 | `protocol/Wire.hpp` |
| File size | 2^32 - 1 | `resource/Types.hpp` |
| Descriptor | 64 bytes to 4 MiB | `Limits::maxDescriptorBytes` |
| Identity text | 64 bytes each; the file at most 276 written, 512 read | `IdentityWire.hpp` |
| Identity id | letters, digits, `.`, `_`, `-`; begins with a letter or a digit | `IdentityWire.hpp` |

## Related documents

- **The Resource protocol:**
  - [lib/resource/README.md](../lib/resource/README.md) - files, providers, paths;
  - [protocol/README.md](../lib/resource/protocol/README.md) - operations and replies.
- **The telemetry files:** [WireV3.md](WireV3.md),
  [v3/README.md](../lib/integration/telemetry/v3/README.md).
- **The TCP profiles and the identity:**
  [tcp/README.md](../lib/integration/tcp/README.md).
- **How a connection uses the files:**
  [QtConnectionSession.md](client/QtConnectionSession.md).
- **ReadMany, Mixed Batch and RPC:**
  [ReadManyEncoded.md](client/ReadManyEncoded.md),
  [MixedBatchEncoded.md](client/MixedBatchEncoded.md),
  [RpcMailboxV1.md](RpcMailboxV1.md), [RpcSessionsV1.md](RpcSessionsV1.md).
- **The checks:** [tests/device_files](../tests/device_files/README.md) -
  reading, writing and the session against real providers.
