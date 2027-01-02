# Serial transport over PTYs

Two programs: a recorded trace of the transport, and one host after another on a
device that pushes values ([below](#one-host-after-another)).

## The trace

A recorded trace of what `SerialTransport` does over a PTY. It is the golden
that moving the serial transport onto `LinkTransport` (a `SerialLink` and a COBS
framer) must reproduce, as [tests/link_transport](../link_transport/README.md)
was for TCP. It changes no library code and needs no hardware: only
host-created PTYs, so it runs on Linux.

```sh
python3 -B tests/serial_trace/run.py --build-dir /external/serial-trace \
  --cobs-root /path/to/cobs --qt-prefix /path/to/Qt/6.12.0/gcc_64 \
  --cxx clang++-18 --sanitize
```

The build directory must be fresh and outside the source tree. `--record`
writes [trace.golden](trace.golden) instead of comparing with it; `--golden`
names another file (to compare a scratch copy). The runner builds `Trace.cpp`,
runs it five times and requires every run to equal the first, then the golden.
It then builds and runs `NextHost.cpp`.

## What the trace holds

`Trace.cpp` drives the real `SerialTransport` against a PTY peer that answers
one whole COBS frame at a time with the real server code (`DeviceServer`, or a
`Server` over a file table of its own for the narrower profiles). Per scenario
it writes, as text lines:

- `state` - `ready`, `canStage`, `locallyQuiescent`, `epochSession`, the
  ReadMany and Batch capabilities (hex), `target()` and `peerAddress()` JSON;
- `event` - every signal in the order it came: `descriptorReceived` (size and
  SHA-1), `packetAccepted`, `packetReceived` (session, id, bytes in hex),
  `transportError` (the text);
- `wire` - what the peer received, split at the COBS delimiter, in hex: the
  frame the transport wrote for each request, CRC and delimiter included;
- the answers of `stage()`, `sendStaged()` and `discardStaged()`.

Scenarios:

| scenario | covers |
|---|---|
| `statics` | limits, the airtime formula over a table of inputs (including the refused ones), `target()` trimming, nothing staged before ready |
| `open-failures` | absent and blank port, baud below and above the range, a zero session, `open()` without a target |
| `healthy` | the full profile (session.bin, ReadMany and Batch), two exchanges, the refusals of `stage()`, close, `open()` again through the target under another session |
| `full-readmany-required` | the same (ReadMany needs no switch now; the scenario keeps its name for the golden) |
| `readmany-without-batch` | ReadMany present, Batch absent |
| `descriptor-only`, `descriptor-only-readmany-required` | no capability files: admitted; the second then plays a caller that requires ReadMany: it checks `readManyCapability()` after ready and closes |
| `epoch`, `epoch-optional` | the older profile with no session.bin: `read-many.bin` names the session, `epochSession()` is true |
| `broken-profile` | batch.bin without session.bin: refused |
| `silent-mid-discovery` | the peer stops answering after two requests |
| `silent-exchange`, `silent-exchange-9600`, `explicit-timeout` | an exchange that times out: the airtime deadline at two line rates, and `setTimeout()`. The silence is asked after meanwhile, with probes ([lost_answers](../lost_answers/README.md)) |
| `malformed-discovery`, `malformed-encoded`, `damaged-frame` | a valid frame that is not a reply; replies damaged on the wire, that of the probe too (dropped by the link, so the deadline ends it) |
| `closes-mid-discovery`, `closes-instead-of-answering`, `closes-after-reply` | the peer closes the line; the last when the reply is in, with nothing asked for |
| `short-write-in-discovery`, `short-write-in-exchange` | `setWriteChunkBytes()` makes the port accept less than a frame |
| `close-while-awaiting`, `reconnect-while-open` | a generation change: nothing from the old connection arrives |

## How timing is kept out

- The peer's wire frames and the transport's signals are two streams, each
  printed in its own order at fixed points (after the awaited condition and a
  short settle). A race between them cannot show.
- The airtime deadline is printed as the budget the formula gives for the
  request and the reply that were staged, and as one bit: whether the timeout
  fired inside a window of 90 % of the budget to the budget plus 1.5 s (Qt's
  coarse timers may fire a few percent early). A measured time is never
  printed. The window is wide, so a margin changed by 10 % or less is not
  caught by it; the formula's table in `statics` is exact.
- The PTY's name, which differs between runs, is replaced by `<pty>` in
  `peerAddress()`, `target()` and error texts.
- The run is repeated five times, so a line that depends on timing fails as a
  difference between runs rather than as a flaky failure later.

## What it does not establish

- It runs against PTYs, not the NUCLEO board: a real UART's timing and its
  driver's error texts are checked on hardware, not here. The error texts that
  come from Qt (`Cannot open serial port: ...`) are Qt 6.12's on Linux.
- What becomes of a reply whose line is closed some microseconds behind it: the
  kernel may take it back before the port has read it. Whatever came first is
  told first ([link_transport](../link_transport/README.md) holds that for TCP).

## One host after another

`NextHost.cpp` runs the real `SerialTransport` against a `DeviceServer` whose
pushes fill most of the line, so a port nearly always opens in the middle of one.
It counts checks and prints every one that fails:

- the files listed again twenty times with the pushes running: one connection from
  first to last, the session's request ids going on; and the same on a device of SDK
  1.0, which takes a list from the start for the next host;
- the computer's port told by its driver that something failed: a device that is gone
  is said once, whichever of three errors the driver has for it;
- a host that leaves without a word, half the time with a read unanswered, and the
  next one with a session of its own: it opens, reads, subscribes and gets no push
  of the host before - twelve times, and twelve more on a device that starts over
  at the list, as SDK 1.0 did;
- the next one with the Descriptor alone: it opens and lists the files, also when
  the old pushes come back after their quiet second.

## Where the golden comes from

On 1 January 2027 a reading whose answer is late began to be asked after. Four scenarios
in which the device stays silent got the probes on the wire, a delimiter before each:
three in `silent-exchange`, `silent-exchange-9600` and `automatic-restored`, one in
`damaged-frame`. Those 20 lines were added and no other changed.

On 27 December 2026 the port got a thread of its own and words for a person. Which
lines were to differ was written into the golden by hand before the port was changed:
the texts of 18 `transportError` events. The trace gave these and no other, five times
over. One scenario was changed before that and gave the same on the port as it was:
`closes-after-reply` closed the line right behind its last byte, and which of them a
thread hears of first is chance (3 of 240 runs under load); it waits for the reply now.

Before that:

`trace.golden` was first recorded with `--record` on SDK main `242e79a`, whose
`SerialTransport` was the 514-line implementation with its own timers, staging
and bootstrap loop. The version on `LinkTransport` reproduces it byte for byte
except for the one gain the owner accepted (AC-1h, decision 4): a serial session
now does what a TCP one does with files. Two scenarios changed, and only there:
`descriptor-only-readmany-required` and `broken-profile`. In both the device
lists its files and the descriptor cannot be used, so the session stays open for
the files (files-only) instead of failing: the `transportError "Invalid serial
Descriptor discovery reply"` line is gone and the state after connect reads
`canStage=1 quiescent=0`. The golden was recorded again on that revision for
those lines only; record it again only on purpose and say why in the commit.
