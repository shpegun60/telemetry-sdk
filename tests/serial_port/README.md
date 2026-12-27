# A serial port's thread

`SerialTransport` opens, reads and writes its port on a thread of its own, since a
driver may take seconds or never come back. This suite is about that thread, inside a
program that goes on and inside one that ends meanwhile. Its ports are its own
(`FakePort.hpp`), so no port of the computer is opened and it runs on every system:

```sh
python3 -B tests/serial_port/run.py --build-dir /external/serial-port \
  --cobs-root /path/to/cobs --qt-prefix /path/to/Qt/6.12.0/gcc_64 \
  --cxx clang++-18 --sanitize
```

What it asks each time: nobody waits (250 ms is the most, where an idle computer
needs none), nothing is told after the transport's end, and the words say what is so.

- **A slow driver**: 1.5 s to open. `open()` returns at once, the event loop turns
  meanwhile, and a short `setTimeout()` does not end it.
- **A stuck driver** is given up; another port opens on the same transport; the
  transport goes while its driver hangs; the driver comes back and finds nobody.
- **A thread that ends too early**, while the port opens, just after, or later: it is
  said once, and the port opens again.
- **A device that is gone**, said three times by its driver and once by the transport;
  and news that come when the next port is opening already.
- **One port twice**: refused at once while it is in use, waited for while it closes.
- **A request closed in the turn that sent it** never leaves, as before the port had a
  thread.
- **400 transports** that go, half of them closed before, at any moment of an opening
  and of a port that talks.
- **Lists of the files** (`LineFramer`), asked for twice, of 1 to 200 files: the device
  hears one from the start, each file comes once, and no page is longer than a frame.
- **Programs that end** (`ProgramEnds.cpp`), thirteen, each a process of its own: while
  the port opens, talks, closes, hangs, hangs and then comes back, or has lost its
  thread; with the transport destroyed before the application, or never.

It does not establish what a real driver does. What the computer's own port makes of a
driver's errors is in [serial_trace](../serial_trace/README.md), over PTYs, and the
rest is checked on a board.
