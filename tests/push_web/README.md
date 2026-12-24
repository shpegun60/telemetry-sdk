# Device-pushed values in the web runtime

[`run.py`](run.py) holds [web/push.js](../../web/push.js) to a real device's
bytes. [`Golden.cpp`](Golden.cpp), a device Model with a
`SubscriptionEndpoint`, writes its `subscribe.bin` capability, the Resource
writes of an Every and a Changed subscription and of the stop (as
`SubscribeWire` and the Resource client make them), and the pushes of both -
one skipped for a busy transmitter - with `expect.txt` naming each push's
session, sequence and items. [`Check.mjs`](Check.mjs) must read the
capability, make the same writes byte for byte (the renewal at half the lease
too), decode every push to the same items, count the skipped push as missed,
take a heartbeat as one, and refuse a replayed push, a cut one, another
session's, one after the stop, an item outside the subscription, an id twice
and a heartbeat shorter than the period. A second device takes 40 Fields:
its capability says 40, the write of 40 ids is the C++ one byte for byte, and
its one push decodes to all 40 in order. Two `DeviceServer`s of 160 Fields to push,
with receive buffers of 512 and 128 bytes, say 118 and 22: a `PushSubscriber` given
that capability starts with exactly so many and refuses one more, a mode, a period or
a lease the device does not offer. At least 58 checks.

```sh
python3 tests/push_web/run.py --cxx g++ --node node --build-dir /tmp/push-web
```
