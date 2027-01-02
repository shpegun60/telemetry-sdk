# DeviceServer buffers against the Model

A `tcp::DeviceServer` knows its Model and its two buffers when it is compiled. A
host splits a Batch and a ReadMany to what the device announces, but one write,
one call or one read goes whole; a buffer too small for it would only show on
the first such request, as a closed connection. So it does not compile.

```sh
python tests/device_server_buffers/run.py --build-dir build/device-server-buffers
```

`Buffers.cpp` has seven small Models, each with one thing that asks for the most
bytes: a Field written, a Field only read, the arguments of a Command, the request
and the reply of a Service, nothing large (the smallest Batch), and pushes, which ask
for 36 bytes of `rxBytes` and no more. `run.py` compiles each of them

- with exactly the bytes needed, and runs it: the largest request is carried out;
- with one byte less in `rxBytes`, then in `txBytes`: refused, and the message
  names the option and `.partOfModel` and shows the bytes given and needed;
- with one byte less and `.partOfModel = true`: compiled and run as SDK 1.0.2
  did it, and the link still answers what fits.

`Offered.cpp` is a device that pushes 160 Fields, with 2,048, 512, 128 and 44 bytes to
receive in: `subscribe.bin` says 160 each time, and how long a piece of the list may be. A
`BasicListSubscriber` given that capability writes the list in 2, 4, 18 and 81 pieces, one
push carries all of it, and one value more it refuses itself.

`--sanitize` for Clang, `--arm-cxx` for the same refusals on Cortex-M7, `--msvc
cl.exe` (in its prepared environment) for the refusals with Visual C++. No Qt and
no board.
