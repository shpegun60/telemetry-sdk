# Device-pushed values

[`run.py`](run.py) holds the first slice of
[Device-pushed values](../../doc/DevicePushedValues.md) - `subscribe.bin`
([SubscribeWire.hpp](../../lib/wire/SubscribeWire.hpp)) and the device's
[SubscriptionEndpoint](../../lib/integration/encoded/Subscription.hpp) - to
what a host sees. No board is used.

[`main.cpp`](main.cpp) puts a device Model with a `SubscriptionEndpoint` and a
host side back to back on one simulated clock. The host writes and reads
`subscribe.bin` through the device's own file table and decodes every push
with `parsePush` and `parseItems`:

- the capability as read; nothing accepted before a session is bound;
- refusals - a period or a lease out of the capability's bounds, a struct
  Field, an unknown or repeated id, an unknown mode, a heartbeat on Every or
  shorter than the period - none of which starts a subscription;
- Every: the first push at once, then one a period with every Field in
  subscription order and the sequence 1, 2, ...; nothing between periods;
- a busy transmitter: the push kept until it is free and made then, with the
  newest value and no gap; busy for whole periods, one missed for each, which
  the sequence shows, and none queued;
- the lease: a renewal keeps the schedule and the sequence, and without one
  the subscription ends when the lease runs out;
- Changed: everything first, then only what changed, an empty push when
  nothing did for a heartbeat's time, a change that met a busy transmitter
  still news once it can go out, and a host refusing an item it did not
  subscribe;
- mode Off, and another session, end the subscription;
- today's `encoded::parse()` still refusing a push frame;
- more Fields than ReadMany's 32: an endpoint for 40 says so in its
  capability, takes the write a `BasicSubscriber<40>` makes (the default
  `Subscriber` refuses 40), and pushes all 40 in order across ReadMany's
  batch of 32; Changed finds a change on each side of the batch boundary; a
  capability of 39 refuses 40, limits above the endpoint's capacity make no
  capability, and a push buffer too small for 40 refuses them.

Apart from these it holds the check that no id stands twice: what was refused is refused - a double at the front,
in the middle, at the end, every list of five ids against a look at all pairs - and the comparisons are counted. 300
ids that grow take one each, and one that comes too late is looked for among those before it. In any other order it is soon nearly
every pair, as it was: all of them where the ids fall, or the highest stands at the front.

The program must report exactly its 58 checks with no failure.

[`Stream.cpp`](Stream.cpp) puts the pushes beside replies on one connection:
the device is the TCP `Server` with `subscribe.bin` in its file table and the
endpoint pumped between replies, as an application's loop does it; the host
is a request side and a [Subscriber](../../lib/integration/encoded/Subscriber.hpp).
The first request binds the session; the subscription goes through the
Server's Resource path; FieldRead replies and pushes interleave and every
reply still matches its request while every push goes to the Subscriber;
`due()`'s renewals keep the lease; a push held back while a reply waits goes
out behind it; while a file keeps the transmitter busy most of the time and the
loop asks every millisecond, a push goes out between each two pieces; another
session's push, a replayed one and a
cut frame are refused; `stop()` and the connection's end end the pushes.
`submitDue()` then hands the writes to a client's own queue - one that runs
them through the device's Resource path, as `DeviceClient::submitResource`
presents it: the first write taken, nothing due before half the lease, a
queue that refuses leaving the renewal due, and a write the device refuses
ending the subscription on the host. The project's `TELEMETRY_ASSERT_OWNER()` hook is defined to count, and
`receive()` and `pump()` must run it. It must report exactly its 23 checks
with no failure.

[`Watch.cpp`](Watch.cpp) is a watch by paths
([read_many/Watch.hpp](../../lib/integration/read_many/Watch.hpp)): a
`BasicWatchPaths` resolved against the `RuntimeSchema` of the device's own
descriptor, with the `SubscriptionEndpoint` and a `Subscriber` back to back.
It covers the following:
- The paths a program cannot watch are refused by their position: a misspelt
  path, a Command, a struct Field, a part of a Field, a member that does not
  exist, a Field named twice, an empty list, more paths than the watch holds,
  and no schema. Each refusal is worded by `describePath()`.
- Every decodes into each Field's value (u64, enum name, f32, bool, u32) by
  the position of its path, in the paths' order rather than the Model's, and
  the next push carries a new value at its path.
- Changed carries only what changed, still named by its path, including two
  changes on either side of an unchanged Field.
- A heartbeat holds no values.
- With a host schema in which a Field is narrower than the one the device
  pushes, that value is `InvalidPayload` and the rest of the push still
  decodes.

It must report exactly its 36 checks with no failure.

With
`--arm-cxx` the same file is compiled for Cortex-M7 at `-O2` and `-Os`, and
`SubscriptionEndpoint::pump`'s frame (with the batched read, when it is not
inlined) must stay within 320 B (272 and 240 B with GCC 14.3; 240 and 224 B
before the reads were batched). `DeviceServerArm.cpp`, a static
`tcp::DeviceServer` with pushes as firmware builds it, is compiled at `-Os`
too: its object may name no `operator new`, `operator delete`, `malloc`,
`calloc`, `realloc` or `free`, and its sizes are recorded (10,566 B of code,
4,168 B of RAM with GCC 14.3 for a three-Field Model with 32 pushed values, as a list).

```sh
python3 tests/push/run.py --cxx g++ --build-dir /tmp/push
python3 tests/push/run.py --cxx g++ --arm-cxx arm-none-eabi-g++ --build-dir /tmp/push-arm
```
