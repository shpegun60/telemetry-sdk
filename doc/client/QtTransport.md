# Optional Qt transports

The SDK owns the reusable transport boundary, Resource discovery and UART
adapter under `lib/integration/qt`. They are independent of QML, GUI models and
Workbench policy. The Inspector and the serial console use these same classes.

Two optional CMake components keep their dependencies explicit:

| Component | Public dependencies | Responsibility |
| --- | --- | --- |
| `qt_transport` | Qt Core, Client, `files_client` and Resource/Encoded wire contracts | `DeviceTransport` signals and sequential `DescriptorBootstrap` |
| `qt_serial_transport` | `qt_transport`, Qt SerialPort | COBS framing, owned staged TX, serial discovery and absolute exchange deadlines |

Both are excluded from the default SDK build. The portable modules never search
for Qt, SerialPort or COBS. Source builds of the serial component require the
existing external COBS checkout, qualified at revision
`da93b2fc21c9bf098e3784c15c39df84f882ee67`:

```sh
cmake -S /path/to/telemetry-sdk -B /tmp/sdk-qt -G Ninja \
  -DTELEMETRY_COMPONENTS=qt_serial_transport \
  -DCOBS_ROOT=/path/to/cobs -DCMAKE_INSTALL_PREFIX=/tmp/sdk-prefix
cmake --build /tmp/sdk-qt --target install
```

The SDK compiles the existing COBS encoder/decoder into its serial library and
installs their license. Its public headers and exported include paths expose no
COBS types or source paths. No second framing engine or COBS package is added.

An installed consumer needs only the prefix and a matching Qt installation:

```cmake
find_package(Telemetry 1.6.0 EXACT CONFIG REQUIRED COMPONENTS qt_serial_transport)
target_link_libraries(application PRIVATE Telemetry::qt_serial_transport)
```

```cpp
#include <integration/qt/SerialTransport.hpp>

telemetry::integration::qt::SerialTransport transport;
transport.setTarget(portName, 115200);
transport.open(telemetry::integration::qt::Opening::descriptorOnly());
// Or admit the device's Encoded profile under a session of the host's:
// session.bin when the device lists it, else the epoch profile's own session.
transport.open(telemetry::integration::qt::Opening::encoded(nextSession));
```

After `descriptorReceived()`, the session to send under is the one
`readManyCapability()` names; `epochSession()` says whether the device chose it.
See [DeviceFileConventions.md](../DeviceFileConventions.md#over-a-serial-link-qtserialtransport).

Use explicit `COMPONENTS` selection so the package can discover only the Qt
modules the consumer needs. A client-only consumer of the same installed prefix
does not need Qt. Normal Qt `signals:` and `slots:` keywords remain available;
the libraries do not export `QT_NO_KEYWORDS` or `QT_NO_FOREACH` definitions.

`DeviceTransport::stage()` copies the offered packet into transport-owned storage.
The owner must authorize `prepareHandoff()` before `sendStaged()` and route
accepted/reply signals through its existing client loop. There is one existing
FIFO; this adapter adds no request scheduler, automatic mutation retry or
exactly-once promise. Discovery obtains owned Descriptor/capability bytes. The
caller validates them and admits its session. `DescriptorBootstrap` is the Qt
face of `files::DescriptorDiscovery` (`<integration/files/Discovery.hpp>`),
which runs the same discovery without Qt or heap: it keeps the descriptor in a
`QByteArray` and the listed paths in a `QStringList`. It moves but does not
copy.

On a serial line `SerialTransport` asks again by itself for a reading whose answer was lost
([what, and how](QtConnectionSession.md#an-answer-that-the-serial-line-lost)). For a loop of your own that means:

- **Ask `gaveUp()` in each turn while a request is out.** True says that its answer will not come: the
  device has been silent for 10 s, or the line lost the answer three times. Nothing else tells you before the
  exchange's own time is over; `ConnectionSession` ends the request with `Timeout` then. Only what is
  asked again is given up so: a write, a Command, a Service or a piece of a file waits its whole limit.
- **A packet that you give again keeps its number.** On the line the numbers may be others than yours, for
  the probes take some between; the answer comes back under yours. One that was given before goes out under
  the number it had, so the device refuses it if it had it already, over serial and over TCP alike. A write
  that `RetryingEncodedBackend` sends again is done once at the most. **It costs the connection**, as it always
  did: the device answers such a packet with nothing, and a TCP connection it closes at once, while a serial one
  ends when the packet's time is over. So let a backend send again only after longer than an answer ever takes; on a
  serial line `SerialTransport` finds a lost answer by itself, and needs no second one behind it.
- `packet.limitMs` is the limit that the request was given. `DeviceClient` fills it in; zero, in a packet of your
  own making, counts as none.

`close()` retires local staged TX, driver state and posted callbacks.
`locallyQuiescent()` describes local transport ownership; it does not prove that
a remote RPC mailbox has closed. Application recovery must still meet the
client/backend's remote closure contract.

### A serial port that is slow, taken or gone

A driver may take seconds to open a port - a Bluetooth one whose device is off - or
never come back. So the port has a thread of its own, and the program does nothing for
it: `open()` returns at once, and what came of it arrives as `transportError()`, in a
sentence for a person.

| What happened | What it says |
| --- | --- |
| No such port | There is no port COM6 now. Is the device plugged in? |
| Another program has it, or this one | COM6 is in use by another program. Close it there, then connect again. |
| No right to it (Linux) | You may not open /dev/ttyACM0. Add yourself to the dialout group (sudo usermod -aG dialout $USER), then log out and in again. |
| Its driver does not take the baud rate | COM6 does not work at 250,000 baud. Choose another baud rate. |
| It did not open in 8 s | COM6 is not opening: its driver does not answer. Unplug the device and plug it in again; a Bluetooth one must be on and near. |
| Open, and nothing came back | No answer on COM6. Is the device running, and at 115,200 baud? |
| Something else came back | Not a Telemetry device on COM6: something answers, but not in the Telemetry protocol. Check the port and the baud rate (115,200). |
| Connected, then no answer | The device on COM6 stopped answering. Connect again when it runs. |
| Connected, and the answer to one reading was lost three times, while the device does answer | The line on COM6 loses answers: a value was asked for three times and did not arrive. A shorter or a shielded cable helps, or a lower baud rate. |
| Connected, then an answer nobody asked for | The device on COM6 gave an answer that cannot be read. Connect again; if it stays so, restart the device. |
| The cable came out | COM6 is gone. Was the cable pulled out, or the device switched off? |

- **After `close()` the port is free**, and so it is after the transport's end and after
  `ConnectionSession::disconnect()`: the next statement may open it itself, for a boot
  loader say. `close()` waits for the driver to let it go, 0.1 s at most each time. One that takes
  longer keeps the port until it is through: another opener is refused until then and tries
  again, while the next `open()` of a `SerialTransport` in this program waits for it by
  itself. A port that is closed while it is still opening is not waited for.
- **A driver that hangs holds nobody.** Another port opens meanwhile, on the same
  transport too, and the program ends. The port it holds stays taken until it lets go.
- **The end of the application** closes every open port and gives their drivers half a
  second at most for it. A transport that is still there afterwards has no port any more.
- **A library of yours with the SDK in it**, a plugin, may be unloaded once its transports and
  lists of ports are gone and the event loop has turned since, so that their threads have
  ended. Not while a driver still holds one: its thread would come back to code that is gone.
  And on Windows a program that ends by `std::exit()`, while a driver holds a port or a look of
  such a library, may stay for ever: let the application object go first.
- **How long an answer may take** while the device is found out follows the baud rate: the
  time its bytes need, and five seconds for the device. `setTimeout()` replaces it for
  exchanges that carry no request; it does not bound the opening of the port. Afterwards
  a request has its own limit.
- **An answer that the line lost is asked for again** once the device has a session
  ([what is, and what never](QtConnectionSession.md#an-answer-that-the-serial-line-lost)).
  A device that answers nothing at all is given up after ten seconds. A medium of your own
  on `LinkTransport` does the same once it says, in `doubtMs()`, how long its bytes take.
- **The signals come from the event loop**, never from inside `open()`. Until the port has
  opened `peerAddress()` is empty and `locallyQuiescent()` is false.

### Which serial ports there are: `SerialPorts`

```cpp
#include <integration/qt/SerialPorts.hpp>

telemetry::integration::qt::SerialPorts ports;
connect(&ports, &SerialPorts::changed, this, [&] {
    for (const auto& port : ports.ports())
        add(port.name, port.description, port.usb); // "COM6", "STMicroelectronics STLink ...", true
});
ports.look(); // when the list is shown, and every two seconds, say, while it is
```

- `look()` returns at once: the list is made on a thread of its own, and a driver that does
  not answer holds that thread and nothing else. The next look is let in after 5 seconds then.
  `look(100)` waits for the answer, 0.1 s at most, for code that needs the list in its next line.
- `changed()` comes after the first look in any case, with no port too, and later only when
  the list is another. Ports on USB, as a device usually is, are first.
- `portName()` turns what a person typed into the one spelling of a port: "com6" into COM6,
  and into `/dev/ttyACM0` a "ttyACM0" elsewhere.
- On one computer with Windows 11 and one port, a look took 13 to 18 ms the first time in a
  program and 9 to 17 ms after that (27 December 2026); a driver that hangs has no such limit.

It [may still change](../ReleaseNotes.md#what-may-still-change).

`SerialTransport::maxBodyBytes()`, `minBaudRate()`, `maxBaudRate()` and
`exchangeTimeoutMs()` expose the existing bounded profile without exposing COBS.
The canonical Qt-free profile is
[`integration/serial/Profile.hpp`](../../lib/integration/serial/Profile.hpp), shared
with the firmware and host tests. Its geometry, CRC and timeout formula are
unchanged. The private profile is not installed as a Qt public header.

The Qt transports are CMake components only (`qt_transport`, `qt_serial_transport`).
The serial component requires `COBS_ROOT`, given to CMake or set by your project before `add_subdirectory()`, and compiles the same source files into the application.

This extraction changes the former example-only include paths and namespace.
There are no compatibility forwarding headers. Historical hardware receipts
retain their original source identities; moving these sources does not qualify
a newly built firmware on a physical board.
