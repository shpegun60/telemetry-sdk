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
Batch, pushed as far as one subscription goes and the rest read.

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
  chose. A press waits for the portion that is on its way, and behind a push that has just begun.
- **A file beside pushes**: from the device the two share one way, and a push goes out between two
  pieces; to the device they have a way each, and nearly all pushes come.
- **Damaged bytes**: each byte is replaced by another with the likelihood given, from a seed that
  stays the same. What is counted there is an order of size: ten seeds, the table's among them, ended
  22 to 38 connections where it says 27, and 6 to 19 where it says 7. Any change of the traffic moves
  every damage after it. What is reckoned below it comes from the likelihood and not from the seed. The waits in this part are shortened; the seconds a program really waits are
  measured apart, by the clock, and stand under "What stands still after one damaged reply". A
  client that asks a reading again shows there: the wait gets short and the connection stays.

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
