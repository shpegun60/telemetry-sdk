# What a read costs on the wire

The owner asked on 14 November 2026 whether the Watchlist and the Device tree
read the device in the best way the protocol allows, and whether the protocol
itself could do better. This note answers before the tree's previews are
reworked (PV-2 in the Client roadmap). It compares the three read paths that
exist today - FieldRead, ReadMany and a Batch of FieldReads - for the Watchlist
and for a snapshot of the tree, then weighs what a protocol change could add.

**Counted since 1 January 2027.** [tests/wire_cost](../tests/wire_cost/README.md) runs
the Qt client against a device server and counts every byte between them:
[its table](../tests/wire_cost/table.md) has 10, 50 and 300 values read and pushed,
single requests, files, the opening of a device and a line that damages bytes. CI
holds the formulas of this page to that count, and they agreed from the first run to
the byte. What had to be put right here is marked with that date: it was not the
formulas but what was said of the devices, and the time of an exchange.

**An exchange costs 1.5 ms beside its bytes, and not 10.** The 10 ms this page
reckoned with until 1 January 2027 were the checker's own, which slept between two
turns of its loop ([below](#what-the-load-run-said-about-the-10-ms)). The cycle times
are reckoned anew; the bytes and the exchanges stand as they were.

## How the numbers were obtained

- **Bytes are computed from the wire formats.** The message bodies are those
  of [ReadMany](client/ReadManyEncoded.md) and [Batch](client/MixedBatchEncoded.md), which
  the wire code implements exactly. Serial framing is counted as the encoder
  sends it: a 2-byte length, the body and a CRC16 in COBS, then the delimiter,
  6 bytes a frame. COBS adds a further byte only after 254 non-zero bytes in a
  row, which a value of 254 bytes or more may have; such values are rare here.
- **The model is checked against measurements.** Eight FieldReads of 4-byte
  scalars take 544 protocol and 640 framed bytes in
  [the read comparison](client/ReadManyEvidence.md#1-read-comparison-the-paths-that-existed-before-readmany); the model gives the same. On the
  NUCLEO over its ST-LINK serial bridge at 115 200 baud, ReadMany of 8 and 32
  Fields took 29.2 and 60.8 ms on average over 30 minutes
  ([evidence](https://github.com/shpegun60/telemetry-sdk/blob/v1.0.0/doc/evidence/read-many-uart-load-2026-11-02/README.md)), and 32
  FieldReads took 540 ms once ([evidence](https://github.com/shpegun60/telemetry-sdk/blob/v1.0.0/doc/evidence/read-many-uart-2026-11-01/README.md)).
  Their airtime is 18, 51 and 222 ms: each exchange took about 10 ms
  beyond its airtime (9.5-11.3 ms on average, 6-17 ms at the extremes).
- **The same board without the sleep** (1 January 2027, a NUCLEO-H7S3L8 with the
  bench image, through its ST-LINK at 115 200 baud, `wire_cost --port` of
  [tests/wire_cost](../tests/wire_cost/README.md#times-by-hand), the middle one of 50
  rounds). One exchange of 10 values has 240 bytes, 20.8 ms of airtime, and one of 22
  has 432, 37.5 ms:

  | SDK | The program's loop | 10 values | 22 values | Beyond the airtime |
  | --- | --- | ---: | ---: | ---: |
  | 1.6.0 | never sleeps | 22.1 and 22.5 ms | 38.9 and 39.1 ms | 1.3 to 1.7 ms |
  | 1.4.0 | never sleeps | 21.4 ms | 38.1 ms | 0.6 ms |
  | 1.6.0 | one turn, then `msleep(1)` | 70.7 ms | 62.5 ms | 25 to 50 ms |
  | 1.4.0 | one turn, then `msleep(1)` | 46.1 ms | 64.9 ms | 25 to 27 ms |

  The model below adds **1.5 ms an exchange**. The thread that the port has since
  1.5.0 costs about 1 ms of it.
- **The same board behind `DeviceServer`.** On 12 December 2026 (source
  `7709602`, the session profile TCP devices serve, CubeIDE GCC 14.3 `-Os` with
  LTO, the console checker on Qt 6.12.0), one exchange each of 8, 12, 16 and 32
  Fields took 25, 34, 41 and 61 ms, and 32 FieldReads took 542 ms. The payloads
  were 34/96, 50/143, 66/190 and 130/384 bytes (request/reply). Single
  observations, not averages or bounds
  ([evidence](https://github.com/shpegun60/telemetry-sdk/blob/v1.0.0/doc/evidence/read-many-uart-2026-12-12/README.md)).
- **Who owns it: the computer and the USB serial bridge.** From the last byte in
  to the first byte out the board takes 0.13 to 0.19 ms for a ReadMany, 0.09 of it
  the silence in which its UART notices the end; taking, answering and sending 10
  values are 42 µs of a processor of 600 MHz. Measured by the board itself on 1 January 2027
  ([measure](../examples/nucleo_h7s3l8/measure/README.md#what-it-was)). An exchange
  took 0.7 to 1.4 ms beyond its airtime there for some hundred bytes, in runs of
  half a minute, and up to 3 ms for a frame of 2,000 bytes at 921 600 baud: for
  those the 1.5 ms of the model are too little. A Modbus master that used the port
  directly was left with 0.2 to 0.35 ms at 115 200 baud beside the line, the silences
  and the board. If the bridge costs both the same, it has no more than that, and
  the rest is the client's own way: the session and the port's thread.
- **TCP is not measured.** "Bytes on TCP" are TEQ1 bytes only: the SDK's TCP
  framing adds none, but every exchange also costs TCP/IP headers and
  acknowledgements, and its turnaround on the demo device is unknown.
- **Default limits.** Each device advertises its own: the model uses
  ReadMany's 32 items with a 514-byte reply body, a Batch of 32 items within
  the demo device's 4096/4096 bytes, and the serial link's 2048-byte frame body
  (a reply body of at most 2016 bytes). A device that advertises less gets
  smaller portions and more exchanges.

Only one request is in flight at a time (one FIFO), so a cycle takes its
airtime plus one turnaround **per exchange**. On the serial link that
turnaround is worth about 17 bytes of airtime; on TCP, where airtime is small,
the exchange count is nearly all of it.

## Cost of one exchange

| Path | Request | Reply | Items an exchange |
| --- | --- | --- | --- |
| FieldRead | 32 | 32 + value | 1, any type |
| ReadMany | 34 + 4 an item | 34 + (8 + value) an item | up to 32 scalars or enums |
| Batch of FieldReads | 34 + 8 an item | 34 + (12 + value) an item | up to 32, any type, within the byte budgets |
| A push | none | 41 + the values | whole Fields, members and elements, as many as one frame of the device takes |
| A push of a device built before SDK 1.8.0 | none | 34 + (8 + value) an item | scalars or enums, the same |

An item costs 64 bytes plus its value and a whole exchange as a FieldRead, 12
bytes plus its value in ReadMany, and 20 bytes plus its value in a Batch. A
1-byte bool still carries the 12; 8-byte values make 1024 of them need 2.0 s
of airtime instead of 1.6 s.

A push has no names since SDK 1.8.0: the list was agreed once
([DevicePushedValues.md](DevicePushedValues.md)), 20 bytes and 12 an item, in pieces of 1 KB. So 300 values of 4 bytes
are one push of 1,247 bytes on a serial line, 9.2 times a second. Before, its frame of 2048 bytes held 167 of them, and
300 watched values were 167 pushed and 133 read, every 400 ms (1 and 2 January 2027).

## The Watchlist: N scalars of 4 bytes

Cycle times are for the serial link at 115 200 baud: airtime plus 1.5 ms an
exchange, as measured above.

| N | Path | Exchanges | Bytes on TCP | Bytes on serial | Airtime ms | Cycle ms |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 32 | FieldRead each | 32 | 2 176 | 2 560 | 222 | 270 |
| 32 | ReadMany | 1 | 580 | 592 | 51 | 53 |
| 32 | Batch | 1 | 836 | 848 | 74 | 75 |
| 256 | FieldRead each | 256 | 17 408 | 20 480 | 1 778 | 2 162 |
| 256 | ReadMany | 8 | 4 640 | 4 736 | 411 | 423 |
| 256 | Batch | 8 | 6 688 | 6 784 | 589 | 601 |
| 1024 | FieldRead each | 1 024 | 69 632 | 81 920 | 7 111 | 8 647 |
| 1024 | ReadMany | 32 | 18 560 | 18 944 | 1 644 | 1 692 |
| 1024 | Batch | 32 | 26 752 | 27 136 | 2 356 | 2 404 |

ReadMany, which the Watchlist uses for scalars, is the cheapest path the
protocol has: a quarter of FieldRead's bytes and a thirty-second of its
exchanges, about 30 % fewer bytes than a Batch. At 1024 values a cycle takes
about 1.7 s at 115 200 baud: with this protocol a 1 s interval cannot be kept
there, and the Watchlist then reads every 1.7 s while it still shows "Every 1 s".

## Struct and array Fields

ReadMany takes scalars only. In November 2026 the Watchlist read a struct whose
values it watched with one FieldRead of the whole Field, one exchange a struct. It
reads several of them in one Batch now, where the device has Batch.

| Structs | Path | Exchanges | Bytes on TCP | Bytes on serial | Airtime ms | Cycle ms |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 4 of 64 B | FieldRead each | 4 | 512 | 560 | 49 | 55 |
| 4 of 64 B | One Batch | 1 | 404 | 416 | 36 | 38 |
| 16 of 64 B | FieldRead each | 16 | 2 048 | 2 240 | 194 | 218 |
| 16 of 64 B | One Batch | 1 | 1 412 | 1 424 | 124 | 125 |
| 8 of 256 B | FieldRead each | 8 | 2 560 | 2 656 | 231 | 243 |
| 8 of 256 B | Batch | 1 (2 on serial) | 2 276 | 2 368 | 206 | 209 |

A Batch of the structs' FieldReads saves 44 bytes for every struct (56 framed
on the serial link), less one Batch envelope of 68 bytes (80), and one
exchange for every struct after the first. The bytes saved stay the same as
the structs grow, so their share shrinks; the exchanges saved do not. A Field
whose value is over 2016 bytes cannot be read over the serial link at all, by
any path.

The serial rows for a Batch described no device when this was written. Every
`DeviceServer` serves one now, the NUCLEO's among them, in frames of 2048 bytes
(1 January 2027).

## A snapshot of the Device tree

For a view of F Fields, 80 % of them 4-byte scalars and 20 % 64-byte structs:

| F | Path | Exchanges | Bytes on TCP | Bytes on serial | Airtime ms | Cycle ms |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 30 | FieldRead each | 30 | 2 400 | 2 760 | 240 | 285 |
| 30 | ReadMany + FieldRead each struct | 7 | 1 220 | 1 304 | 113 | 124 |
| 30 | ReadMany + one Batch of the structs | 2 | 1 024 | 1 048 | 91 | 94 |
| 30 | One Batch of everything | 1 | 1 148 | 1 160 | 101 | 102 |
| 64 | FieldRead each | 64 | 5 132 | 5 900 | 512 | 608 |
| 64 | ReadMany + FieldRead each struct | 15 | 2 616 | 2 796 | 243 | 265 |
| 64 | ReadMany + one Batch of the structs | 3 | 2 112 | 2 148 | 186 | 191 |
| 64 | One Batch of everything | 2 | 2 452 | 2 476 | 215 | 218 |

The previews of November 2026 were slower than the first row says: they read one
Field each 500 ms, so 30 Fields took 15 s. The wire was not what limited them.
ReadMany plus one Batch is the cheapest in bytes and, at 1.5 ms a turnaround,
the fastest; with a much longer turnaround (TCP's is
unknown) one Batch of everything would win.

## Findings

1. **The choice for scalars is already the best the protocol offers.**
   ReadMany beats a Batch by 8 bytes an item and FieldRead by an exchange an
   item. Nothing to change.
2. **The Watchlist's structs should go in one Batch where the device has
   Batch.** Done since: the Client's Watchlist reads them so, and the NUCLEO
   serves a Batch (1 January 2027). As it was found: each struct is its own
   FieldRead; one Batch saves an
   exchange per struct after the first - 1.5 ms and 56 bytes each on the serial
   link. Where the device has no Batch (the NUCLEO), FieldRead stays. The
   Watchlist cannot do it yet: its source has no Batch entry, a struct read is
   matched to one Field, its frames know only ReadMany and FieldRead, and its
   planner would need the Batch and transport byte budgets, keeping FieldRead
   for a struct too large for them (Client roadmap WL-6).
3. **Keep scalars in ReadMany, even beside a Batch.** On bytes and time alone,
   folding k scalars into a Batch that is sent anyway pays while one saved
   exchange outweighs 8 bytes a scalar: up to about 12 scalars at 115 200 baud
   with the measured turnaround, and nearly always on TCP. A device without
   Batch could not read the scalars at all. Since 15 November 2026 a Batch of
   FieldReads only is a read in the native client: lost after its handoff it
   times out or is cancelled as a read, not "outcome unknown" (before, it was
   counted as mutating); the session still needs its recovery either way, as
   after any lost read.
4. **The tree's previews: ReadMany plus one Batch** (PV-2), lowest in
   priority. A view of 64 Fields falls from 64 exchanges to 3, and from 32 s
   at today's pace to about 0.2 s of wire time.
5. **1024 values do not fit a 1 s cycle on a 115 200-baud link.** That is a
   matter of bytes and turnarounds, not of the client. The Watchlist should
   say its cycle time and the pace it really achieves (it does not yet; WL-6).
6. **A device on TCP should send its replies without delay.** The SDK leaves
   socket options to the application. The demo device turns Nagle's algorithm
   off on its socket; firmware that keeps it on can hold the second segment
   of a reply longer than one segment (536 bytes with lwIP's default) until
   the host's delayed acknowledgement, tens of milliseconds. A ReadMany of 32
   eight-byte values (546 bytes of reply) crosses that line. Inferred, not
   measured with TEQ1.

ValuesFile and an Aggregate Field, compared in [the read comparison](client/ReadManyEvidence.md#1-read-comparison-the-paths-that-existed-before-readmany),
do not fit a list the user chooses: ValuesFile reads every scalar Field in
Descriptor order, so a sparse selection pays for the rest; an Aggregate is a
struct the application publishes at design time. An Aggregate remains the
way to get values taken at one instant; no path here gives that - one Batch
only narrows the gap between its items to one dispatch.

## One damaged byte

Counted by the same suite. A frame with a damaged byte is dropped. When it was a push,
one push is missing and the next one comes. When it was a reading or its reply, the
client doubts after the time of its bytes and 250 ms, makes sure with a small request
that nothing will come any more, and asks again
([how](client/QtConnectionSession.md#an-answer-that-the-serial-line-lost)).

With one byte in 100 000 damaged, 50 values read one round after the other are late by
0.36 s once in 9 s, which is 4 % of the time; read once a second, once in 105 s. An
answer lost three times in a row ends the connection: once in five million. Pushed 10
times a second the values miss one push in 16 s.

Up to SDK 1.6.0 a reading was not asked again. The client waited for as long as the
request might take, 30 s unless the program gave it less, and then the connection
ended: 77 % of the time without values, and 23 % with one round a second.

## What the load run said about the 10 ms

**Answered on 1 January 2027: most of them were the checker's.** It waited for a reply
with one turn of its loop and then `msleep(1)`, which takes up to 15.6 ms on Windows, so
an answer lay there until the program woke up. The same loop over a line in memory,
which has no airtime, costs 11 ms an exchange, and on the board 25 to 50 where a loop
that never sleeps costs 1.5. What stands below was written before that.

**A program that sleeps between two turns pays for it with every exchange**, many times
what the line and the device take. Run Qt's event loop, or wait for the port and for the
session's signals, and do not sleep.

The 30-minute ReadMany run on the NUCLEO
([evidence](https://github.com/shpegun60/telemetry-sdk/blob/v1.0.0/doc/evidence/read-many-uart-load-2026-11-02/README.md)) gives four
mean exchange times. A straight line through them fits within 0.25 ms:

| Fields | Min ms | Mean ms | Max ms | Framed bytes | Airtime ms | Beyond airtime ms |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 8 | 23.87 | 29.19 | 34.95 | 208 | 18.06 | 11.13 |
| 12 | 30.60 | 34.08 | 40.59 | 272 | 23.61 | 10.47 |
| 16 | 35.50 | 39.69 | 42.83 | 336 | 29.17 | 10.52 |
| 32 | 58.01 | 60.78 | 65.23 | 592 | 51.39 | 9.39 |

The run made 43,932 exchanges, with 741,356 OK and 5,488 Unavailable item
results. Its minima and maxima are observations, not bounds: an earlier
attempt, which failed as a qualification run for another reason, saw one
exchange of 142.18 ms.

latency ≈ 18.5 ms + 1.32 ms a Field. Each Field adds 16 framed bytes, 1.39 ms
of airtime at 115 200 baud, so **the per-item cost is the wire's** - the
device's work per item does not show. The fixed 18.5 ms is 80 framed bytes
(6.9 ms of airtime) and **about 11.5 ms that is not airtime**. That part
shrinks a little as replies grow (11.1 ms at 8 Fields, 9.4 ms at 32), as if
some of it overlapped the transmission - a USB bridge passing bytes on in
packets would do that - but which of the device, the ST-LINK bridge and the
host owns it is still not established; it takes the measurement under
"Still to measure". Some items of the run were Unavailable and carried no
value, which lowers the slope slightly.

## ReadMany of any type, worked out

The table of options below first judged this from a device with Batch. On
the NUCLEO, which had none in November 2026, every struct was a FieldRead of its
own, so the same model gives (serial at 115 200 baud, 1.5 ms a turnaround):

| What is read | Today | One Batch | One ReadMany of any type |
| --- | ---: | ---: | ---: |
| 16 structs of 64 B, device with Batch | 218 ms, 16 exchanges | 125 ms, 1 412 B | 114 ms, 1 284 B |
| The same, NUCLEO (no Batch) | 218 ms | - | 114 ms |
| A Device-tree view of 64 Fields (51 scalars, 13 structs of 64 B), with Batch | 191 ms (ReadMany + one Batch), 2 112 B | 218 ms, 2 452 B | 173 ms, 1 940 B, 2 exchanges |
| The same, NUCLEO | 265 ms (ReadMany + FieldRead each struct), 15 exchanges | - | 173 ms |

With Batch the gain is 8 bytes an item, about a tenth. Without Batch it is
one and a half to two times, but only with a larger reply budget: these replies
(1 186 and 1 198 bytes) exceed ReadMany's 514-byte reply body, and at 514
the structs would need three exchanges, not one. A device that can spare
that buffer can as well spare Batch's.

The cheaper path to most of it is no wire change at all: Batch on the
NUCLEO's image (125 ms against 114 ms above), and a client that treats a
Batch made only of reads as not mutating, so a read that times out is not
reported as an unknown outcome (finding 3). Decided on 14 November 2026:
ReadMany stays for scalars and enums; structs go by Batch where the device
has it (Client roadmap WL-6, PV-2).

## What a protocol change could add

Each of these would be an SDK change of its own, for the owner to decide. None
is recommended before the turnaround is measured on hardware and on TCP.

| Option | What it saves | What it costs |
| --- | --- | --- |
| **Device-pushed values** (a subscription), or only the values **changed since** the last | Every request and the wait between exchanges, not the latency. Largest on TCP and on slow devices. Built since ([DevicePushedValues.md](DevicePushedValues.md)). On a 115 200-baud link 1024 changing values pushed would still need about 1.1 s, in seven pushes where a connection has one, so only "changed since" fits 1 s, and only while most of them hold still; "Stale" must then follow a device heartbeat, not the last change. | The biggest change. A second transmit buffer on the device (about 2 KiB on the NUCLEO, whose one buffer replies now wait on); a lease the host renews, since a serial link gives no sign that the host has gone; coalescing or dropping when a TCP peer stops reading; the subscription's life with the session. |
| **A compact ReadMany reply** (status and value; the client already knows the IDs, order and widths) | 7 of 12 bytes an item: 1024 4-byte values from 1.6 s to 1.0 s of airtime at 115 200 baud. | A new reply form behind a capability; the reply no longer echoes IDs for the client to check. |
| **More items a request** (32 to 64) | Half the exchanges: 1024 values save about 0.02 s of turnarounds at 115 200 baud, and about 7 % of airtime. | A wire change: the limit of 32 is fixed at compile time and today's clients refuse more. The NUCLEO's 2048-byte buffers hold 64 items, not 128; the real cost is stack, since the per-call arrays grow with the limit. |
| **A member or slice read** (offset and length inside a Field) | Bytes when a few values of a large Field are watched: three 4-byte members of a 4 KiB struct take about 128 bytes instead of 4160, and can be read over a serial link that cannot carry the whole Field. | A new operation. The device still produces the whole value (getters return it whole), so it needs scratch for it or a walk by offset: wire bytes are saved, not processor time. |
| **ReadMany of any type** | 8 bytes an item against a Batch; on a device without Batch, an exchange for every struct after the first (worked out below). | A wire change behind a capability, a reply budget large enough for structs, and every client's portion planner by bytes. Not now: the owner, 14 November 2026, "if it is complex, do not complicate ReadMany for now". |

## Still to measure

All on test images and the demo device; nothing here touches production
firmware.

- **Another bridge.** What the board and its ST-LINK take is measured
  ([measure](../examples/nucleo_h7s3l8/measure/README.md)); a separate USB-UART
  adapter is not (its latency timer set - FTDI's default is 16 ms).
- **TCP.** The demo device's turnaround, and a packet capture around replies
  of about 500, 540 and 1100 bytes for delayed-acknowledgement stalls.
- **The Client at 1024 Watchlist rows**: processor, frame time, recording rate
  and database growth (Client roadmap WL-6).
