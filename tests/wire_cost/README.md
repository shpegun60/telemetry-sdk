# What the protocol costs on the wire

[table.md](table.md) says how many bytes and exchanges it takes to watch 10, 50 or 300 values, to
write one, to send a Command or a Batch, to carry a file and to open a device, over a serial line
and over TCP; and what comes of a line that damages a byte now and then. This suite counts all of
it and fails when the table says something else. It needs no board.

```
python tests/wire_cost/run.py --build-dir <empty folder> --cobs-root <cobs> --qt-prefix <Qt>
```

Building takes a few minutes, counting some 40 seconds.

## What is counted

One program holds both ends: the SDK's `ConnectionSession` on its `SerialTransport` or
`TcpTransport`, used from the owner's loop as an application uses it, and a real
`tcp::DeviceServer` ([Watched.cpp](Watched.cpp), [Opened.hpp](Opened.hpp)). The serial line is a
port of this program's own with a COBS endpoint behind it ([SerialBoard.cpp](SerialBoard.cpp)), TCP
is the SDK's `DeviceListener` on this computer ([TcpBoard.cpp](TcpBoard.cpp)). Between the two
stands a tap ([Tap.hpp](Tap.hpp)) that counts where the bytes are handed over.

The device's clock stands still unless a scenario lets it go on, so a push falls due when the
scenario says so, and two runs count the same. The values are cut into requests as the client's
Watchlist cuts them: scalars by ReadMany, of a struct the whole Field and several structs in one
Batch. Pushed are all of them, each Field, member or element for itself, in one push.

`run.py` also holds every row of the values watched against the formulas of
[ReadCost](../../doc/ReadCost.md). When only the formulas fail, that page is to be put right.

## How to read the table

- **Bytes to the device, from it**: all of them, the COBS framing of the serial line included. What
  TCP/IP or a USB adapter adds is not.
- **Exchanges**: requests with their replies. Only one is on its way at a time, so each costs a
  wait beside its bytes.
- **Share that is values**: 4 bytes for each `f32` of all the bytes. The rest is numbers, lengths
  and headers.
- **Reckoned ms**: not measured. Ten bits a byte at 115 200 baud and 1.5 ms for each exchange,
  which a NUCLEO-H7S3L8 took through its ST-LINK with SDK 1.6.0 and a program that never sleeps
  ([ReadCost](../../doc/ReadCost.md)). For another rate take the bytes and the exchanges and do the
  same sum. That holds while requests and replies take turns. Where pushes go beside them the time
  is that of a line in [Tap.hpp](Tap.hpp) that carries each way by itself, as a UART does.
- **How long a person waits**: from the press to the last answer at a hundred moments that chance
  chose. Beside readings it waits for the portion that is on its way, beside pushes for the one that has just begun.
- **A file beside pushes**: from the device the two share one way, and a push goes out between two
  pieces; to the device they have a way each, and nearly all pushes come.
- **Damaged bytes**: each byte is replaced by another with the likelihood given, from a seed that
  stays the same. What is counted there is an order of size: any change of the traffic moves every
  damage after it. What is reckoned below it comes from the likelihood and not from the seed.
- **What stands still after one damaged reply** is measured by the clock. It says "under 1" and
  "stays" since the client asks a lost reading again; before that it said 30 s and "ends".
  [tests/lost_answers](../lost_answers/README.md) holds how it asks.

## How to renew it

A change that is meant to cost another number of bytes renews the table in the same pull request:

```
python tests/wire_cost/run.py --record --build-dir <empty folder> --cobs-root <cobs> --qt-prefix <Qt>
```

Look at the difference before it is committed, and say in the pull request why each row moved.

## Times, by hand

The same program measures times against a device that is there. It is never run in CI.

```
wire_cost --port COM3 --baud 115200
wire_cost --host 192.168.1.20:5577
```

It prints the middle one of a hundred, and what 95 and 99 of them stay under: from Connect to the
first value, a round of 10, 50 and 300 values (or as many Fields of 4 bytes as the device has), and
from one push to the next as fast as they come. It only reads and subscribes. More has to be named:

| Option | What it does |
| --- | --- |
| `--write PATH` | writes this Field 200 times with the value it holds |
| `--command PATH` | sends this Command, one without an argument, 200 times |
| `--read-file PATH` | reads this file once |
| `--write-file PATH` | writes 64 KiB of `0x55` over this file |
| `--times N` | another number than 100 of each, and twice that of a write or a Command |

### A board that says what it cost it

With an image of [examples/nucleo_h7s3l8/measure](../../examples/nucleo_h7s3l8/measure/README.md) on a NUCLEO-H7S3L8 the same program runs
10, 50 and 300 values in every way that the image knows, each for so many seconds and at each rate:

```
wire_cost --port COM3 --runs 30 --rates 115200,921600
```

Every value says its own place there, and one that comes under another name is counted as false. It prints two tables: the times, and
what the board's meters say of taking a request, answering, pushing and sending.
- **Pushed** is as fast as the line carries it, but never more often than every 10 ms, the least period that a `DeviceServer` offers: 10
  values at 921,600 baud could come more often. Where not all values have room in one push, the rest is read beside
  it, at a period at which both keep pace.
- **A push's age**: the board's clock stands in each push. How old one is cannot be known, for the two clocks have no common
  beginning, but how much its age differs can: between the youngest and what 95 of 100 stay under.
- **Modbus RTU** is asked by a master of this suite's own ([Rtu.hpp](Rtu.hpp)), with the standard's silence of 1,750 µs between two
  frames. *In a row* are the registers of a block. *Here and there* is every second value of an array: a good master reads the gaps
  along, as long as they cost less time than another request, and that is the row to hold beside ours. *One request a value* is
  for who reads them one by one, and for values more than 125 registers apart.
- **The two do not go the same way through the computer.** That master reads and writes the port itself, in the program's own loop.
  Telemetry goes through the `ConnectionSession` and the thread of the port, as in any program. What is left of an exchange after the line,
  the silences and the board's own time was 0.2 to 0.35 ms for Modbus and 0.4 to 0.9 for telemetry at 115,200 baud, and 0.3 to 0.5 against
  0.8 to 2.7 at 921,600. So the comparison is not too kind to ours.
- An answer that the line loses is asked for again by the session, as in any program: it is counted, and its round takes the time it took. A
  connection that ends of it is counted too, and the run goes on with the next one; beside pushes it ends the program, and what was
  measured until then is printed. So does a lost answer to one of the two Commands around each run: nobody sends a Command twice.

What a board gave on 1 January 2027 is kept in [Base.md](../../examples/nucleo_h7s3l8/measure/Base.md), for a change to be held against; what the
pushes of SDK 1.8.0 gave beside those of 1.7.0, in [Lists.md](../../examples/nucleo_h7s3l8/measure/Lists.md).

[SoftBoard.cpp](SoftBoard.cpp) is the same image in a thread of a program, behind a line that takes its time: `soft_scalars 1` and
`soft_blocks 1`. `run.py` runs both for a moment. Their meters say nothing of a processor.

Without a device, `wire_cost --serve 5577` is one, on this computer only. Started on Linux, its
way is made longer with `tc`:

```
sudo tc qdisc add dev lo root netem delay 10ms    # 10 ms each way: 20 ms for an exchange
wire_cost --serve 5577 &
wire_cost --host 127.0.0.1:5577 --write Motor/Setpoint --command Motor/Start \
    --read-file /logs/record.bin --write-file /config/record.bin
sudo tc qdisc del dev lo root
```

Git Bash on Windows changes a path that begins with `/`: set `MSYS_NO_PATHCONV=1` there.
