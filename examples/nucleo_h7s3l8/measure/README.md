# What the protocol costs this board

A firmware that is measured and not used: hundreds of values, each of which says its own place, and meters for what it cost the
processor to send them. It is for whoever changes the protocol or the device's side of it. A device of your own begins with
[my_device](../my_device/README.md).

## Two images

All of it does not fit 64 KiB of flash, so there are two. Both have the meters, the pushes of up to 300 values and the loop of
every other image; `blocks` pushes single members, and single elements of `Wave`.

| `NUCLEO_MEASURE` | Values | Flash, left of 65,536 |
| --- | --- | ---: |
| `scalars` | 300 `f32`, each a Field: `s0/V00` to `s5/V49` | 3,224 |
| `blocks` | 19 structs of 16 `f32`, `blocks/B00` to `B18`; `arrays/Part`, 500 in one Field; `arrays/Wave`, 1,024, which no frame of a serial line takes. The same as input registers of the SDK's Modbus server: 0 to 607 the blocks, from 608 on `Wave` and then `Part` | 13,684 |

The value at place *n* is 1 + *n* / 2, in the scalars, in the blocks one after the other and in the arrays alike, so one that
arrives under another name is seen.

## The meters

`meter/Take`, `Answer`, `Push`, `Send`, `Turn` and `Turnaround` are structs of `Times`, `Least`, `Mean` and `Most`; all but the
first in cycles of a processor of `meter/Clock`, 600 MHz. `meter/Reset` begins them anew and `meter/Hold` ends them, so that who reads them
is not in them. With Modbus RTU they begin and end by themselves, for it cannot say so.

| Meter | From | To |
| --- | --- | --- |
| `Take` | the driver has bytes of a frame | the frame is whole, its check sum too |
| `Answer` | the request is there | the reply is made |
| `Push` | a push is due and the line free | its Fields are read and its frame is made |
| `Send` | the reply or the push is made | it has its check sum and the line has begun with it |
| `Turn` | one turn of the loop | the next one. `Most` is the longest time it did not look at the line |
| `Turnaround` | the end of the last byte in | the first byte of the reply out |

What is in them that one would not think:
- **`Turnaround` beside pushes is the line's time and not the device's.** A request that comes while a push is on its way waits for the
  end of it, up to 108 ms for one of 300 values at 115,200 baud. Without pushes it is the device's: 0.04 to 0.45 ms, of
  which the UART takes 87 µs, or 11 at 921,600 baud, to notice that no byte follows.
- **`Turnaround` of Modbus RTU is a silence of 1.75 ms**, the standard's own rule: 3.5 characters up to 19,200 baud, and above
  that always 1,750 µs. So it is the same at 115,200 and at 921,600 baud, and no slowness of the server, which answers in 20 to 120 µs.
  An exchange has it twice, for the master waits as well: 17.5 of the 34 ms that 300 values in a row take at 921,600 baud.
- **The most of `Answer` beside pushes was the subscription** in the tables below, written at the beginning and to renew its lease: 1.9 ms for 167
  values, while an ordinary answer takes 0.03. Each of its IDs was compared with all before it. Since SDK 1.8.0 it is a list, written once.

Interrupts that come meanwhile are in all of them. The SDK's Modbus server reckons its check sums by itself, so there both are in
`Answer`: compare `Take`, `Answer` and `Send` together. `meter/Milliseconds` is the board's clock, to be pushed among the values: how
old a value is when it arrives.

## The line

`line/Talk` says what the line speaks from the end of its answer on, `Telemetry` or `ModbusRtu`, at which rate, and for how many
seconds. Then it is telemetry at 115,200 baud again, whatever happened, so a board is never lost to a program; an image of another rate (`-Baud`) is refused
when it is built. `line/Echo` is a value to write
and to read back. Modbus RTU is in the image `blocks` alone. Its server is [the SDK's](../../../doc/user/ModbusServer.md); [Loop.hpp](Loop.hpp) has the framing, which is a wait: a frame is
what came between two silences of 1,750 µs, as the standard says for rates above 19,200, and no byte on its way. The unit answers every address.

## What it was

On 1 January 2027, with SDK 1.6.0 and what was on its way to the next: [the whole tables](Base.md). `f32`, whole sets a second; the row with the gaps read along is of 2 January:

| | 10 | 50 | 300 | 300 at 921,600 baud |
| --- | ---: | ---: | ---: | ---: |
| Fields, read | 46 | 11.8 | 2.0 | 13.5 |
| Fields, pushed; of 300 167, and 133 read | 72 | 18.0 | 2.3 | 15.9 |
| **the same as a list, since SDK 1.8.0** ([2 January](Lists.md)) | **100** | **46.5** | **9.2** | **72.6** |
| Members of structs of 16, read | 76 | 27 | 6.8 | 50 |
| Elements of a `float[500]`, read | 5.5 | 5.5 | 5.5 | 40 |
| Modbus RTU, in a row of registers | 120 | 45 | 7.7 | 29.5 |
| Modbus RTU, here and there, the gaps read along | 87 | 23 | 3.9 | 15.3 |
| Modbus RTU, here and there, one request a value | 19 | 3.7 | 0.6 | 0.8 |

- **The line is nearly all of the time.** An answer costs the processor 42 µs for 10 values (taken, answered and sent) and 360 for 300 in
  structs, a push of 50 values 106 and of 167 some 340. As a list 50 are 47 and 300 are 238. 240 bytes are 20,800 µs of a line of 115,200 baud.
- **Here and there** is every second value of an array. A good master reads the gaps along, 31 such values in a request, and that is the row
  to hold beside the Fields, which may lie anywhere. One request a value is the worst way to ask, and the only one for values more
  than 125 registers apart.
- **Beyond its bytes** an exchange takes 0.7 to 1.4 ms for Fields, and up to 3 for a full frame of 2,000 bytes at 921,600 baud. Of a reading
  of Fields the board has 0.06 to 0.19 of it, the USB bridge and the computer the rest. Modbus goes a shorter way through the
  computer than telemetry: [what that may be worth](../../../tests/wire_cost/README.md#a-board-that-says-what-it-cost-it).
- 921,600 baud go over this ST-LINK without a fault. How often a second differs there by up to 20 % between two runs of one night, at 115,200 by 5 %:
  [Base.md](Base.md#with-the-gaps-read-along).

## Build

```powershell
examples\nucleo_h7s3l8\Build.ps1 -Measure scalars -CobsRoot C:\path\to\COBS -OutputDirectory C:\artifacts\measure-scalars
```

or CMake with `-DNUCLEO_MEASURE=scalars`. Nothing is written to a board by it.

## Measure

[tests/wire_cost](../../../tests/wire_cost/README.md#a-board-that-says-what-it-cost-it) has the program for it: 10, 50 and 300 values read, pushed and by Modbus RTU, at
115,200 and 921,600 baud, each for half a minute, and what the meters say of each.

```
wire_cost --port COM3 --runs 30
```

What these images do is checked on a computer, without a board: [tests/Measure.cpp](../tests/Measure.cpp).
