# Device-pushed values: a design

ROADMAP SUB-1, its first part. Today a client polls: every value it shows
costs a request and the wait for its reply ([ReadCost.md](ReadCost.md)). A
subscription lets the device send chosen Fields at a rate, or only those that
changed, with no request per sample. This page fixes the wire contract, the
device's part and the hosts' part, and the order the work lands in. It is a
capability: a device without it keeps answering polls, and a client that
never subscribes sees nothing new.

## What stays as it is

- Every request still gets one reply, in order. A push is never a reply: it
  carries its own flag and its own sequence, so a client that only polls can
  ignore it and one that subscribes routes it apart from its request queue.
- The SDK owns no thread, timer or heap on the device. The application calls
  the pump from its own loop, as it calls the server.
- Values keep their encoding. A push body is a ReadMany reply body
  ([ReadManyEncoded.md](client/ReadManyEncoded.md)), so every client that decodes
  ReadMany decodes pushes; like ReadMany it is sequential, not a snapshot.

## The capability and the subscription: `/telemetry/subscribe.bin`

A device that can push lists one more protocol file
([DeviceFileConventions.md](DeviceFileConventions.md)):

| Read (`TSB1` capability) | Write (the host's subscription) |
| --- | --- |
| `u32 magic` `TSB1`, `u16 version` 1, `u16 maxItems` (1..16377, the device's own), `u32 minPeriodMs`, `u32 minLeaseMs`, `u32 maxLeaseMs`, `u16 pushBytes` (the largest push frame, from 34), `u8 modes` (bit 0 Every, bit 1 Changed), reserved zero | `u32 magic` `TSB1`, `u16 version` 1, `u8 mode` (0 off, 1 Every, 2 Changed), `u8` reserved, `u32 periodMs`, `u32 heartbeatMs` (Changed only, at least the period), `u32 leaseMs`, `u16 count`, `u16` reserved, then `count` PackedIds |

- The write is one final resource WRITE at cursor 0; a write that does not
  parse, names a Field ReadMany would not admit (not a scalar or open enum,
  unknown, repeated), or asks for a period, heartbeat or lease out of the
  capability's bounds is refused whole, and the previous subscription stays.
  Mode 0 (or `count` 0) ends the subscription.
- A subscription belongs to the session that wrote it (the TCP connection's
  session, or the serial link's bound session) and ends with it, or when its
  lease runs out. Writing it again - the same or another - renews the lease.
  A serial link gives no sign that its host has gone, which is why the lease
  is not optional: a host renews at half the lease.
- On a serial link a host that lists the files from the start may be the next
  one, which must not meet the pushes of the one before. A `DeviceServer` holds
  them back after such a list until a request of the session comes, or for about
  a second after the last file request; those left out count in the sequence.

How many Fields one subscription names is the device's own: `maxItems`
says it, and `pushBytes` says how large a push it can make. The wire's own
bounds are what one Resource WRITE carries (16377 ids in 65535 bytes) and
what the u16 names (a push of 65535 bytes). A host learns the device's from
the capability and subscribes within it; the device refuses more, and a
subscription whose push could not fit its `pushBytes`. A subscription is one
request, so a `DeviceServer` says fewer than its `pushFields` when its `rxBytes`
hold no longer one: 118 Fields in 512 bytes, 22 in 128. A device built by hand
from a `BasicSubscriptionEndpoint` gives the number itself (`Limits::maxItems`).

## The push frame

A TEQ1 frame ([WireV3.md](WireV3.md#request-and-reply-frames-teq1-v1)) with:

| Field | Value |
| --- | --- |
| flags | 2 (Push); a reply keeps 1, a request 0 |
| operation | 8 (Push) |
| session | the subscription's session |
| requestId | the push sequence: 1, 2, 3 ... per subscription, never reused within it |
| endpoint | 0 |
| dispatch, endpointStatus | 0 |
| expectedResponseBytes | 0 |
| payload | a ReadMany reply body (records of `u32 id`, `u8 status`, `u8` zero, `u16 length`, the value; after a `u16 count`): the subscribed Fields in subscription order (Every), or only those whose bytes changed since the last push (Changed); none for a heartbeat. Unlike a ReadMany reply it may carry more than 32 Fields and more than 514 bytes, up to the capability's `pushBytes` |

A gap in the sequence tells the host a push was lost or dropped; a heartbeat
(Changed mode, nothing changed) keeps the host's "Stale" honest. A device
older than this design never sends flag 2, and today's clients refuse a frame
with flags 2 as malformed, which is why only a client that wrote a
subscription accepts them.

## The device's part

The TCP Server stays a request/reply adapter. The application's loop sends a
push when no reply waits for the transport:

```cpp
endpoint.bind(server.session());               // the connection's session, known
                                               // once session.bin binds it
if (server.reply().empty())                     // never inside or before a reply
    if (auto push = endpoint.pump(now, socketWritable); !push.empty())
        send(push);
if (server.closed()) endpoint.end();            // the session's end
```

`SubscriptionEndpoint` (component `resource_adapter`, beside the device's
other files; its wire, `SubscribeWire.hpp`, is in `wire`) takes
ReadMany's 32 Fields a subscription; `BasicSubscriptionEndpoint<N>` takes N,
and its capability says so:

- serves `subscribe.bin` (the capability on read, the subscription on write)
  against the Model's ReadMany admission;
- `pump(now, transmitter)` is called by the application whenever it likes: it
  ends an expired lease, and when a push is due and the transmitter is free it
  writes one push frame into its own buffer of `pushBytes` - a second buffer,
  never the reply's, so a push cannot overwrite a reply in flight - and hands
  it to the transmitter;
- a push that cannot go out yet (the transmitter still busy with a reply or the
  last push) waits until it can, and is made then, of the values as they are; it
  is not queued. When a whole period passes so (a TCP peer that stopped reading),
  the next one takes its place, and of Every the sequence number shows the gap.
  Up to SDK 1.6.0 a push that fell due while the transmitter was busy was
  skipped at once;
- the Fields are read in ReadMany's batches of 32 into one push;
- Changed keeps the last pushed bytes of each item (8 bytes, its length and
  its status) to compare with.

Memory: the push buffer (`pushBytes`: 546 bytes hold 32 Fields of 8 bytes)
plus 14 bytes for each Field the endpoint can hold (its id and what Changed
compares) - 448 bytes for the default 32; nothing when the endpoint is not
compiled in. A subscription is checked for repeated ids in quadratic time, so
a device's own limit is best a few hundred Fields.

## The hosts' part

A host routes each frame before its request client: `Subscriber::isPush(frame)`
sends it to the `Subscriber`, everything else to the client waiting for a
reply. The C++ `EncodedBackend` also passes a push by - `onReply` reports it as
not its reply, whatever its sequence - so a push that does reach a client
leaves the request it waits for alone.

`qt::ConnectionSession` does all of it for a Qt host: it reads `subscribe.bin`
as the connection becomes ready, and `watch(ids, options, callback)` subscribes,
renews, replaces and stops, with each push in the callback
([QtConnectionSession.md](client/QtConnectionSession.md)). A watch that replaces
another stops it first and starts once the stop is answered: every push of the
old subscription is before that answer on the stream.

`watch(paths, options, callback)` is the same by the Fields' paths, with each
push decoded. Under it,
[read_many::BasicWatchPaths](../lib/integration/read_many/Watch.hpp)
(`dynamic_client`, no allocation) is the step between paths and the wire:
- `resolve(schema, paths)` gives the ids to subscribe to, or refuses a path
  by its position: misspelt, a Command, or a value the device cannot push.
- `values(schema, items)` reads a push's items as decoded values, each with
  the position of its path.

A C++ host's own loop uses it beside a `Subscriber`. The session id and
`subscribe.bin`'s file index come from the host's own bootstrap, and
tests/push `Watch.cpp` runs this sequence:

```cpp
read_many::WatchPaths paths;          // up to 32 Fields; BasicWatchPaths<N> for more
encoded::Subscriber subscriber;       // BasicSubscriber<N> to match
const std::array<std::string_view, 2> wanted{"adc/Ua", "adc/Ub"};
if (const auto found = paths.resolve(schema, wanted); !found)
    return refused(found);        // found.index: the path, or wanted.size() for the list
subscriber.start({Mode::Every, 100, 0, 10000}, paths.ids(), session, subscribeFile);

// The owner loop: the write due (first, renewal, stop) through the client's queue.
encoded::submitDue(subscriber, client, nowMs);

// Each frame from the transport, before the request client sees it.
if (encoded::Subscriber::isPush(frame)) {
    const auto push = subscriber.onPush(frame);
    if (push.status == encoded::PushStatus::Ok)
        for (const auto& item : paths.values(schema, push.items, push.missed, push.heartbeat))
            if (item.hasValue())
                use(wanted[item.index], item.value.get<float>().value);
}
```

A driver that bundles these steps for a C++ host, and the static client's typed
watch, wait for a host that needs them.

Every client the SDK has takes subscriptions the same way (the C++
`Subscriber` is in component `files_client`, since it writes a device file
through the client's queue):

- A `Subscriber` holds the subscription: `start(settings, ids, session,
  file)` with the mode, the period, the heartbeat and the lease, and the
  Fields' ids - up to 32, or N for a `BasicSubscriber<N>`, and no more than
  the device's `maxItems` - given the capability as a fifth argument, `start()`
  itself refuses what the device does not offer; `submitDue(subscriber, client, now)` from the
  owner's loop writes `subscribe.bin` through the client's own queue and renews
  it at half the lease; `onPush(frame)` gives each push's Fields (ReadMany
  records), the pushes missed and whether it was a heartbeat; `stop()` writes
  mode 0.
- A push is routed by its flag, never through the request queue: it cannot
  complete, delay or reorder a request.
- The C++ async `DeviceClient` and `DynamicClient`, the web runtime and the Qt
  `ConnectionSession` get the same calls. The UX Watchlist subscribes through
  `ConnectionSession::watch()` when the device lists `subscribe.bin` and polls
  otherwise.

## Slices

1. **The wire and the device core** - built: [SubscribeWire.hpp](../lib/wire/SubscribeWire.hpp),
   [Subscription.hpp](../lib/integration/encoded/Subscription.hpp),
   checked by [tests/push](../tests/push/README.md). `SubscribeWire.hpp` (`TSB1` both ways),
   the push flag and operation in `EncodedWire.hpp` (`parsePush`),
   `SubscriptionEndpoint` with `pump`, and a host-side push decoder; checked in
   process, device and host bytes back to back: admission and refusals, Every
   and Changed, heartbeat, lease expiry and renewal, coalescing with a busy
   transmitter, sequence gaps, the session's end.
2. **TCP and the C++ clients.** Built so far: the host's
   [Subscriber](../lib/integration/encoded/Subscriber.hpp) (the writes to send,
   the pushes checked and decoded) and the device loop beside the TCP Server,
   checked by [tests/push/Stream.cpp](../tests/push/README.md); `submitDue()`
   hands the subscription's writes to the async `DeviceClient`'s or the
   `DynamicClient`'s own queue (`submitResource`), so they go out in order with
   the requests. The emulated device in the client's repository serves
   `subscribe.bin` (telemetry-qt-client #162). Left: the async
   `DeviceClient` and `DynamicClient` get `subscribe`.
3. **The web runtime and Qt.** Built so far: [web/push.js](../web/push.js) -
   the wire and a `PushSubscriber` as the C++ one, held to a device's bytes by
   [tests/push_web](../tests/push_web/README.md); the Qt TCP transport frames a
   push under either reply and emits it as `DeviceTransport::pushReceived()`,
   never as a reply, a push may follow a Resource reply in the same read, and a
   Resource request sent while a push is still arriving switches the framing at
   the push's end ([tests/link_transport](../tests/link_transport/README.md)).
   `ConnectionSession` reads the capability and `watch()` subscribes over it,
   tested against the native server with its profile
   ([tests/device_files](../tests/device_files/README.md)); `Server::session()`
   gives the profile's session as soon as `session.bin` binds it, so a
   subscription may come before the first read. The UX Watchlist chooses push
   over polling for its scalar Fields, and its "Stale" follows the pushes
   (telemetry-ux #184, telemetry-qt-client #163). Left: the serial transport,
   which has no Resource writes after admission and so cannot subscribe yet.
4. **The web runtime's connection - designed, deferred until a device serves
   telemetry over WebSocket** (decided 8 December 2026). Today the web runtime
   reaches only the UX demo server, whose native peer answers request by
   request, and `bindWebSocket` hands every message to the request client, so
   a push would end the request in flight. The design:
   - `bindWebSocket` routes each message by its first bytes: a TEQ1 push to
     the session, any other TEQ1 frame to the request client, a Resource frame
     to the session's file writer.
   - The subscription is written as on TCP: a Resource WRITE of
     `subscribe.bin` on the same WebSocket - the frame `PushSubscriber.due()`
     already builds - and the capability read with the other files when the
     connection opens.
   - The JS session gets `watch(ids, options, callback)`, as the Qt
     `ConnectionSession`: it renews at half the lease and replaces a watch
     through its stop. Its `subscribe` stays the connection-state listener.
   - The device side is the `DeviceServer` the API review proposes for frame
     transports: its complete-frame input takes WebSocket messages as it takes
     COBS frames. The demo server then forwards frames both ways instead of
     line by line.

Each slice keeps the request/reply contract untouched and ships its checks.
The protocol review (PR-1) reads this contract with the rest of TEQ1.

## Decisions taken here, and why

- **A protocol file, not an operation, for the subscription.** It reuses the
  resource WRITE every client already has, it is discoverable by listing, and
  an old device simply does not list it. A new request operation would be
  dropped silently by today's devices (a malformed frame gets no reply).
- **Scalar and open-enum Fields only, like ReadMany.** The body, the
  admission and every decoder exist already; struct Fields can follow when a
  reply budget for them is decided (ReadCost.md, "ReadMany of any type").
- **Coalescing over queueing.** A watched value wants the newest sample; a
  queue would grow on a stalled TCP peer and deliver old values late.
- **The lease is the host's job.** The device cannot tell a quiet host from a
  gone one on a serial link; a subscription nobody renews must end by itself.
