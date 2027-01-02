# NUCLEO-H7S3L8 Inspector device over ST-LINK VCP

This is a standalone, maintained demonstration for **STM32H7S3L8H6** on
NUCLEO-H7S3L8. It has no Ethernet, Qt, RTOS, fiber scheduler or RPC mailbox.
The `while (1)` owner composes the existing external COBS UART DMA driver,
COBS fixed pools, Telemetry Model, Resource provider and Encoded dispatcher.
The example does not modify the instrument firmware or either existing H7S
bench project. Published voltages are demonstration constants, not ADC readings.

USART3 uses **PD8 TX / PD9 RX**, GPDMA1 channel **10 TX / 11 RX**, 115200 baud,
8 data bits, no parity, one stop bit and no flow control. These pins connect to
the board's ST-LINK VCP under its standard solder-bridge routing. The driver uses
normal ReceiveToIdle DMA with chunk switching, not a second DMA implementation.
UART and RX DMA share preemption priority 5. HSE is 24 MHz; the configured core
clock is 600 MHz, AXI 300 MHz and APB1 150 MHz, matching the local H7S bench.

**To put your own Fields, settings and Commands on the board, start with
[my_device](my_device/README.md)**: one file to edit and one file to double-click. It is this
same firmware with another Model. **[showcase](showcase/README.md)** is the second such device, with something to
show: waves, a spectrum, a motor and a value of every type, values that the board sends by itself, and its settings
as a file. [measure](measure/README.md) is for whoever changes the protocol: what it costs the processor, and Modbus RTU beside it.

## Wire profile and ownership

The shared [Profile.hpp](../../lib/integration/serial/Profile.hpp) selects
`cobs::Format<crc::Crc16Bitwise, 2048>`: a two-byte little-endian body length,
ordinary payload, existing CRC16 and COBS delimiter. Each decoded body is one
unchanged Resource request/reply or TEQ1 request/reply. There is no route byte,
TCP stream framing, RPC header, new wire operation or automatic resend.

The board serves the SDK's [`DeviceServer`](../../lib/integration/tcp/README.md#the-ready-way-deviceserver)
fed with `receiveFrame()`, one decoded frame at a time - the profile TCP devices
serve, so `SerialTransport::open(Opening::encoded(session))` opens it as `ConnectionSession`
opens a TCP device. The host's write of its session to `/telemetry/session.bin`
(once a connection) begins the connection and ends the one before; FieldRead,
ReadMany and Batch then carry that session, each request id once. A frame that
is not exactly one acceptable request gets no reply and the link stays.

The supported profile is one exclusive, sequential host: one outstanding
exchange and no later bytes from a retired producer after fresh bootstrap starts.
The Model has no Commands or Services and all Fields are read-only: a Field write
is answered `ReadOnly`, a Command or Service `NotFound`, and the descriptor and
capability files cannot be written. The only writable file is `session.bin`.

[ServerLoop.hpp](ServerLoop.hpp) pops at most one complete COBS packet per step.
It does not dispatch while any of these remain: the UART's physical TX borrow,
the COBS endpoint's unreclaimed TX lease, or its single pending reply. A fresh
LIST therefore cannot overtake old published RX work or old UART transmission.
Providers execute synchronously; there is no deferred work or execution queue.
A read still in the queue when the next discovery arrives is answered under the
old session first; once the next host has written its own, the old session reads
nothing.

A fresh **validated bootstrap transcript**, including LIST, can establish an
old-work drain boundary only under that restricted host/server profile. Closing
a COM port or clearing an OS buffer does not prove remote closure; Resource
replies have no transaction identity. The host's recovery/admission policy must
retain that distinction. This example does not promise reliable mutation or
exactly-once execution across reconnect.

The entire Uart object and COBS pool live in AXI SRAM `.bss` at `0x24000000`,
accessible to GPDMA. I/D caches are enabled. RX chunks fill aligned 32-byte cache
lines; the existing driver invalidates RX and cleans TX. DMA storage never lives
in DTCM. The COBS endpoint owns transmitted encoded bytes until the driver reports
physical release, normally UART TC after the last stop bit, including error
recovery. An exhausted DMA counter alone does not release the lease. Main owns
parsing/dispatch; interrupt callbacks only drive the existing UART state machine.

## Descriptor and demonstration fields

LIST discovers `/telemetry/descriptor.bin`, `session.bin`, `read-many.bin` and
`batch.bin` - the profile's files, in that order - then `identity.bin` and the
demo's own `/device/version.bin`. Clients discover each index and read full sizes
using STAT and cursor READ. TEQ1 bytes are unchanged.

`identity.bin` says which board this is. `main.cpp` reads the chip's own number,
`HAL_GetUIDw0()` to `w2()`, and [Protocol.hpp](Protocol.hpp) makes the ID of it, so
two boards with this firmware are two devices to a client
([why it matters](../../doc/user/GettingStarted.md#step-11-say-which-device-it-is)).
It is read before `board_init()` switches the caches on, as ST's HAL asks, and so is the
calibration of the chip's thermometer, which `my_device` and `showcase` show.

The model is a group tree, `Model{measure, device}`, of two Fields-only groups;
[Protocol.hpp](Protocol.hpp) checks each ID against its path
(`idOf<model, "device/Counter">()`).

| Field | Endpoint ID | Type | Value |
| --- | ---: | --- | --- |
| `measure/Voltage` | 0 | `struct nucleo_demo::Voltage` | Ua 230.1, Ub 229.8, Uc 231.2 |
| `device/Counter` | 65536 | `u64` | `18446744073709551615` |
| `device/Status` | 65537 | `struct nucleo_demo::Status` | U32 uptimeMs, requests, fieldReads, refused; Bool demonstration=true |
| `device/Probe` | 65538 | `struct nucleo_demo::Probe` | Matrix `[[1,-2,3],[4,5,-6]]`, Enabled=true, `enum nucleo_demo::Mode` mode=-2 |

### Type names

The descriptor is v3.1, a group tree that names its enum and structs, as above. The names
come from the code with nothing written for them: the innermost namespace and
the type's own name. `Mode` keeps its `EnumReflection`, which lists its
enumerators (Idle=-7, Active=12); its type name is automatic like the others.
A `TypeReflection<T>` specialisation in [Protocol.hpp](Protocol.hpp) could
replace a name (`typeName("board::Mode")`) or remove it (`noTypeName()`).

The commented [telemetry_config.hpp](telemetry_config.hpp) shows all six
project-wide switches. `#define TELEMETRY_TYPE_NAMES 0` in it leaves every name out;
the descriptor stays a v3.1 group tree, only without names, and the endpoint IDs
above do not change. Hosts older than the SDK that introduced v3.1 refuse it
either way, so a project that must serve them rebuilds its hosts; hosts built
with this SDK read v3.1 only. The image size
with and without names is in the
[ARM descriptor size report](../../tests/README.md#arm-descriptor-size-report);
the tree costs the default image 676 bytes of text against the flat catalogs
it had before (22984 to 23660 bytes, CubeIDE GCC 14.3, offline); its packed
descriptor keeps its size. Serving the whole profile through `DeviceServer`
(ReadMany and Batch always, session.bin) takes the default image from 23660 to
33948 bytes of text and the `-ReadMany` image from 30368 to 37824, of the 64 KiB
internal Flash (CubeIDE GCC 14.3, offline, 9 December 2026). `identity.bin` adds
about 1.2 KB of flash and 0.6 KB of RAM to every image (the same, 31 December 2026).

The enum declares Idle=-7 and Active=12; -2 must display as an unknown signed code.
Status is captured by the single owner at dispatch. Its counter values include
that Status request and are diagnostics, not metrology quality information.
The exported volatile `telemetry_h7s_diagnostics` symbol gives SWD-readable magic,
loop/packet/reply/push/refusal counts, TX failures and UART overrun/error/restart counts.
There is no text console mixed into the protocol stream.

## Offline build

Dependencies remain external and retain their [original licenses](LICENSES.md):

- a COBS checkout at `da93b2fc21c9bf098e3784c15c39df84f882ee67`, with its
  `libs/spsc` submodule initialized;
- STM32CubeH7RS, qualified here with `STM32Cube_FW_H7RS_V1.3.0`;
- STM32CubeIDE's ARM GNU compiler; CMake and Ninja.

Prepare the external COBS dependency once; only its SPSC submodule is needed:

```powershell
git clone https://github.com/shpegun60/cobs C:\path\to\COBS
git -C C:\path\to\COBS checkout da93b2fc21c9bf098e3784c15c39df84f882ee67
git -C C:\path\to\COBS submodule update --init libs/spsc
```

This example uses Telemetry's included `tiny_delegate.hpp`. The COBS delegate,
STM32F1 and STM32G4 submodules are not dependencies of this firmware.

From the Telemetry root, use a fresh output directory outside all source trees:

```powershell
examples\nucleo_h7s3l8\Build.ps1 `
  -CobsRoot C:\path\to\COBS `
  -OutputDirectory C:\artifacts\telemetry-h7s-firmware
```

`-Stm32CubeRoot`, `-ArmGccBin`, `-CMake`, `-Ninja` and `-Jobs` are configurable.
The script finds CMake and Ninja on `PATH` first, then checks the conventional
Qt Tools locations. Explicit tool overrides accept executable paths or command
names, such as `-CMake cmake -Ninja ninja`; a Qt installation is not required.
The script resolves the installed CubeIDE compiler and rejects CubeCLT. It builds
C++20 with `-Os` and LTO against SDK sources in place. The internal 64 KiB Flash
linker region is enforced; no external-flash loader or RAM-run fallback is used.
AXI SRAM holds data; DTCM holds the main stack. The SDK startup initializes static
storage and constructors before `main`; the application never exits.

The external receipt contains ELF/BIN/MAP, LTO `.su` stack reports, exact build
commands, compiler identity, tool hashes and before/after source hashes. A linked
allocator symbol fails qualification. `.su` rows describe individual compiler
frames, not measured maximum stack including nested interrupts.
This script never opens a serial port, invokes ST-LINK or programs a board.

## Optional scalar ReadMany fixture

The default build preserves the four-Field Inspector demonstration above; it
already serves ReadMany and Batch, as every `DeviceServer` does. Pass
`Build.ps1 -ReadMany` (or CMake `-DNUCLEO_ENABLE_READ_MANY=ON`) to compile
`TELEMETRY_NUCLEO_READ_MANY=1`: the larger scalar fixture Model below, for the
ReadMany checks. It uses the same UART, COBS endpoint, fixed pools and loop.

`/telemetry/read-many.bin` is file index 2. The capability has canonical 24-byte
TRM1 bytes with the session the host wrote, the current Descriptor fingerprint,
32-item limit, 130-byte request payload limit and 514-byte reply payload limit.
Until the host writes `session.bin` it is not readable, and FieldRead and
ReadMany are refused. Firmware before 9 December 2026 served an older profile
instead - a discovery epoch advanced by each LIST from cursor 0, with no
`session.bin`; `open(Opening::encoded(session))` still opens it.

`Protocol` owns the `DeviceServer` at a stable address and cannot be copied or
moved. The UART borrow, unreclaimed COBS lease and pending-reply gate keep old
published work ahead of the next initial LIST.

The original four Field IDs remain unchanged. Catalogs 2 through 5 append:

| Catalog | Fields | Native values for index i |
| --- | --- | --- |
| `batch32` | `U32_0` ... `U32_7` | U32 `0x10203040 + i * 0x01010101` |
| `batch64` | `U64_0` ... `U64_7` | U64 `UINT64_MAX - i * 0x0102030405060708` |
| `flags` | `Bool_0` ... `Bool_7` | Bool `i % 2 == 0` |
| `modes` | `Mode_0` ... `Mode_6` | Signed int16 enum code `-2-i` |
| `modes` | `Unavailable` | Signed int16 enum with an empty owner slot |

Counter plus the 31 new readable getters provide exactly **32 readable scalar
Field IDs**. Unavailable is a separate scalar-typed ID; the three original
structured Fields remain available through FieldRead. There are 36 Field IDs
total. Nested struct/array members do not acquire separate Field IDs. Batch
sampling is sequential and does not promise an atomic snapshot. `fieldReads`
counts accepted read dispatches, so one batch increments it once; the fixture's
`calls` counter separately counts actual new scalar getter invocations.

Complete maximum TEQ1 bodies are 162 request bytes and 546 reply bytes, already
within the shared 2048-byte COBS body limit. Their worst-case physical sizes are
168 and 554 bytes including length, CRC and COBS framing. At 115200 baud, 8N1,
their combined airtime ceiling is 63 ms before scheduling allowance. Use the
existing `exchangeTimeoutMs(162, 546, baud, marginMs)` for a finite exchange
budget. DMA and endpoint leases remain owned through physical UART release.

## A device of your own

`Build.ps1 -MyDevice` (or CMake `-DNUCLEO_MY_DEVICE=ON`) serves
[my_device/MyDevice.hpp](my_device/MyDevice.hpp) instead of the demonstration Model: a temperature
read through ADC1, a lamp's blink period with a range the device enforces, and a Command. The main
loop, the UART and the whole [Protocol.hpp](Protocol.hpp) are the ones described here; in the default
and `-ReadMany` images the three functions that `main.cpp` calls for it are empty.
`-SlowSetterMs 1000` makes the setter of `BlinkPeriod` wait, to break the link during a write.
`-DamageOneIn 100000` damages one byte in so many, each way ([a bad line](showcase/README.md#a-bad-line)), and `-Baud` sets the rate.
`-MyDeviceDirectory ...\showcase` (or CMake `-DNUCLEO_MY_DEVICE_DIRECTORY=...`) takes the `MyDevice.hpp` of
another directory.
[Helpers.hpp](my_device/Helpers.hpp) holds the ADC driver. `-Measure scalars` or `blocks` (CMake `-DNUCLEO_MEASURE=`) makes the
images of [measure](measure/README.md).

A `MyDevice.hpp` may say two things more, and [the showcase's](showcase/MyDevice.hpp) does: `pushFields`, how many values may
be sent to a client by themselves, which adds `/telemetry/subscribe.bin` to the files; and `files`, its own, after
`/device/version.bin`. Without them a device has neither, and nothing of it is in the image. A third, `partBytes`, is for
an array larger than a frame of which single elements are to be sent: its bytes. A push goes the way of a reply, through the
same gate and the same buffer, and only when no request waits; one that falls due while the line is taken goes out when it is
free ([device-pushed values](../../doc/DevicePushedValues.md)).

The announced limits are those of the profile: 2016 bytes each way for a Batch, 130 and 514 for a
ReadMany. The image takes 39,400 bytes of the 64 KiB flash and 29,528 bytes of AXI SRAM (CubeIDE GCC
14.3, offline, 1 January 2027). ADC1 runs on the 24 MHz crystal, so nothing of the clock tree changes.

## Host contract checks

```powershell
python -B examples/nucleo_h7s3l8/tests/run.py `
  --cobs-root C:\path\to\COBS `
  --build-dir C:\artifacts\telemetry-h7s-host `
  --cxx C:\Qt\Tools\mingw1310_64\bin\g++.exe `
  --cmake C:\Qt\Tools\CMake_64\bin\cmake.exe `
  --ninja C:\Qt\Tools\Ninja\ninja.exe
```

Linux may use `--cxx clang++-18 --sanitize`. These checks compile the **actual**
Protocol and ServerLoop. Real COBS fixed pools encode/decode both directions;
allocation traps reject hidden C++ heap use. They hold UART busy, then separately
hold the COBS lease, proving a queued LIST cannot bypass either. An old read is
completed before fresh LIST. Other cases verify Descriptor discovery/bytes,
refusal of every mutation operation, corrupt CRC, truncated-frame gap recovery,
new sessions, no automatic retry after TX-start refusal, and an ID that follows
the chip's number.

The same runner also builds and executes the opt-in profile. Its maintained
checks cover 8/12/16/32 cross-catalog batches, exact scalar bytes against owned
FieldRead baselines, per-item failures, preflight before getters, paginated
Descriptor reads, capability/epoch stability and exhaustion, and the same real
COBS CRC, gap recovery and independent physical-TX/lease barriers. ReadError is
injected only into a host-side copied erased row; the firmware's native typed
getters do not expose a partial-read failure API. These offline checks do not
replace hardware measurements or alter the retained default-profile receipts.

Three more programs run `MyDevice.hpp` over a stand-in for ST's HAL: as it is, with a setter that
waits a second of a counted clock, and with every line of
[its page](my_device/README.md#add-a-line) put in at the marks. They look every endpoint up by its
path, so a line you add breaks nothing. They read, write in and out of the range, run the Command
once for each request, and repeat a frame. A fourth holds the [showcase](showcase/README.md) to its
figures: the spectrum of a sine and of a square against theory, the waves, the motor's states, and what
it refuses. It takes the values that the board sends by itself, between replies and past a line that is taken, and reads
and writes the settings file: whole, cut in the middle, and with one wrong number. Two more run the images of
[measure](measure/README.md) with a clock of their own: every value at its place, each meter, the change of the rate and back, and
Modbus RTU between its silences.

[arm.py](tests/arm.py) builds all eight images for the processor, refuses an allocator symbol, says how much
flash each one leaves and fails when that is less than 2 KB, and makes each mistake of [the page's table](my_device/README.md#when-it-does-not-compile) to see that
the compiler says those words:

```sh
python -B examples/nucleo_h7s3l8/tests/arm.py --cobs-root /path/to/COBS \
  --cube-root /path/to/STM32Cube_FW_H7RS_V1.3.0 --build-dir /path/to/new/directory
```

`--arm-gcc-bin` names the compiler's directory when it is not on `PATH`. CI runs it with
Ubuntu's ARM GCC and ST's published sources of the same version.

The [DeviceServer run of 12 December 2026](https://github.com/shpegun60/telemetry-sdk/blob/v1.0.0/doc/evidence/read-many-uart-2026-12-12/README.md)
qualified this firmware on the board: the session.bin profile, ReadMany batches
of 8 to 32 Fields, reconnect with a newer session, and the original Flash
restored byte for byte.

Hardware qualification is separate: verify board identity and backup first,
program only under explicit authorization, use the actual VCP device name,
then check Descriptor/fields, reconnect, corrupted frames, DMA/cache diagnostics
and lifetime. Neither an offline link nor a host test proves the physical UART,
ST-LINK USB path, cache coherency or stack/CPU budgets on a connected board.
