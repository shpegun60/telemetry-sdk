# The generated Static client over TCP

The device side has a ready `DeviceServer`, the Dynamic client a ready
`connectTcpReference`. This is the third path: the C++ client **generated** from
your own model - `device.read<"pump/Settings">(callback)` with the real types -
reaching a `DeviceServer` over TCP. Everything here is built and run by
[`tests/static_client_tcp/run.py`](../../tests/static_client_tcp/README.md) on
127.0.0.1; no board.

| File | What it is |
| --- | --- |
| [Model.hpp](Model.hpp) | The device's model: a struct Field with a setter, a read-only Field, a Command, a Service. |
| [Emulator.cpp](Emulator.cpp) | The device side on a computer: `tcp::DeviceServer` behind `qt::DeviceListener`. `--descriptor FILE` writes the generator's input. |
| [StaticClient.cpp](StaticClient.cpp) | The client: transport, admission and the packet pump, about 60 lines of wiring. |
| [CMakeLists.txt](CMakeLists.txt) | Against an installed SDK: components `device host qt_device_server qt_tcp_transport`. |

## 1. The descriptor for the generator, from your own model

The generator reads a binary descriptor. The one the device serves is the one to
generate from, and the server holds it ready:

```cpp
using Server = telemetry::integration::tcp::DeviceServer<pump::model>;
const auto& bytes = Server::packedDescriptor;   // write these bytes to pump.bin
```

`Emulator.cpp --descriptor pump.bin` does exactly this. (The generator's UDP
fetch in [CodeGenerator.md](../../doc/codegen/CodeGenerator.md) is for a device that
serves it that way; a `DeviceServer` does not.) Then:

```sh
python3 -m tools.telemetry_codegen generate pump.bin --targets cpp --namespace pump_api --output pump-sdk
```

The client includes `pump_api/ClientBindings.hpp` from `pump-sdk/cpp`.

## 2. The three pieces of the client

`StaticClient.cpp`, in the order it states them:

1. **Transport.** `qt::TcpTransport::setTarget(host, port)`, then
   `open(Opening::encoded(session))`: it connects, reads the device's descriptor
   and writes the session.
   `session` is any nonzero number, one per connection.
2. **Admission.** `descriptorReceived` carries the descriptor's bytes. Pass its
   first 64 bytes to `client.admit(header, session)`: the generated client
   compares the fingerprint with the one it was generated from and refuses a
   different device. Submit requests only after it returns `Ok`.
3. **The packet pump.** On every turn of the event loop: `client.process(now)`;
   take `client.nextPacket()`, `transport.stage(packet)` (a copy),
   `client.prepareHandoff(...)` and `transport.sendStaged()`. The transport's
   `packetAccepted` goes to `client.onSendAccepted(...)` and its
   `packetReceived` to `client.onReply(...)`. The rules behind these calls are
   in [AsyncClient.md](../../doc/client/AsyncClient.md#packet-port-and-time).

Requests can be queued at once (up to the queue size, 16 here); they are sent
one after another and complete in order. A refusal that needs no device - a
write to a read-only Field, a wrong state - comes back in the returned
`Submission`, nothing is sent. A refusal by the device (`InvalidValue`) comes in
the callback's result.

## Run it

```sh
python3 tests/static_client_tcp/run.py --build-dir /external/static --qt-prefix /path/to/Qt/6.12.0/gcc_64
```

It installs the SDK with the four components, builds the emulator, writes the
descriptor, generates, builds the client, then starts the emulator on a free port
and runs the client against it.
