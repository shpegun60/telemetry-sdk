# Device-pushed values

A client that polls pays for every value with a request and the wait for its reply
([ReadCost.md](ReadCost.md)). Here the host says once which values it wants, and the
device sends them by itself, at a rate or when they change. It is a capability: a device
without it goes on answering polls, and a client that never asks for it sees nothing new.

Since SDK 1.8.0 the values come without their names. Host and device agree on a list once,
and from then on a push holds the values of that list and a stamp that proves it. 300 `f32`
are one push of 1,247 bytes on a serial line, 9.2 times a second at 115,200 baud. With their
names 167 of them were a push and the rest was read, 2.5 times a second
([counted](../tests/wire_cost/table.md), and [measured on a board](../examples/nucleo_h7s3l8/measure/Lists.md)).
**May still change.**

**Build the program first, then the firmware.** A device built with SDK 1.8.0 does not push to a program
built before: its `watch()` is refused, and it has to ask for each value; a page that is served by the device comes with it. The other way round all
goes on: a device built before pushes to every program, as it did ([the form before](#the-form-before-sdk-180)).

## In a program

On the device one option of its `DeviceServer`, and nothing in its loop:

```cpp
tcp::DeviceServer<model, {.files = 1, .pushFields = 300, .pushBytes = 2048}> server{...};
```

In a Qt program the paths and a callback
([QtConnectionSession.md](client/QtConnectionSession.md#device-pushed-values-watch)):

```cpp
session.watch({"adc/Ua", "scope/Frame.Samples[3]"}, WatchOptions::every(100), show);
```

A path may name a Field, a member of a struct or an element of an array. Those of one Field are of
one reading, wherever they stand among the paths.

## The list: `/telemetry/subscribe.bin`

A device that pushes lists this protocol file ([DeviceFileConventions.md](DeviceFileConventions.md)).
Everything in it is little-endian; [ListWire.hpp](../lib/wire/ListWire.hpp) is the code of it, for
both sides.

**Read**, it says what the device offers, in 28 bytes:

| At | | |
| ---: | --- | --- |
| 0 | `u32` | `TSB2` |
| 4 | `u8` | how many lists there may be at once: 1 |
| 5 | `u8` | bit 0: every period, which each device does; bit 1: what changed |
| 6 | `u16` | how many items a list may have |
| 8 | `u32` | the shortest period, ms |
| 12 | `u32`, `u32` | the shortest and the longest lease, ms |
| 20 | `u16` | the largest push, its header in it |
| 22 | `u16` | the longest piece of a list in one write |
| 24 | `u32` | the largest Field of which a part may be asked for |

A host passes over what it does not know here: a mode without a name, which it never asks for, and bytes behind the
28. So a device made later may offer more and is still used for the rest.

**Written**, it is a list: 20 bytes and 12 for each item.

| At | | |
| ---: | --- | --- |
| 0 | `u32` | `TSB2` |
| 4 | `u8` | which list: 0, and another is refused |
| 5 | `u8` | 0 the end of it, 1 every period, 2 what changed |
| 6 | `u16` | how many items |
| 8 | `u32` | the period |
| 12 | `u32` | the heartbeat, of what changed: at least the period |
| 16 | `u32` | the lease |
| 20 | 3 × `u32` each | the PackedId of a Field, the first byte of its value, and how many |

- An item is some bytes of a Field's value as it is encoded. Both ends are where a value of its type
  begins, so a whole Field, a member, an element, or several of them in a row; half a number is refused.
- A list longer than one write goes in pieces of whole items, each at its place in the file, the last
  one final. A piece may come twice, for its answer can be lost. The device judges the whole at the end:
  it runs, or it is refused. The list that stood there before is gone with the first piece that is taken; a head that
  is refused, for its period or its lease, leaves it running.
- Parts that stand side by side in the list are of one reading of their Field. Two that do not are of two, so a host that
  writes its own list puts those of one Field together; the SDK's do.
- **The lease** is 12 bytes: `TSB2`, 0, 4, two zeros, and the CRC-32 of the list
  alone. A device that does not hold that very list refuses, and the host writes it again. A serial line gives
  no sign that its host has gone, so the lease is not optional; a host renews at half of it.
- A list belongs to the session that wrote it and ends with it. There is one; more may come later without a break, with the
  number of each in the upper half of its pieces' cursor.
- On a serial link a host that lists the files from the start may be the next one, which must not meet the
  pushes of the one before. A `DeviceServer` holds them back after such a list until a request of the session
  comes, or for about a second after the last file request; those left out count in the sequence.

## The push

A TEQ1 frame ([WireV3.md](WireV3.md#request-and-reply-frames-teq1-v1)) with flags 2, operation 8, the
session, and in `requestId` the sequence of its list: 1, 2, 3 and so on. Everything else of the header is zero.
Then:

| At | | |
| ---: | --- | --- |
| 32 | `u32` | the stamp |
| 36 | `u32` | the device's milliseconds as it read the values |
| 40 | `u8` | bits 4 to 7 which list, 0; bit 1, not every item is there; bit 0, not every one is well |
| 41 | | with bit 1: a bit for each item of the list, 1 where it is there |
| | | with bit 0: two bits for each item that is there: 0 well, 1 unavailable, 2 not read |
| | | the items that are there, in the order of the list, each at its full width, zeros where it is not well |

- **Every period** each push has all of them. **What changed** has the items whose bytes or state are
  others than in the last push, and nothing goes out when there is none. A heartbeat's time after the last push that had
  all of them all come again, whatever else went on changing. So what was lost with a push stands old for one heartbeat at the
  most, and for one more with each push of all that is lost, too; `missed` says at once that something was.
- A gap in the sequence tells of pushes that were lost, or for which the line had no time.
- A list of one item has no bit for it: it is there, or there is no push.
- The fourth state, 3, has no name yet. A host takes it as not read, for that one item; the others come.
- Bits 2 and 3 of byte 40 are 0. A later version may give them a meaning, and then a device sets one only in the pushes of a
  host that asked for it: one that does not know it cannot tell where the values stand, and takes nothing of such a push.

**The stamp is a CRC-32** that begins with the session, the number of the list and its items, as each side holds
them itself, and goes on over the whole push but the stamp. So it is right only when both hold the same list and no
byte has changed on the way. A host takes a push when session, stamp and its exact length agree, and shows nothing
of it otherwise. That is more than the line's own CRC-16 gives: of 16 million frames damaged on purpose, in six ways,
33 passed that one, and none the stamp. And in thirty million pushes, while lists changed, pieces were lost
and devices restarted, no value came under another's name ([tests/lists](../tests/lists/README.md)).

## The device's part

[BasicListEndpoint](../lib/integration/encoded/ListEndpoint.hpp) serves the file and makes the pushes; a
`DeviceServer` has one built in, and its loop is the one [its page](../lib/integration/tcp/README.md) shows. Three options:

| Option | What it says | RAM |
| --- | --- | ---: |
| `pushFields` | how many items a list may have; 0, and the device pushes nothing | 12.5 bytes each |
| `pushBytes` | the largest push: 41 bytes, the values, and two to three bits for each. 546 when it is not given, which are 118 `float` | as many |
| `partBytes` | the largest Field of which a part may be asked for, when it is larger than `txBytes`; less than 64 KiB | as many; 0 otherwise |

- A push that falls due while the transmitter is busy waits until it is free and is made then, of the values as they are
  at that moment. Nothing is queued. Busy for a whole period more, it gives its place to the next one.
- To cut a part out of a Field the device needs the whole of it somewhere. That is the buffer of the replies, which is
  free then; only an array larger than that needs `partBytes`, 4,096 for the elements of a `float[1024]`. A loop of your own around a
  `BasicListEndpoint` gives it a buffer that nothing waits in while it calls `pump()`.
- Nothing of a value is kept. *What changed* compares a CRC-32 of each item, which finds every change within four bytes, and a
  longer one but for once in four thousand million; the heartbeat sends that one too.
- A list with more bytes than a push holds is refused when it is written, and the host says so before it sends it.

## The host's part

`qt::ConnectionSession` does all of it. A C++ host without Qt has
[BasicListSubscriber](../lib/integration/encoded/ListSubscriber.hpp) (component `files_client`, no allocation): it
holds the list, hands out the writes one after the other, and takes the pushes. With a static client its items come from the Model,
`{idOf<model, "adc/Ua">(), 0, 4}`; with a description that was read from the device,
[read_many::BasicWatchPaths](../lib/integration/read_many/Watch.hpp) makes them from paths and reads the values back:

```cpp
read_many::BasicWatchPaths<64> paths;
encoded::BasicListSubscriber<64> subscriber;
const std::array<std::string_view, 2> wanted{"adc/Ua", "scope/Frame.Samples[3]"};
if (const auto found = paths.resolve(schema, wanted, read_many::WatchOf::PartsToo); !found)
    return refused(found);           // found.index: the path, or wanted.size() for the list
namespace lists = protocol::encoded::lists;
lists::Capability offered{};         // subscribe.bin, read
if (!lists::readCapability(bytes, offered) ||
    !subscriber.start({.mode = lists::Mode::Every, .periodMs = 100, .leaseMs = 10000},
                      paths.items(), session, subscribeFile, offered))
    return;

// The owner loop: the write that is due, a piece, the lease or the end, through the client's queue.
encoded::submitDue(subscriber, client, nowMs);

// Each frame from the transport, before the request client sees it.
if (protocol::encoded::subscribe::isPush(frame))
    if (const auto event = subscriber.onPush(frame); event.status == encoded::PushStatus::Ok)
        for (const auto& item : paths.values(schema, event.push, subscriber.held(), event.missed))
            if (item.hasValue())
                use(wanted[item.index], item.value.get<float>().value);
```

- It writes the list again by itself when the device refuses its lease, and when three pushes in a row do not prove to be of it
  or are older than one that it has. Not for one that is of it and has a flag without a name.
- Never a second write before the first is answered, and no answer is taken for another's.
- A device that began anew counts its pushes from 1 again; once it has taken the list its first is believed.
- A push is routed by its flag and never through the request queue, so it cannot complete, delay or reorder a request.

**A page** has [push.js](../web/README.md): a `PushSubscriber` takes the list where the device offers it and ids where it was built
before, by the capability it is given, and the page's code is the same. `watchItems(model, ["adc/Ua", "scope/Frame.Samples[3]"])`
makes the items of a list from paths; a page that gives ids goes on giving them. How wide a value is stands in the description and not in an
id, so an id needs a description that the page has parsed. A page with generated code that parses none gives the Fields, `watchItems([adc.Ua])`.
[examples/web_watch](../examples/web_watch/README.md) is such a page, and the device and its web server beside it.

## The form before SDK 1.8.0

A device built before offers `TSB1`, and every host of the SDK goes on using it there: the session's `watch()` by paths and by ids as
ever, without members and elements. It carries each value with its id, status and length, 8 bytes beside it, and a subscription is one
write. A device of your own that is to serve hosts built before, or a page of the web runtime, has
[SubscriptionEndpoint](../lib/integration/encoded/Subscription.hpp) beside a `Server`, where a `DeviceServer` has the list.

| Read (the capability) | Write (the subscription) |
| --- | --- |
| `u32 magic` `TSB1`, `u16 version` 1, `u16 maxItems` (1..16377, the device's own), `u32 minPeriodMs`, `u32 minLeaseMs`, `u32 maxLeaseMs`, `u16 pushBytes` (the largest push frame, from 34), `u8 modes` (bit 0 Every, bit 1 Changed), reserved zero | `u32 magic` `TSB1`, `u16 version` 1, `u8 mode` (0 off, 1 Every, 2 Changed), `u8` reserved, `u32 periodMs`, `u32 heartbeatMs` (Changed only, at least the period), `u32 leaseMs`, `u16 count`, `u16` reserved, then `count` PackedIds |

- The write is one final resource WRITE at cursor 0; a write that does not parse, names a Field ReadMany would not
  admit (not a scalar or open enum, unknown, repeated), or asks for a period, heartbeat or lease out of the
  capability's bounds is refused whole, and the previous subscription stays. Mode 0 (or `count` 0) ends it. The same write again
  renews the lease.
- A push is a frame with the same flag and operation, whose payload is a ReadMany reply body
  ([ReadManyEncoded.md](client/ReadManyEncoded.md)): a `u16 count`, then for each Field `u32 id`, `u8 status`, `u8` zero, `u16 length` and
  the value, in the order of the subscription; of Changed only those whose bytes changed, and none for a heartbeat. It may
  carry more than 32 Fields and more than 514 bytes, up to the capability's `pushBytes`.
- **A push that was lost leaves the old value standing until it changes again**, for this heartbeat is empty. `missed` says that
  something was lost: read the values then, or watch every period.
- `SubscriptionEndpoint` takes 32 Fields, `BasicSubscriptionEndpoint<N>` N, at 14 bytes of RAM each. Its loop:

```cpp
endpoint.bind(server.session());               // the connection's session, known
                                               // once session.bin binds it
if (server.reply().empty())                     // never inside or before a reply
    if (auto push = endpoint.pump(now, socketWritable); !push.empty())
        send(push);
if (server.closed()) endpoint.end();            // the session's end
```

- On the host a `Subscriber` (or a `BasicSubscriber<N>`) holds the subscription as `BasicListSubscriber` holds a list: `start()`,
  `submitDue()`, `onPush()`, `stop()`. [tests/push](../tests/push/README.md) checks both halves, and its `Watch.cpp` the paths.

## The web runtime's connection

Designed, and deferred until a device serves telemetry over WebSocket (decided 8 December 2026). Until then a page brings its own, and
[the one of the example](../examples/web_watch/page/device.js) has all three: pushes, requests and files on one WebSocket. The session of the
web runtime reaches only the UX demo server, whose native peer answers request by request, and `bindWebSocket` hands every message to
the request client, so a push would end the request in flight. The design:
- `bindWebSocket` routes each message by its first bytes: a TEQ1 push to the session, any other TEQ1 frame to the request
  client, a Resource frame to the session's file writer.
- The list is written as on TCP, a Resource WRITE of `subscribe.bin` on the same WebSocket, and the capability read with the
  other files when the connection opens.
- The JS session gets `watch()` as the Qt `ConnectionSession` has it: it renews at half the lease and replaces a watch through
  its stop. Its `subscribe` stays the connection-state listener.
- The demo server forwards frames both ways instead of line by line.

## Why it is so

- **A protocol file, not an operation.** It reuses the resource WRITE every client already has, it is found by listing, and
  a device that does not push simply does not list it.
- **No names in a push.** Eight bytes beside each `f32` were two thirds of the line. What the names gave, that no value is taken for
  another, the stamp gives, and it guards the values too, which the names did not.
- **The newest and no queue.** A watched value wants the newest sample; a queue would grow on a TCP peer that stopped reading and deliver
  old values late.
- **The lease is the host's job.** The device cannot tell a quiet host from a gone one; a list nobody renews must end by itself.
- **The SDK owns no thread, timer or heap on the device.** The application calls the pump from its own loop, as it calls the server.
