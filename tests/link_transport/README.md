# Installed link transport

`TcpTransport` is a `LinkTransport` over a `TcpLink` and the TCP profile's
`ProfileFramer`. This suite proves the split along four lines, each against
the relocated installed package, with no board and only ephemeral localhost
sockets:

- **Framer** (`Framer.cpp`, Qt-free, `Telemetry::tcp_link` only): encoding adds
  no wire bytes and refuses what does not fit; frames split to single bytes or
  joined back to back come out whole and in order; `expect()` is refused in the
  middle of a Resource reply and, in the middle of a TEQ1 frame, applies from
  its end; a device's push is framed under either reply, alone or joined to a
  Resource reply, and one that only looks like a push fails; bytes that are not
  a frame, an oversized header and `close()` all latch `Invalid` until
  `reset()`.
- **Channel** (`Channel.cpp`): `LinkTransport` over a link that is not a socket,
  an in-memory `QIODevice` answered by the native TCP profile server. Discovery
  with the optional ReadMany profile completes through one-byte writes and
  delivers the exact packed Descriptor; a link that reports its loss twice is
  reported once; a broken frame, a silent peer and a zero session give their
  errors with the medium's own name (`MEMORY`), and the transport ends locally
  quiescent each time. A request's exchange waits as long as the request's own
  time limit, not the exchange timeout (which still bounds one that carries no
  request); a packet the medium cannot carry is refused and not staged; over a
  session the exchange timeout stays the transport's own unless set, a refused
  request ends `Unsupported` at once with the one behind it served, and a device
  of the epoch profile is refused in words that say so; the reader's wake-up
  when it stops at its bound is not lost.
- **Push** (`Push.cpp`): device-pushed values over the real TCP transport and
  the native server with a `SubscriptionEndpoint` in its files. A `Subscriber`
  writes `subscribe.bin`; pushes then arrive between replies, just before an
  Encoded and a Resource reply, joined after a Resource reply, three in one
  write, and half of one when the renewal is sent. Each reaches
  `pushReceived()` stamped with its arrival and none reaches the backend, every
  request completes with its own reply, a push missed on the device shows, and the
  stop ends the device's subscription.
- **Trace** (`Trace.cpp`): a `ConnectionSession` over TCP against a peer that
  answers, closes right after answering, answers with bytes that are not a
  frame, or never answers. Every change of the session's observable state and
  every operation outcome is written as one line. The trace runs three times,
  so a line that depends on timing fails as a difference between runs, and is
  compared with [trace.golden](trace.golden).

```sh
python3 -B tests/link_transport/run.py --build-dir /external/link-transport \
  --qt-prefix /path/to/qt --cxx g++
```

## Where the golden comes from

`trace.golden` was recorded with `--record` on `b5fa34f`, the last revision
before the split, from a checkout of that revision holding only `Trace.cpp`
and a `CMakeLists.txt` that built only the trace (the framer and channel tests
need modules that revision does not have). The refactored transport reproduces
it byte for byte. Record it again only on purpose, on a revision whose
transport behaviour is meant to be the new reference, and say why in the
commit.

The silent peer's line was changed on purpose when an exchange began to wait
as long as its request: that request now asks for 2 s (it carried the default 30
s, which the exchange timeout used to cut at 2 s), ends `Timeout` (7, not
`Cancelled`, 6) at its own limit, and the connection's error is the session's
own ("Session is no longer current; reconnect explicitly") because the session
sees the recovery before the transport gives the exchange up.

The error texts in it are part of what is compared: `Malformed or oversized TCP
frame` comes from `LinkTransport` with the medium named by `TcpTransport`; `The remote host closed the connection` is Qt's own
text for the socket error the link reports first.
