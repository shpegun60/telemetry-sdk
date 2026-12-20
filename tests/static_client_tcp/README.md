# The Static client over TCP

`run.py` builds and runs [examples/static_client_tcp](../../examples/static_client_tcp/README.md)
against an installed SDK: the device model, its descriptor written by the
`DeviceServer` itself, the C++ SDK generated from that descriptor, and the
generated client talking to the server on 127.0.0.1 (a free port). It needs Qt
Core and Network, CMake, Ninja and Python 3.10; no board, no other address.

```sh
python3 tests/static_client_tcp/run.py --build-dir /external/static --qt-prefix /path/to/Qt/6.12.0/gcc_64
```

It fails unless the client reports its checks (a read, a write, a write the
device refuses, a read through a handle, a Command, a Service, a read-only write
refused before sending) and the device reports the writes it received.
