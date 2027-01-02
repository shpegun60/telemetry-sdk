# Owned Qt connection

`Telemetry::qt_connection` is an optional host component. It requires Qt 6.12 LTS
Core/Network and uses one existing `WorkbenchModel`/`DynamicClient` FIFO. Portable
core/default SDK builds do not discover or link Qt. `qt_tcp_transport` separately
exports the carrier; `tcp_wire` exports stream framing without server/Model code.
The carrier, `TcpTransport`, is a `LinkTransport` over a `TcpLink` and the TCP
profile's `ProfileFramer`: the exchange rules live in `LinkTransport` and serve
any medium that supplies a `Link` and a `Framer`.

The device's files are read on the same queue: `filesSupported()` says whether
the connection can, and `submitResource()` makes the session a files client, so
`files::list`, `files::stat`, `files::read` and `files::FileReader` take it
directly. A `FileReader` submits its next piece from `poll()`, called from the
owner's loop, never from a completion: the Workbench refuses submissions while
one of its completions runs.

To retire a view while preserving the shared connection, call
`FileReader::stopAfterCurrent()` and retain the reader and sink until
`finished()`. It waits for the accepted request's normal reply or deadline,
then submits no further piece. A successful current Read can still reach the
sink; a final Read can finish `Complete`, and real failures keep their status.
`cancel()` cancels the accepted request while it still waits in the queue; one
already handed to the transport completes or times out, because withdrawing it
would leave its reply without a request. No connection goes into recovery
because of a cancel: `ConnectionSession::cancel(handle)` is false for a request
that was sent, and `FileReader::cancel()` and `FileWriter::cancel()` then let it
finish and submit nothing after it. Neither operation retries it.

### The device's identity

When the device lists `/telemetry/identity.bin` (`wire/IdentityWire.hpp`), the
session reads it once the connection is ready or files only. It is never a
condition of either.
- `identityState()` is:
  - `Absent`: not connected, or the device lists no such file or serves it
    empty (an `IdentityFile` never `set()`);
  - `Reading`: set before `ready()` or `filesOnly()` turns true, so a client that
    reacts to the connection already sees it being read;
  - `Known`: `deviceId()`, `deviceName()`, `deviceModel()` and `deviceFirmware()`
    hold it;
  - `Unreadable`: `identityProblem()` says why in English.
- `identityChanged()` announces each step, after the native work of the turn,
  never from inside a completion.
- The read goes through the session's own queue: Stat, then Read pieces. Each
  piece is submitted from the owner loop, like a `FileReader`'s.
- Disconnecting forgets the identity. A later connection reads it again, so a
  device renamed meanwhile shows its new name.
- Renaming the device:
  - `renamable()`: its identity is Known, its Stat says Writable, and no rename
    is running. `keepsName()`: its Stat says Savable, so a new name outlives a
    restart; without it the device keeps a name until it restarts. Both are
    known before a dialog opens; `identityChanged()` announces their changes.
  - `rename(name)` writes the whole identity file with the new name (the id,
    model and firmware as read) in one WRITE. After a clean WRITE it saves it
    with SAVE steps when `keepsName()`. Then it reads the file back - after
    every ending of the WRITE but a clean refusal, so an unclear answer is
    settled by the name the device serves.
  - `renameFinished(result, problem)` comes after `identityChanged()` has shown
    the name read back. `Renamed` means the file reads back with another name
    than before - a device may trim or shorten the one sent - and the device
    kept it; `RenamedUntilRestart` that it keeps names only until it restarts;
    `RenamedNotKept` that saving it failed or was not asked for; `NotRenamed`
    that it refused or serves the old name; `Unconfirmed` that the connection
    ended after the request was queued, or the name could not be read back.
    `problem` is empty for the first two, otherwise one plain clause.
  - `nameProblem()` says why a name cannot be used, before anything is sent;
    `maxNameBytes` is the UTF-8 limit, for a counter: 64, or fewer when the
    whole identity with such a name is longer than a request the device takes
    (`batch.bin` says how long one is). `rename()` also refuses the name the
    device already has.
- The SDK's own files are the protocol's: `descriptor.bin`, `values.bin`,
  `identity.bin`, `session.bin`, `read-many.bin`, `batch.bin`, `subscribe.bin`
  and `modbus.bin` under `/telemetry/`. A host's WRITE or SAVE to one through the session's file API
  (`submitResource`, which the `files::` requests and `FileWriter` use) is
  refused with `ReadOnly` before it leaves. The identity changes only through
  `rename()`. An RPC mailbox such as `/telemetry/rpc.bin` is written through the
  same API by its client. `protocolFile(path)` tells a program which files these
  are, so it does not offer such a write. The advanced `workbench()` seam reaches
  the same queue without this check. [Device file conventions](../DeviceFileConventions.md)
  lists every file.

### The device's Modbus map

When the device lists `/telemetry/modbus.bin` ([ModbusMap.md](../ModbusMap.md),
`wire/ModbusMapWire.hpp`), the session reads it once the connection is ready,
after the identity: its requests wait while the identity's are due or in
flight. A files-only connection has no descriptor to join the map to, so it
does not read it. The map is never a condition of the connection.
- `modbusMapState()` is:
  - `Absent`: not connected, files only, or the device lists no map or serves
    it empty;
  - `Reading`: set before `ready()` turns true;
  - `Known`: `modbusMap()` holds the file's bytes;
  - `Unreadable`: `modbusMapProblem()` says why in English - the file could not
    be read, `modbus_map::parse()` refused it (its size, magic, version,
    reserved bits, an entry, the order, the hash), its fingerprint is not the
    descriptor's, or an entry names a PackedId that is no Field of the
    descriptor.
- `modbusMap()` is empty unless Known. A program reads the header with
  `modbus_map::parse()` and each entry with `modbus_map::entryAt()`, and joins
  the entries to the descriptor for paths, types, units, ranges and defaults;
  the map repeats none of them.
- `modbusMapChanged()` announces each step, after the native work of the turn.
- Disconnecting forgets the map; a later connection reads it again.
- `modbus.bin` is a protocol file: a WRITE or SAVE to it is refused with
  `ReadOnly`.

### Held to the types of its device

A program that was built with the types of its device ([the page](../user/DeviceTypes.md)) has the description they were made
from, and every connection of every session begins with the device's description held against it. Nothing is called for that.
These names are new in 1.4.0 and [may still change](../ReleaseNotes.md#what-may-still-change).

- `deviceTypes()` ([qt/DeviceTypes.hpp](../../lib/integration/qt/DeviceTypes.hpp)) lists the program's sets, by name, each with its
  description and, in a Debug build, the project's file it came from. Without a set nothing is compared.
- `setTypes(name)` says which set the connections from now on are held to; `types()` is that name. A program with one set need not
  call it. With two or more, connecting is refused until it is said. `""` is none, on purpose. A name that is not there refuses too.
- The comparison comes with the description, before the session is admitted. Until then the device was asked for its list of files,
  its description and its capability files, and was given the session's number (`session.bin`).
- **Another description:** the device's identity is read, through the session itself, so that the refusal can name it. Meanwhile
  `connecting()` stays true, `ready()` and `filesOnly()` stay false, and every request is refused with `NotAdmitted`. Then the
  connection ends with one `stateChanged()`: `lastError()` has the words, `refusedDevice()` the device's name, model, firmware
  and whole description, and `otherDevice` when it is another product. A device that does not answer for its identity, or goes away, is
  refused all the same, without a name.
- **No description that can be read,** where a program without types would be connected files only: refused as well, with an empty
  description.
- `refusedDevice()` is empty again once the next connection is asked for. The session never connects again by itself; a program that does
  so after an error leaves it be while `refusedDevice()` has a value.
- A session that was lost with a write on its way is over once the refused device has gone through its opening, so another device can be
  connected next.

`descriptionChanges(was, is)` ([qt/DescriptionChanges.hpp](../../lib/integration/qt/DescriptionChanges.hpp)) says what is otherwise in a
description, for any two of them.

### Endpoints by path: `endpoint()`

A program that wants values and words, not codes, begins with
[Values by name in a Qt program](../user/QtByName.md): `read<T>(this, done)`, `write(this, value, done)` and
`call<T>(this, request, done)`, with one [`Answer<T>`](../../lib/integration/qt/Answer.hpp) for all of them.
They [may still change](../ReleaseNotes.md#what-may-still-change). They go through the calls below, which
stay as they are.

`endpoint(path)` resolves a Field, a Command or a Service once against this
connection: `group/.../name`, then `.member` and `[i]` for part of a Field.
Its calls go through the session's own queue, so nothing waits for `wake()`.
Values come and go in Qt's shapes ([qt/Values.hpp](../../lib/integration/qt/Values.hpp)):

| Device type | Read (`toVariant`) | Written from |
| --- | --- | --- |
| integer | `uint`, `int`, `qulonglong`, `qlonglong` | any whole number, or text: `"42"`, `"0x2A"` |
| float | `float`, `double` | any number, or text: `"1.5"` |
| bool | `bool` | `true`/`false`, `0`/`1`, or the same as text |
| enum | its name, or its number when unnamed | its name, or its number |
| struct | `QVariantMap` of every member | `QVariantMap` with every member, no other |
| array | `QVariantList` | `QVariantList` of exactly its length |

```cpp
const auto rate = session.endpoint("adc/Rate");
if (!rate)
    return report(rate.problem());      // No endpoint at path "adc/Rate"
QString problem;
rate.write("1000", [](const dynamic::DynamicResult& result) noexcept { /* ... */ }, 30000, &problem);
session.endpoint("adc/Config.Gain").read([](const dynamic::DynamicResult& result) noexcept {
    show(qt::toVariant(result.value));  // a member's value
});
session.endpoint("adc/Mode").write("Run", done);
session.endpoint("adc/Reset").call(done);                        // no request
session.endpoint("adc/Scale").call(QVariantMap{{"factor", 2}}, done);
```

- `read()` reads the Field. A member's path gives the member's value, and
  `toVariant(result.value)` turns it into Qt's shapes.
- `write()` writes a whole Field. `call()` calls a Command or a Service with its
  request; a Service's response is the result's value.
- Each write or call is a mutation, as an accepted batch with a write is: the
  published snapshot and drafts retire and `dataInvalidated()` follows.
- One change is out at a time. While a write or a call has not completed, a
  second one is refused with `Busy` and the problem "another change is still on
  its way"; ask again from its completion or a later turn. The Workbench's one
  phase and one response store are the reason. A read - `read()`, `readFieldValue()`,
  `readMany()`, a file request - is never refused for a change that is out.
- Every refusal before anything is sent says why through the optional
  `QString* problem`, `read()` included.
- Some writes and calls are refused before anything is sent. The status is
  `InvalidArgument`, or `ReadOnly` for a read-only Field, and the optional
  `QString* problem` says why in English:
  - a Command written or a Field called;
  - a member written;
  - a value that does not fit, for example `200 is outside -128 to 127`,
    `"Fly" is not one of Idle, Run`, `member mode is missing` or
    `2 values for an array of 3`.
- An `Endpoint` belongs to the connection it was resolved on. On the next
  connection it is refused with `NotAdmitted` and asks to be resolved again.

### Device-pushed values: `watch()`

When the device lists `/telemetry/subscribe.bin`
([DevicePushedValues.md](../DevicePushedValues.md)), the session reads its
capability as the connection becomes ready; `pushSupported()` turns true a
moment after `ready()`, with `admissionChanged()`, and `pushCapability()` holds
it. A device without the file, or with one this side cannot read, is polled as
before. `pushProblem()` says why in words, and `admissionChanged()` comes when that is known: "the device pushes values in a
form that this program does not know: build it with a newer SDK" is a device built with a later version. Show it where values stay
away; a program that only waits for `pushSupported()` would wait for ever.

Watch the Fields by their paths, and each push arrives decoded:

```cpp
using Options = qt::ConnectionSession::WatchOptions;
const QStringList paths{"adc/Ua", "adc/Ub", "adc/Mode"};
QString problem;
if (!session.watch(paths, Options::every(100),
                   [paths](const read_many::WatchValues& values, qint64 arrivalNs) {
                       for (const auto& item : values) {
                           if (!item.hasValue())
                               continue; // the device could not read it
                           // item.index is the position of the Field's path
                           if (const auto volts = item.value.get<float>())
                               show(paths[item.index], volts.value);
                       }
                   },
                   &problem))
    qWarning() << "Cannot watch:" << problem;
```

- Each path is a number, a bool or an enum: a Field of its own, a member of a struct
  (`adc/Config.Gain`) or an element of an array (`scope/Samples[3]`), named once. A
  misspelt path, a Command, a whole struct or array is refused
  before anything is sent, and `problem` names the path: `No endpoint at path
  "adc/Uc"`, `"adc/Config" is not pushed: watch() takes a number, a bool or an enum,
  a Field of its own or within one`. A device built before SDK 1.8.0 pushes whole Fields only,
  and there a member is refused in the same way.
- `values` holds all of them each period with `Options::every(ms)`, only those
  that changed with `Options::changed(ms)`, and all of them again each heartbeat, 1 s at the least
  (`changed(ms, heartbeatMs)`). So a value whose push was lost is right again after one heartbeat, or the next when that is lost, too. A
  device built before sends an empty heartbeat instead, `values.heartbeat`, and there an old value
  stands until it changes again; `values.missed` says that a push was lost. Each
  value comes, in the order of the paths, with its path's position, the device's status
  (`item.status`) and its value as a `DynamicValueView`: `get<float>()`,
  `get<std::uint32_t>()`, `enumName()`. `values.missed` counts the pushes
  lost since the last, and `values.deviceMs` is the device's own clock as it read them, 0 from
  a device built before: two pushes are so far apart, whatever the way to this computer took. May still
  change. The values borrow the push for the call.

`watch(ids, options, callback)` is the same by the Fields' ids, with each push
as ReadMany items, as the Watchlist uses it:

```cpp
const std::array<std::uint32_t, 2> ids{voltageId, currentId};
session.watch(ids, Options::every(100),
              [](const encoded::PushEvent& push, qint64 arrivalNs) {
                  for (const auto item : push.items) { /* id, status, payload */ }
              });
```

Both work the same way:

- The session writes `subscribe.bin`, renews it at half the lease (10 s by
  default, at least 3 s) and ends it with `stopWatching()`, another `watch()` or
  the connection. One watch at a time.
- Parts of one Field are of one reading, wherever they stand among the paths.
- A long list goes out in pieces, 300 values in four to eight requests, and is then agreed: the pushes have no names,
  but prove that they are of this list. When the device has forgotten it, or sends another, the
  session writes it again by itself.
- Each push reaches the callback on the owner thread: its Fields as ReadMany
  items (borrowing the frame for the call), the pushes missed since the last,
  whether it was a heartbeat, and when its last byte arrived. Pushes never pass
  through the request queue, so they cannot complete, delay or reorder a request.
- `watch()` returns false, with nothing sent and a watch already running left as
  it is, for a watch the capability does not take: no Field, more than its
  `maxItems` (or `maxWatchedItems`, 1024), a Field twice, a mode it does not
  offer, a period, heartbeat or lease outside it, more bytes than its largest push holds, or a part
  of an array larger than it cuts. How many values fit, `listCapability()` says with
  `lists::mostPushBytes()`; it is empty for a device built before. The optional last argument,
  `QString* problem`, says which in English, as a clause that fits after a
  colon: `a period of 5 ms: the device's shortest is 10 ms`.
- `watchState()` is `Starting` until the device takes it, then `Running`;
  `Refused` with `watchProblem()` when the device refuses it (a Field that is not
  a scalar) or the write cannot be sent; `Off` after `stopWatching()` or the
  connection's end. `watchChanged()` announces each change.
- A `watch()` that replaces another first stops it and starts once the stop is
  answered: every push of the old subscription is before that answer on the
  stream, so none reaches the new callback.
- A push this session did not ask for - another session's, or one a device
  sends on its own with no watch behind it (SUB-2) - is not dropped: it goes to
  `setUnsolicitedPushCallback(callback)` with its session, its sequence and its
  Fields as ReadMany items with their ids, borrowing the frame for the call, and
  `unsolicitedPushes()` counts it on this connection (`unsolicitedPushed()`
  announces each). So it is with a device built before SDK 1.8.0; a push of a list names nothing, only who
  wrote the list can read it, and it is passed over. A push that is not well formed goes nowhere, and the last
  pushes of a watch just stopped, sent before the device took the stop, are
  still its own:

```cpp
session.setUnsolicitedPushCallback([](const ConnectionSession::UnsolicitedPush& push, qint64) {
    for (const auto item : push.items) { /* item.id, item.status, item.payload */ }
});
```
- `subscribe.bin` is one of the protocol's files: `submitResource` refuses a
  host's own WRITE to it.

### An answer that the serial line lost

A cable of some metres beside a drive loses a byte now and then, and with it a whole
frame. The session finds that out and asks again by itself; a program sees a value that
came some hundred milliseconds late, and nothing else.

- **When an answer is late it is asked after first.** The time for that follows from the
  bytes and the baud rate: 0.3 s for a ReadMany of 32 values at 115,200 baud, 0.9 at
  9,600. Then a probe goes out, a reading of a Field that no device has, 76 bytes both
  ways. A device answers one request at a time and in order. So when the awaited answer
  comes first it was only late, and it is taken; when the probe's comes first the awaited
  one is lost for certain, and only then it is asked for again. A getter that takes two
  seconds runs once.
- **Asked again, twice at most:** a Field, ReadMany, a Batch that only reads, the list,
  the sizes and the pieces of files - so the identity and the Modbus map too - and the
  write of a subscription or of a piece of its list, which the same write only renews.
- **Sent once, whatever happens:** a write, a Command, a Service, a Batch with one of
  them in it, a piece written to a file, SAVE, a new name. When its answer is lost the
  outcome is not known and the connection ends, as ever.
- **Reading may take something away.** A getter that hands out the next event of a queue, or
  clears a counter as it is read, runs again when its answer was lost, and the first event
  is gone; only `lostAnswers()` tells. Give what must not get lost a number of its own, or
  a Command that confirms it.
- **A device that answers nothing** is given up 10 s after the first doubt, pushes or
  none, and a getter that takes longer than that ends the connection, too.
- **A limit of your own is waited for:** give a reading whose getter takes 15 s a limit of
  20 s, and it ends well. Any limit but the 30 s that stand there when you name none is
  your own, `maxTimeoutMs` as well; one exchange takes 30 s at the most, as ever. It is the
  limit of the whole, probes and repeats in it. One that is over before the first doubt is
  as it was: the reading ends with `Timeout` and the connection with it.
- **Lost three times,** the connection ends, and `lastError()` says that the line is to
  blame and not the device: "The line on COM6 loses answers: a value was asked for three times
  and did not arrive. A shorter or a shielded cable helps, or a lower baud rate."
- While the device is still being found out, and on a connection for files only, nothing
  is asked again. Over TCP nothing is either: it repeats by itself what it lost.

What is repaired is hidden, so it is counted:

```cpp
connect(&device, &ConnectionSession::answerLost, this, [&] {
    say(tr("%1 answers lost on the line, the last at %2")
            .arg(device.lostAnswers()).arg(device.lastLostAnswer().toString("hh:mm")));
});
```

One in an hour is nothing. Several in a minute are a cable that is too long or not
shielded, or a baud rate too high for it. The count is of this connection, and stays to be
read until the next one begins. It [may still change](../ReleaseNotes.md#what-may-still-change).

What it comes to, one byte in 100,000 damaged: no connection ends where one in nine
seconds did ([the table](../../tests/wire_cost/table.md)).

### Files only

A device whose file list is read correctly but which offers no usable descriptor
still connects, for its files. `filesOnly()` is then true, `ready()` false, and
every telemetry request is refused; `filesSupported()` is true and the file API
works as above, on a queue of its own that is admitted without a descriptor and
carries only Resource requests. `limitation()` says why:

| Limitation | When |
|---|---|
| `NoDescriptor` | The list has no `/telemetry/descriptor.bin`. |
| `DescriptorUnreadable` | The device refused to stat or read it. |
| `DescriptorSize` | Its size is outside what a client accepts; `refusedDescriptorSize()` has it. |
| `DescriptorRejected` | It was read whole, but the descriptor parser or admission refused it. |
| `Capability` | A ReadMany, Batch or session file is missing, malformed or does not match. |

`limitationText()` describes the files-only limitation; `lastError()` is cleared
on successful files-only admission and reports connection failures instead.
`discoveredPaths()` keeps the first 4096 paths the device listed, until the next
connection, so a program can name a likely typo in the descriptor's name. A device whose
replies do not follow the protocol is still a plain failure: no files, no
limitation. A files-only connection never asks for same-peer recovery; it
holds no session to recover, so a new connection is all a later one needs: a
request lost after it was sent (a timeout shorter than the device's answer) ends
the connection, `lastError()` says so, and the program connects again. What
a lost WRITE or SAVE did to a file is not known either way.

```cpp
#include <integration/qt/ConnectionSession.hpp>
telemetry::integration::qt::ConnectionSession device;
device.connectTcpReference("127.0.0.1", 5577);
// readiness and errors arrive through stateChanged; the Qt owner loop progresses
// native work automatically. No additional application pump is needed.
```

A slot of `stateChanged` may submit requests as `ready()` turns true: they are
accepted and sent by the next pass. A slot of `progressed`, and a completion
callback, is inside a pass: a request submitted there is refused with `Busy`
and asked again on a later turn. A completion callback may also run a nested
event loop, delete the session or call `disconnect()`; a connection that fails
meanwhile ends when the callback returns, with its error in `lastError()`.

**A loop of your own must not sleep.** `app.exec()` wakes up for every answer. A program
that turns the loop itself, `processEvents()` and then `msleep(1)`, lets each answer lie
until it wakes, up to 15 ms on Windows, and pays for it with every exchange: 22 values
over 115,200 baud took 39 ms with a loop that never slept and 63 with one that did
([the measurement](../ReadCost.md#what-the-load-run-said-about-the-10-ms)). Use `exec()`,
a `QEventLoop`, or the signals.

### Another medium: `connectTransport()`

`connectTcpReference()` makes a `TcpTransport` and gives it to `connectTransport()`,
which takes any `SessionTransport` given where it connects. A serial port is the
other (`qt_serial_transport`, Qt SerialPort and COBS):

```cpp
#include <integration/qt/SerialTransport.hpp>
auto serial = std::make_unique<telemetry::integration::qt::SerialTransport>();
serial->setTarget("COM6", 115200);
device.connectTransport(std::move(serial));
```

The session reads the descriptor, admits the device and works the same over it.
Only TCP reaches a device whose descriptor it cannot use, for its files alone. A
session that must be recovered after a lost connection is recovered only with the
same target: `target()` names it, `"tcp:10.0.0.5:5577"`, `"serial:COM6"`.
`giveUpRecovery()` lets the next one be to any device: call it when a person connects, whatever to, and
not from code that tries again by itself, which should look for the device that went. A pulled cable
mostly takes a request along, so without it the window waits for the first device until the program is started
again. Nothing is lost by it that was not lost before: every outcome was told as the connection ended, a write
without an answer as `OutcomeUnknown`; nothing of the first device reaches the next, and nothing is sent again. What the
write did, only reading that device tells. [May still change](../ReleaseNotes.md#what-may-still-change).

For ready-made views, install Telemetry UX's `qt_connection` component, create
`telemetry::ux::QtConnectionBinding{&device}` and call `createProvider()` for each
panel. See UX `examples/qt_connection` for two actual QML panels. Each panel owns
selection, draft and snapshots; execution/transport/session remain shared.

## Named profile and lifecycle

`connectTcpReference` explicitly selects the maintained exclusive single-client
Resource-bootstrap + Encoded TCP reference server contract. It does not infer a
protocol, authentication, authorization or remote cleanup guarantee from a host
name. Use this profile only with a matching trusted server. TLS/access control is
an application responsibility; TCP socket closure proves local release only.

The Session owns the Qt TCP carrier, Descriptor bytes/indexes, one Workbench,
request/reply storage and owner-loop timer. `ConnectionStorage` factors that owned
state and guarded handoff/deadline-ordered reply processing for existing hosts;
its advanced factory does not create a second execution owner. Inspector uses
this same implementation instead of a private TCP driver.

The session runs only when there is work. Each of these queues one `process()`
on the owner loop's next turn, coalesced:

- every request the session accepts - a file request, `readMany`,
  `readFieldValue`, `batch` - and `rename()`;
- a `cancel()` that cancelled something, so its callback reports `Cancelled` on
  the next turn;
- `wake()`, for a request submitted past the session (below);
- the transport handing a packet over, and a reply arriving;
- the connection becoming ready or files only, which starts the identity read
  and, on a ready one, the Modbus map's;
- a pass that settled a reply or completed a request. A request queued behind
  it is then sent on the next turn, and since `DeviceClient::process()`
  completes one request per call, a run of cancelled or timed-out requests
  completes on consecutive turns.

No call advances `process()` synchronously. A pass that moves nothing queues
nothing, so a session waiting for a reply never spins.

A backstop timer runs a pass every 100 ms while anything is pending - a request
queued or on its way, an identity or Modbus map step due or in flight, a
rename running -
because request deadlines are checked only in a pass: a request that times out
completes within about 100 ms of its deadline. Idle, the session keeps only a
1 s heartbeat that checks whether a request was queued past it without
`wake()`, and runs a pass only if one was. Until 15 November 2026 a 5 ms timer
ran a pass whatever there was to do. On Windows, where such a timer fires about
every 15.6 ms, each file request had waited for two ticks - a listing of 4096
files took over a minute - and each ReadMany, FieldRead or Batch for one
(`tests/qt_read_many/Session.cpp` times 64 chained exchanges: under 10 ms where
the tick made it over 320 ms).

`progressed()` is published only by a pass that wrote a packet, settled a reply
or completed a request, and on an error or retirement. An idle session publishes
nothing, so `progressed()` is not a clock: a view that refreshes on a period
needs a timer of its own.

Requests the Workbench accepts directly - a Configurator's refresh or apply,
submitted through `workbench()` or `storage()` past the session - are invisible
to it: call `wake()` after each one. Without it such a request is written only
when the idle heartbeat finds it, up to a second later; the heartbeat is a
safety net, not a contract.

All calls and storage access belong to the creating Qt thread. `workbench()` is
an advanced borrowing seam, available only while ready. Consumer UI code normally
uses a provider. Borrowed pointers/views cannot outlive their admission/storage.
`storage()` can retain a closed generation, not make stale metadata usable.

- `disconnect()` revokes transmission and closes/drains local work. It can reconnect.
- `close()` does the same and permanently prevents new admission.
- A device serves one program at a time and closes a second connection at once. `lastError()` then says "Another
  program is using this device, it seems: ..." and what to do. It says so for every TCP connection that was
  accepted and closed before a single byte came back. A device that restarts just then, one that still holds an
  earlier connection, and a port of something else look the same from here, so the words name them too. After any
  answer the connection's own reason stands. A serial line has no such case.
- No operation is replayed automatically, including after `OutcomeUnknown`.
- Before handoff, cancelled queued/offered mutations remain `Cancelled`.
- After authorized handoff without a known result, mutation facts retain
  `OutcomeUnknown`; session invalidation does not erase possible execution.
- Complete correlated replies owned before EOF are processed before retirement,
  with the original absolute deadline. Receipt after deadline cannot become `Ok`.
- Same-host/port reconnect after an uncertain operation must also match the
  numerical peer address and finish a new complete validated Resource transcript.
  Under this named exclusive server profile that transcript proves old native
  work was superseded. A different peer cannot discharge the old obligation.
- Session numbers never wrap or repeat in one owner; exhaustion requires a new
  application lifecycle. There is no automatic migration between unrelated peers.

`aboutToRetire` detaches presentation before native close; `progressed` publishes
owned completion slots only after the native callback stack returns. UI adapters
survive panel removal and retain accepted operations until drain. Disconnect or
removal from ordinary Qt publication callbacks is supported, including model
reset. Custom native callbacks must use `deleteLater()` rather than destroying
the connection in the native stack. A storage factory must return fresh unparsed
storage and must not start or admit a second client.

The initial convenience profile is TCP only. The separate existing SerialPort
carrier remains available; this API does not claim that a read-only UART bootstrap
can prove recovery of an earlier mutation. Arbitrary profiles, physical DMA,
concurrent native producers, configurable embedded storage and remote exactly-once
execution are outside this host convenience component.

## Optional scalar ReadMany

The same connection can discover the optional ReadMany profile. A server with
neither `/telemetry/session.bin` nor `/telemetry/read-many.bin` remains usable
for ordinary endpoint operations; `readManySupported()` is false. A partial
profile, malformed capability, wrong session or wrong Descriptor fingerprint
fails admission. It is never silently replaced with Individual reads.

```cpp
const std::array<std::uint32_t, 3> ids{voltageId, currentId, powerId};
const auto submitted = device.readMany(ids,
    [](const telemetry::integration::read_many::ReadManyResult& result) noexcept {
        // Check result.operation and each item's status. Copy/format any value
        // here: the DynamicValueViews are borrowed only during this callback.
    });
if (!submitted) {
    // QueueFull, Unsupported, NotAdmitted, RecoveryRequired, etc. are immediate.
}
```

`readManyCapability()` returns an optional copied capability for the current
admission; reacquire it after reconnect. One request accepts at most its item
limit (at most 32) distinct scalar/enum Fields of 1, 2, 4 or 8 wire bytes. Larger
watchlists belong to a host scheduler that submits sequential chunks with one
pending chunk, skips excess timer ticks and treats Stop as drain, not replay.
Chunks are independent observations, not an atomic application snapshot.

`readFieldValue(id, callback, timeoutMs)` explicitly selects an Individual read
through the same FIFO. Both methods preserve the selected Field snapshot and
editor; neither selects a Field or creates another client. `busy()` reports
pending native work. Guards return Closed before RecoveryRequired before
NotAdmitted without calling `process()`. Accepted callbacks retain their
generation's owned storage through disconnect/drain. Native callbacks must not
publish Qt model changes directly; consume copied results after `progressed`.

How long a request waits is its own `timeoutMs` (30 000 ms unless given): the
exchange that carries it waits for the reply that long, so a Service or a SAVE
step that takes 20 s is not cut at the transport's exchange timeout. The request
ends `Timeout` at its limit; the transport then gives the exchange up 250 ms
later, if it has not already ended. The connection ends with a request that was not
answered; over serial `lastError()` then says that the device on this port stopped
answering. `setExchangeTimeout(ms)` bounds only the
exchanges that carry no request (the discovery's); zero, the default, leaves it
to the transport - 10 s over TCP, and over serial the airtime of the frame at
the line's baud rate. A packet the medium can never carry - over serial, a body
or an expected reply larger than the 2048-byte frame - is not sent and does not
wait: its request ends `Unsupported` at once and the ones behind it go on; the completion
carries a status only, so the words are `SerialTransport::refusal()`'s. The session opens a serial device of the older epoch
profile (one that chooses its own session and lists no `session.bin`) as files
only, saying that it does not open that profile.

For an owned native server, the optional helper removes bootstrap boilerplate:

```cpp
#include <integration/tcp/Server.hpp>
telemetry::integration::tcp::ReadManyProfile profile{descriptorBytes, fingerprint};
telemetry::integration::tcp::Server server{model, workspace, profile, rx, tx};
```

`rx` of 162 bytes and `tx` of 546 hold the largest ReadMany; for smaller ones the
profile takes the item, request and reply limits it announces after `fingerprint`.

Create one noncopyable profile per accepted physical connection, before its
Server, and destroy it after that Server and transport leases retire. It borrows
the stable Descriptor and owns the Resource provider table and canonical TRM1.
The named optional handshake uses existing Resource operations:

1. LIST discovers Descriptor plus both optional files; Descriptor is read first.
2. STAT verifies a four-byte writable session control file. WRITE starts at
   cursor zero with exactly four little-endian bytes, a nonzero host-selected
   session and `final=true`. Its complete ACK must consume four bytes and return
   cursor four. This changes only connection admission; it invokes no Model
   setter, Command, Service or getter.
3. STAT/READ fetch the 24-byte TRM1 from cursor zero. Its session must echo the
   requested monotonic Session ID, and its fingerprint must match Descriptor.
4. The first Encoded request freezes the bound profile. All later attempts to
   bind again are rejected, including the same ID. STAT and reads cannot rebind.

Resource cursors keep their ordinary meaning; no nonzero initial READ cursor is
used as a session token. `TcpTransport::open(Opening::descriptorOnly())` keeps the
Descriptor-only behavior; `open(Opening::encoded(requestedSession))` selects this
optional discovery. `ConnectionSession` supplies the session itself.
The existing `Server` constructor taking a file table remains legacy operations
1–4. TRM1 does not authorize Mixed Batch; TBM1 is admitted independently as below.

## Optional Mixed Batch

`batchSupported()` and `batchCapability()` describe a separately discovered
`/telemetry/batch.bin` TBM1. The same Resource session WRITE binds TRM1 and TBM1;
each present capability must be canonical and match the requested session and
Descriptor fingerprint. A ReadMany-only or legacy peer remains usable and
returns `Unsupported` for Batch, without fan-out or probing any endpoint.

```cpp
using Session = telemetry::integration::qt::ConnectionSession;
namespace cl = telemetry::client;
const std::array<Session::BatchRequest, 3> requests{{
    {cl::Operation::FieldWrite, configId, canonicalConfig},
    {cl::Operation::Command, setModeId, canonicalArguments},
    {cl::Operation::FieldRead, powerId, {}}
}};
const auto submitted = device.batch(requests,
    [](const telemetry::integration::batch::BatchResult& result) noexcept {
        // Check outer operation, then each independent item operation/valueStatus.
        // Copy payloads while here; DynamicValueViews end with this callback.
    });
```

There are 1–32 ordered items; repeated endpoint IDs are allowed. FieldWrite,
Command and Service payloads use the admitted runtime request type. The existing
Batch client validates all contracts and canonical request DTOs before enqueue,
and the complete response before publishing any runtime value view. Command
`Accepted` remains distinct from `Executed`. Endpoint failures are independent;
this operation provides neither rollback nor an atomic application snapshot.

Request spans are borrowed until `batch()` returns. A bounded 4096-byte host
scratch is copied into the same FIFO before return; a larger encoded body is
rejected. Replies remain within the capability, 65535-byte wire limit and owned
transport buffers. `HostWorkbench` explicitly selects 1536 callback bytes for
the copied 32-item binding and small host callable; portable defaults are intact.

Use a matching SDK/UX pair for this optional Qt integration. Native adapters
that explicitly instantiate `WorkbenchModel`/`WorkbenchView` must use this host
callback budget too; older UX adapters hard-code 768 bytes and are not compatible
with the 1536-byte host type. Applications using `ConnectionSession` and the
matching `QtConnectionBinding::createProvider()` do not manage this budget.

A rejected submission preserves editor, snapshot and pending state. An accepted
mutating Batch retires the owner's old snapshots/editor under the same native
publication guard. `dataInvalidated()` then lets sibling presentation views
retire their caches; it does not revoke schema/session admission. UI hosts apply
their shared mutation permission before submission. The SDK's explicit call is
authorization; `ConnectionStorage::mutationAuthorized` is transport handoff
evidence used for recovery, not a permission flag. A Batch of FieldReads only
is not a mutation: it sets no handoff evidence, retires no snapshot and raises
no `dataInvalidated()`, and a lost reply after its handoff is cancelled or
times out as a read, with recovery still required.

Callbacks run on the owner thread, storing owned results for `progressed()`.
Disconnect/close preserves native outcomes, including `OutcomeUnknown` after an
uncertain mutating handoff. Reconnect never replays a Batch. Closed precedes
RecoveryRequired, which precedes NotAdmitted; gates do not call `process()`.
Callable ownership and `dataInvalidated` reentries defer close/drain until native
submission publication has finished.

`WorkbenchModel::copyDraft(output)` and `WorkbenchView::copyDraft(output)` capture
the current canonical editor bytes without consuming/rearming its writer or
changing dirty state. Exact NaN payloads and signed zero are retained. Void
captures zero bytes; capacity, alias, stale and invalid-payload refusals leave
the destination/editor unchanged.

For the matching native server, explicitly select `tcp_encoded_profile`:

```cpp
#include <integration/tcp/EncodedProfile.hpp>
#include <integration/tcp/Server.hpp>
// The largest Batch bodies the host may send and ask for: here rx and tx are
// 2048 bytes each, less the frame's header.
constexpr std::uint16_t body = 2048 - telemetry::protocol::encoded::headerBytes;
telemetry::integration::tcp::EncodedProfile profile{descriptorBytes, fingerprint, 32, body, body};
telemetry::integration::tcp::Server server{model, workspace, profile, rx, tx};
```

It shares the existing one-time Resource session provider with ReadMany and adds
the TBM1 file and Batch dispatch route. The old `ReadManyProfile` constructor
keeps its ReadMany-only behavior and no Batch dispatcher link root. See the
[installed Qt Batch tests](../../tests/qt_batch/README.md). RPC and UART bootstrap
are not extended by this optional TCP profile.

## Validation boundary

Installed downstream tests use two QML panels, real loopback TCP, queued/offered/
prepared/executed cancellation, sibling freshness, removed panels, owned outcomes
and explicit fresh admission without replay. The maintained Inspector TCP suite
runs against the extracted owner too. These are host checks, not MCU/DMA tests.
