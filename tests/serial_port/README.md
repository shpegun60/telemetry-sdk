# A serial port, its thread, and the list of the ports

`SerialTransport` opens, reads and writes its port on a thread of its own, and
`SerialPorts` looks for the ports on another, since a driver may take seconds or never
come back. The ports here are the suite's own, so none of the computer is opened and it
runs on every system:

```sh
python3 -B tests/serial_port/run.py --build-dir /external/serial-port \
  --cobs-root /path/to/cobs --qt-prefix /path/to/Qt/6.12.0/gcc_64 \
  --cxx clang++-18 --sanitize
```

Each part is an argument of the program; without one all run. `--runs` repeats
`threads`, whose outcome depends on the moment.

## The bench

[`bench/`](bench) is a computer whose serial ports are inside the process: plugged in
and pulled out, taken, forbidden or slow to open, with a device, a silent one or a
talking one at the far end, and every byte on its way for as long as the baud rate says.
While a `SerialBench` exists its ports are those of the computer, for every transport and
every list of the program (`SerialComputer` in `lib/integration/qt/SerialPort.hpp`).
telemetry-qt-client builds these files into its own checks and puts its emulated device
behind them, so a change here is one there.

## `threads`: a driver that is slow, stuck, or gone with its thread

Its ports are simpler ones (`FakePort.hpp`), each with a driver of its own. What it asks
each time: nobody waits (250 ms is the most, where an idle computer
needs none), nothing is told after the transport's end, and the words say what is so.

- **A slow driver**: 1.5 s to open. `open()` returns at once, the event loop turns
  meanwhile, and a short `setTimeout()` does not end it.
- **A stuck driver** is given up; another port opens on the same transport; the
  transport goes while its driver hangs; the driver comes back and finds nobody.
- **A thread that ends too early**, while the port opens, just after, or later: it is
  said once, and the port opens again.
- **A device that is gone**, said three times by its driver and once by the transport;
  and news that come when the next port is opening already.
- **Opened again** while a request of the first opening waits for its answer: the next port
  has its own time, however slowly it opens, and a failure not said yet is not said of it.
- **One port twice**: refused at once while it is in use, waited for while it closes.
- **A request closed in the turn that sent it** never leaves, as before the port had a
  thread.
- **400 transports** that go, half of them closed before, at any moment of an opening
  and of a port that talks.
- **Lists of the files** (`LineFramer`), asked for twice, of 1 to 200 files: the device
  hears one from the start, each file comes once, and no page is longer than a frame.
- **Programs that end** (`ProgramEnds.cpp`), fifteen, each a process of its own: while
  the port opens, talks, closes, hangs, hangs and then comes back, or has lost its
  thread; with the transport destroyed before the application, or never. A driver that
  comes back in the very moment the program goes is tried 60 times: on Windows one program
  in twenty never ended, before its thread left the application's alone. That cause is
  looked at in two that end by `std::exit()`: nothing may be posted to the main thread then.
- **A program that unloads a library** with the SDK in it, which had used a port or the list,
  and ends: nothing of the library may be left with Qt (`Library.cpp`).
- **A program with such a library still in it**, whose drivers come back as it ends, 60 times
  for 64 ports and for 64 looks: on Windows the library is left when the other threads have been
  ended wherever they were, so it may wait for nothing they had. With the lock of the ports in
  use without a break three of four stayed for ever before; of the looks some in a hundred.

## The others

- `names`: one spelling of a port by the rules of Windows and of the others, each
  sentence of a failure with its port near the start, and the order of the list.
- `looking`: a driver that does not answer while the ports are listed. The next look is
  let in after 5 s and finds them, a late answer does not replace a newer one, and
  neither the list's end nor the program's waits - the last in processes of their own,
  60 of them for an answer that comes while the program goes.
- `link`: the framer's two rules (frames of an earlier connection, a list asked for
  again), then the transport under a real session: absent, taken, forbidden, silent,
  talking something else, another baud rate, two seconds to open, a driver that does not
  answer, the cable, a device that still pushes and one that falls silent. An answer
  0.13 s before its request's limit is taken, a read that gets none ends as `Timeout`, and
  the reason names the port. The owner's thread must not stand still for 500 ms in any of
  it. Opened again on another port, a transport keeps nothing of the device before. The port
  is free in the statement after `close()`, `disconnect()` and the transport's
  end.
- `pty` (Linux): the computer's own port, over a pseudo-terminal: absent, not permitted,
  taken, a rate that is not a usual one, opened by another right after `close()`, the
  cable.

It does not establish what a real driver does. What the computer's own port makes of a
driver's errors is in [serial_trace](../serial_trace/README.md), over PTYs, and the
rest is checked on a board.
