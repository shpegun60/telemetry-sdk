# Device-pushed values in the web runtime

[`run.py`](run.py) holds [web/push.js](../../web/push.js) to a real device's
bytes. [`Golden.cpp`](Golden.cpp), a device Model with a
`SubscriptionEndpoint`, writes its `subscribe.bin` capability, the Resource
writes of an Every and a Changed subscription and of the stop (as
`SubscribeWire` and the Resource client make them), and the pushes of both -
one missed behind a busy transmitter - with `expect.txt` naming each push's
session, sequence and items. [`Check.mjs`](Check.mjs) must read the
capability, make the same writes byte for byte (the renewal at half the lease
too), decode every push to the same items, count that push as missed,
take a heartbeat as one, and refuse a replayed push, a cut one, another
session's, one after the stop, an item outside the subscription, an id twice
and a heartbeat shorter than the period. A second device takes 40 Fields:
its capability says 40, the write of 40 ids is the C++ one byte for byte, and
its one push decodes to all 40 in order. Two `DeviceServer`s of 160 Fields to push,
with receive buffers of 512 and 128 bytes, say 118 and 22: a `PushSubscriber` given
that capability starts with exactly so many and refuses one more, a mode, a period or
a lease the device does not offer. At least 59 checks.

**A list**, as a device since SDK 1.8.0 has it, in both languages. [`Lists.cpp`](Lists.cpp), a `DeviceServer` with the SDK's
`BasicListSubscriber` over it, writes the description, the offer, every write of two lists, one of them in five pieces, of the lease and of
the end, and their pushes: with a value that is not well, with a gap, of what changed, and a heartbeat. [`Lists.mjs`](Lists.mjs) makes the
same writes byte for byte from paths, and reads the same values under the same stamp; one byte changed anywhere, and nothing is shown. It
writes a list, a lease, an end and a push of its own, with a CRC-32 of its own, and `Lists.cpp` gives them to a device and to
`readPush()`. Then a page as it was before, by ids; a list that is refused, in words; a lease that the device knows no more; a restart; and
what a device made later may say, a mode, a flag and a state that nobody knows here.

With `--tsc` [`Page.ts`](Page.ts) is compiled: what a page's author writes, before and since, and with generated Fields.

With `--chrome` and `--qt-prefix` [`Browser.mjs`](Browser.mjs) opens [examples/web_watch](../../examples/web_watch/README.md) in a headless
browser on a device of this computer: values as a list, by ids and asked for; 300 elements; two pages at once; a page that is loaded again; a
device that is ended and started. And what goes wrong: one watch in the place of another at twelve moments; twelve requests that wait for no answer;
a path that is not there, after which no connection stays open; a list that the device refuses, after which the values are asked for; a device
that falls silent; and a page without its timers, as a hidden one is, for longer than its lease. No window is opened. It takes half a minute.

```sh
python3 tests/push_web/run.py --cxx g++ --node node --build-dir /tmp/push-web
```
