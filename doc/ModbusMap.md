# A Modbus map from the model: a design

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.

Status: decided 12 December 2026. Built ([how to use it](user/ModbusServer.md)):
- the constant map ([Map.hpp](../lib/telemetry/modbus/Map.hpp), in `core`),
  checked by [tests/modbus_layout](../tests/modbus_layout/README.md);
- the server and `/telemetry/modbus.bin`
  ([Server.hpp](../lib/integration/modbus/Server.hpp), component
  `modbus_server`);
- `DeviceServer`'s `.modbus` and the `TELEMETRY_MODBUS` switch;

all checked request by request, over TCP against pymodbus, and on Cortex-M7
(no heap; about 5.2 KB of code at `-Os`) by
[tests/modbus_server](../tests/modbus_server/README.md).

The device-side range check is built too: a written value outside the VL-1
range its Field or member declares is answered with exception 03 before the
setter runs. MB-1a is complete. ROADMAP MB-1 in the client's repository.

MB-1b is built, 12 December 2026:
- the lock (`LockEntry`, `telemetry_modbus_lock.hpp` picked up by
  `__has_include`, `mb::lock()` and `mb::noLock()`), checked by
  tests/modbus_layout;
- the run table behind its `TMBR` marker (`modbus::Server::image`);
- the one host tool, [tools/modbus_map](../tools/modbus_map/README.md), with
  `record`, `check` and `verify`;
- `telemetry_modbus_lock()` for CMake.

The tool is checked on built images, against the host server and from an
installed SDK by [tests/modbus_map](../tests/modbus_map/README.md).

MB-1c's SDK part is built: the host parser `wire/ModbusMapWire.hpp`
(component `wire`, checked by tests/modbus_server) and
`ConnectionSession`'s `modbusMapState()`, `modbusMap()` and
`modbusMapProblem()` ([QtConnectionSession.md](client/QtConnectionSession.md#the-devices-modbus-map)),
checked over TCP by tests/device_files (`ModbusMap.cpp`).

MB-1d's SDK part is built, 12 December 2026: Commands and Services on the map
([the design](#commands-and-services-mb-1d)) - their placement after the
Fields, with pins, the scope and the lock; the server's calls, statuses and
call storage; TMBR version 2 and TMB1 version 2; modbus_map.py naming each
part in the lock and never writing one back. Checked by tests/modbus_layout
(the calls in every map and 5 new build refusals), tests/modbus_server (27 new
checks: every way a call can end, a retry, a partial write, the range of a
request, the pinned and locked placements, both TMB1 versions), tests/modbus_map
(the lock's call lines, and `verify --write` calling nothing) and
tests/device_files (an entry checked against its own category).

MB-1e is built, 12 December 2026: Modbus RTU framing (`serveRtu()`, the CRC,
the broadcast, the frame-silence helpers) and function code 43/14, Read Device
Identification, from the device's identity and `mb::vendor()`
([below](#rtu-and-device-identification-mb-1e)); checked by tests/modbus_server
(17 new request checks, RTU frames whose CRC run.py computes on its own, and
pymodbus reading the identification) and tests/modbus_layout (3 new build
refusals).

The owner, 25 November 2026: "a Modbus map generator - logic on the device that
turns an address into a Field, a Command or a Service; then whoever wants Modbus
gets it". On the automatic layout, the same day: "it should generate but not
touch what was fixed before - and if I simply delete the file, everything is
generated anew; a hybrid that appends at the end". On 12 December 2026:

- export the map from the client, by a right click or from a menu, thought
  through in detail;
- the feature can be switched off, or simply not used;
- the Modbus declarations are written apart from the telemetry, not inside it;
- the map is a separate file, not more data in the descriptor;
- telemetry gives no Modbus clients. It guarantees the map is on the device, and
  third-party programs work with it. Telemetry itself keeps working only through
  the device tree and files.

## What it is, and what it is not

A device that has a telemetry Model can also answer Modbus, from the same
Model and the same getters and setters. The map is decided **when the firmware
is compiled**, from a declaration that lives in its own header next to the
Model, and it sits in flash as a constant table. The device serves it in two
ways:

- **to Modbus masters** - a SCADA, a PLC, a vendor tool - on port 502 or a serial
  line, through the SDK's device-side server;
- **as a file**, `/telemetry/modbus.bin`, so a telemetry host can show the map
  and export it for whoever configures those masters.

What it is not:

- **Not a Modbus client.** Neither the SDK nor the client polls a device over
  Modbus. The telemetry client reads `modbus.bin` like any other device file and
  never opens port 502.
- **Not a telemetry transport.** "Telemetry inside Modbus frames" is a different
  idea (option 1 of the client's CONNECTION_METHODS.md). MB-1 is option 2: two
  protocols side by side on one Model.
- **Not part of the descriptor.** The descriptor and its fingerprint are
  byte-identical with and without Modbus, so generated Static clients never need
  regenerating because a register moved.

```mermaid
flowchart LR
    M[Model: groups, Fields] --> D[telemetry::modbus::map, compile time, in flash]
    P[modbus_map.hpp: pins, scope, scale] --> D
    K[telemetry_modbus_lock.hpp, optional] --> D
    D --> S[modbus::Server: request in, reply out]
    D --> F[/telemetry/modbus.bin/]
    S --> T[Port 502 or RTU: SCADA, PLC, vendor tools]
    F --> C[Telemetry client: Details, Export...]
    E[.elf after the build] --> R[modbus_lock.py records the lock]
    R --> K
```

## What maps to what

| Model | Modbus table | Width | Function codes |
| --- | --- | --- | --- |
| A writable numeric Field or member (u8...u64, s8...s64, f32, f64, enum) | Holding registers | 1, 2 or 4 registers | 03 read, 06 write one, 16 write many |
| A read-only numeric Field or member | Input registers | 1, 2 or 4 registers | 04 read |
| A writable bool Field | Coils | 1 bit | 01 read, 05 write one, 15 write many |
| A read-only bool Field | Discrete inputs | 1 bit | 02 read |
| A struct | Its members, one after another in declaration order, nested structs depth-first, in the table of the Field | the members' sum | as the table |
| An array | Its elements, one after another | the elements' sum | as the table |
| A bool inside a struct or an array | One register, 0 or 1, in the struct's table | 1 register | as the table |
| A Command or Service (MB-1d) | A request block of holding registers ending in a call number, and response input registers | by the types | 16 or 06, 04 |

A struct or an array stays one contiguous block in one table, so a master reads
it with one request and gets one coherent sample (one getter call). That is why
a bool inside it takes a register rather than a coil, which would split the
block between two tables. Memory layout and padding play no part: only the
values are laid out. For example, a writable `adc/Config { f32 gain; u16 mode;
bool enabled; s32 offset; }` pinned at 0x0100:

| Address | Value | Registers |
| --- | --- | --- |
| 0x0100-0x0101 | `adc/Config.gain` (f32) | 2 |
| 0x0102 | `adc/Config.mode` (u16) | 1 |
| 0x0103 | `adc/Config.enabled` (0 or 1) | 1 |
| 0x0104-0x0105 | `adc/Config.offset` (s32) | 2 |

Writing only 0x0102 reads the struct through its getter, replaces `mode`, and
hands the whole struct to the setter; the other members keep their values.

Read-only Fields go to input registers (decided 12 December 2026). A tool that
reads only with function code 03 gets exception 02 for them until the map says
`mb::readOnlyAsHolding()`, which serves them as read-only holding registers
instead.

Encoding, on the wire of every register:

- A register is 16 bits, most significant byte first, as the Modbus standard
  says.
- A 32- or 64-bit value takes 2 or 4 consecutive registers. The **word order** is
  the map's option: high word first (`AB CD`, the default, what most SCADA tools
  call "big-endian") or low word first (`CD AB`).
- `f32` and `f64` are IEEE 754 bit patterns in those registers.
- `u8` and `s8` take one register each, `s8` sign-extended.
- An enum is its underlying integer.
- A bool is a coil or a discrete input, never a register.
- Text, files, pushes, ReadMany and Batch have no Modbus form and are left out.

A read may start or end inside a multi-register value, as SCADA tools sometimes
do. A write must cover whole values. Writing one register of a `float` would
leave half a number, so the device refuses it with exception 02 (illegal data
address).

A Field wider than 125 registers is mapped, but a master reads it in several
requests, which are not one coherent sample. The export marks such a Field.

## Declaring it

Modbus lives in one header beside the composition file. The branch files and
the Model are never touched.

**No Modbus.** Nothing to write. No Modbus code or data is in the image, and the
device lists no `modbus.bin`:

```cpp
tcp::DeviceServer<model, {.files = 1}> server{resource::file("/logs/events.csv", eventLog)};
```

**An automatic map.** Everything Modbus can carry, in the Model's order:

```cpp
// modbus_map.hpp, beside model.hpp
#include "model.hpp"
#include <telemetry/modbus/Map.hpp>
inline constexpr auto modbusMap = telemetry::modbus::map<model>();
```

```cpp
telemetry::modbus::Server<modbusMap> modbus;
tcp::DeviceServer<model, {.files = 1, .modbus = true}> server{modbus, resource::file("/logs/events.csv", eventLog)};

// In the owner loop, for each Modbus TCP ADU the application took from port 502:
const auto reply = modbus.serveTcp(request, replyBuffer); // the bytes to send back; empty for none
```

A device also serves its identity: [Which device it is](user/GettingStarted.md#step-11-say-which-device-it-is).

**Pins, a scope, a scale.** Each option is optional:

```cpp
namespace mb = telemetry::modbus;
inline constexpr auto modbusMap = mb::map<model>(
    mb::only("power/metrology"),                           // scope; the default is everything
    mb::pin("power/metrology/Voltage", 0x3000),            // writable -> holding, read-only -> input
    mb::pin("power/metrology/Current", 0x3010),            // a whole Field; a member path is refused
    mb::scaled("power/metrology/Voltage", 0.1, mb::Int16), // the registers carry round(value / 0.1)
    mb::wordOrder(mb::LowWordFirst),                       // the default is high word first
    mb::unit(1));                                          // the default is any; modbus.setUnit(n) at run time
```

- **Scope.** `mb::only(paths...)` and `mb::except(paths...)`; a group path takes
  its whole subtree. `mb::readOnly()` serves everything as inputs, so no master
  can write. The default is everything Modbus can carry (decided 12 December
  2026): the telemetry port already exposes every writable Field, and a SCADA
  that should not write configuration gets `mb::only` or `mb::readOnly()`.
- **Pins** are for vendor and SCADA maps whose addresses must never move. A pin
  path is checked like `idOf<model, "path">`: a misspelt path does not compile.
  A pin and a scale name a whole Field (built 12 December 2026). A member path
  such as `adc/Config.gain` is refused with `pinNamesMember` or
  `scaleNamesMember`: pinning a member would split its struct's block, and
  scaling one would change, for one Field, the register count of a struct type
  that other Fields share. Both can come later if a SCADA map needs them; a
  struct Field pinned whole keeps its members at fixed offsets from the pin.
- **A scale** applies to a Field of a number, or to every element of an array
  of numbers.
- **The application owns the transport**, as for telemetry: a second TCP
  listener on 502 beside the telemetry port, or a UART for RTU (MB-1e).

## Addresses

Each table has its own address space, 0 to 65535. The map is computed by a
`consteval` walk, as `Descriptor{model}` is, and three sources decide an
address, the earlier winning:

1. **A pin** in `modbus_map.hpp`. The Field's values take consecutive addresses
   from the pin in each table they land in.
2. **The lock**, `telemetry_modbus_lock.hpp`, when the project has one (below).
3. **Automatic**, for everything else: in the Model's canonical order (groups
   depth-first, endpoints in declaration order, struct members depth-first,
   then array elements), each table counting up after the highest pinned or
   locked address in it, one continuous run per table.

The automatic layout is deterministic, so the same firmware always serves the
same map. Adding a Field in the middle of the Model moves every automatic
address after it, which is fine for one's own tools. For a SCADA project, pin
the addresses it uses, or freeze the whole layout with the lock.

Refused at compile time, with the path named in the error:

- two pins or lock entries that overlap;
- a map that runs past 65535;
- a pin, scope or scale path that names nothing in the Model, and a pin or a
  scale on a member rather than a whole Field;
- a scale on a value that is not numeric, or a scale that is not positive;
- a Field pinned or scaled twice, an option written twice, and a pin or a
  scale on a Field the scope leaves out.

The result is a sorted constant table of runs, one per Field (its values at
consecutive addresses in one table, 24 bytes each), plus the register count of
every type of the registry; a value inside a struct or an array is found from
those counts, so a 1024-element array is one run. The server finds an address
by binary search, with no RAM and no heap.

## The lock (optional)

**What for.** Without a lock, a Field added in the middle moves the automatic
addresses after it. The lock freezes the layout as it is now, by the owner's
rule: a new build keeps every address already locked, new values are appended
after the last address of their table, a removed path leaves a hole that is
never reused, and deleting the lock starts a fresh layout. Pins still win over
the lock.

**When it is not needed.** An automatic map for one's own tools, or a map whose
few dozen fixed addresses are pins.

**The file.** One C++ header, `telemetry_modbus_lock.hpp`, committed beside
`telemetry_config.hpp`, readable and editable by hand. The map picks it up by
`__has_include`, as `telemetry_config.hpp` is picked up:

```cpp
// Recorded by tools/modbus_lock/modbus_lock.py from the firmware it built; edit by hand only to retire a line.
inline constexpr telemetry::modbus::LockEntry telemetryModbusLock[] = {
    {"power/metrology/Voltage", telemetry::modbus::Holding, 0x0000, 6},
    {"adc/Config.gainB",        telemetry::modbus::Holding, 0x0120, 2},
    {"power/old/Offset",        telemetry::modbus::Input,   0x0040, 2, telemetry::modbus::retired},
};
```

**When it is written: after the build, by recording what was built** (decided
12 December 2026). The recorder decides no address: build N serves the old
lock plus the appended values, the recorder writes exactly that, and build N+1
serves the same addresses. So the lock trails the build by one step, which is
harmless. Writing it before the build would need either a host build of the
Model, which CubeIDE does not have and which HAL-bound getters prevent, or a
second implementation of the layout in Python, which could disagree with the
compiler's.

- CubeIDE: Project Properties › C/C++ Build › Settings › Build Steps › Post-build
  steps: `python ../tools/modbus_map/modbus_map.py record ${ProjName}.elf`.
- CMake: `telemetry_modbus_lock(firmware)`, which adds the same step.

## The one host tool, `tools/modbus_map/modbus_map.py`

Besides the client reading and exporting `modbus.bin`, MB-1 adds no host code but
this one script. It never becomes a product Modbus client: it records the
optional lock and proves that a device serves the map it publishes. The build
and the acceptance depend on it, so it is held to the standard of the SDK's
code rather than written as a helper:

- **Python 3.10 or newer, standard library only.** Nothing to install on a
  CubeIDE machine: it reads ELF itself (`struct`) and speaks Modbus TCP over a
  plain socket, without pymodbus, and runs from any working directory.
- **Three commands.**
  - `record <image>` writes the lock: every run named by its path, vanished
    paths kept as retired, the file rewritten only when its content changes
    (so the build tree and the editor see no change when nothing moved).
  - `check <image>` changes nothing and fails when the lock would change, or
    when a lock exists and a value is still automatic, meaning a Field the lock
    lacks. For the Release post-build step and for CI.
  - `verify <host[:port]> <map>` polls a running device by its map - the
    `modbus.bin` and `descriptor.bin` a project keeps, or the client's CSV
    export. Every entry must answer with its function code and width, the
    unmapped addresses between entries must answer exception 02, and a
    quantity past the standard's limit exception 03. `--write` also writes each
    writable value back with the value just read and reads it again; nothing
    else is ever written. It prints one line per entry and a summary.
- **It reads what the device serves.** For `record` and `check`, the image
  carries the run table behind a `TMBR` marker with its own version, length and
  hash, and the packed descriptor; the tool takes them from the allocated
  sections of the `.elf` (or a raw `.bin` with `--base`). It never parses C++
  and never recomputes a layout, so it cannot disagree with the compiler. A
  marker found twice, a hash that does not match, or a descriptor that does not
  carry the run table's fingerprint is an error, never a guess.
- **Its output is a contract.** The lock is byte-for-byte deterministic: sorted
  by table and address, fixed column alignment, LF line ends, no time stamp, so
  a diff shows only what moved.
- **Its messages are for a person.** Each names the path, the table and both
  addresses ("power/metrology/Current: holding 0x3010 in the lock, 0x3012 in
  the image - run modbus_map.py record and commit the lock"; "adc/Config.mode:
  holding 0x0102 answered exception 02"). Exit codes: 0 done, 1 a difference or
  a wrong answer, 2 the input is wrong (no marker, a bad hash, an unreadable
  file, no connection).
- **It is tested like the rest.** `tests/modbus_map/` drives it on images the
  test builds and against the SDK's own device-side server on the host: a fresh
  lock, an append, a retirement, an unchanged rebuild that must not touch the
  file, a truncated image, a marker twice, a wrong fingerprint, a hand-edited
  lock that the next record keeps, and `verify` passing on a good server and
  naming the entry on a server with one register moved.
- **It has a README** in its own directory: what it reads, the three commands,
  the CubeIDE and CMake lines, and the exit codes.

## The device side

A new component, `modbus_server`, which depends on `core` and is compiled only
when selected:

- **`telemetry::modbus::map<model>(options...)`** - the constant map above.
- **`telemetry::modbus::Server<map>`** takes one Modbus PDU and returns the reply
  PDU. It covers function codes 01, 02, 03, 04, 05, 06, 15 and 16 in MB-1a, and
  43/14 (device identification from `identity.bin`, MB-1e). It reads a Field
  through its getter once per request, however many of its registers are asked
  for, and writes a Field through its setter once per request, after a
  read-modify-write when the request covers only some of a struct's members.
- **Framing:** `serveTcp()` for one Modbus TCP ADU (the MBAP header with its
  transaction id), and `serveRtu()` for one RTU frame (address, CRC-16), MB-1e.
- **Run-time controls:** `serve(bool)` and `setUnit(id)`.
- **The same setter stays the authority for writes.** Before it, a value outside
  the Field's VL-1 range is refused with exception 03 - the device-side twin of
  the client's own check, because a SCADA never sees the range. The ranges are
  read at compile time from the same attribute areas the descriptor carries (a
  struct member's from its type, a Field's from its own record) into a small
  constant table, and a scaled value is held to the range after its scale.
  Absent when `TELEMETRY_VALUE_LIMITS` is 0.
- **A scaled value** (`mb::scaled(path, scale, mb::Int16|UInt16|Int32|UInt32)`)
  is served as `round(value / scale)` and written as `register x scale` through
  the setter. A written value outside the Field's type gets exception 03; a read
  that does not fit saturates; NaN reads as the signed minimum or the unsigned
  maximum.

The device's answers:

| Situation | Modbus answer |
| --- | --- |
| An address in the range that maps to nothing | Exception 02, illegal data address |
| A write that covers part of a value | Exception 02 |
| A quantity outside the standard's limits (125 registers, 2000 bits, ...) | Exception 03, illegal data value |
| A value outside the VL-1 range, a value its type cannot hold (300 in a u8, 2 in a bool, a code its enum lacks), a value the setter refuses (`InvalidValue`), or a coil value other than 0xFF00 / 0x0000 | Exception 03 |
| A write to a read-only value (served as holding by `readOnlyAsHolding()`) | Exception 02 |
| The setter answers `Busy` | Exception 06, server device busy |
| `Unavailable` or a dispatch failure | Exception 04, server device failure |
| A function code not served | Exception 01, illegal function |
| Serving switched off by `serve(false)` | No reply; the application closes port 502 |
| Over TCP: a protocol id other than 0, a length that does not match, or a unit id other than the map's (when it names one) | No reply |

### Commands and Services (MB-1d)

Modbus has no call, so a Command or Service is a block of registers and one
write to it is one call. Settled and built 12 December 2026; the parts below
are what the map serves and what `modbus.bin` names.

**The parts.** Every call has up to four, each a run of its own:

| Part | Table | Width | What it holds |
| --- | --- | --- | --- |
| Request | Holding registers | the request type's registers, laid out as a struct is | a Command's arguments or a Service's request; absent for a call without one |
| Call number | Holding register, right after the request | 1 register, u16 | the trigger: a write of a new number runs the call |
| Response | Input registers | the response type's registers | a Service's response to its last call; absent for a Command or a `void` Service |
| Status | Input registers, right after the response | 2 registers | the last call number (u16) and its result code (u16, below) |

With `mb::readOnlyAsHolding()` the response and the status are read-only
holding registers instead, right after the call number, so a tool that reads
only FC 03 sees the whole call.

**A call.** One FC16 that writes the request and the call number together, or
one FC06 to the call number of a call without a request:

- The call runs in the owner loop before the reply, as a write's setter does.
- It runs only when the write covers the whole request and the call number. A
  write that covers part of them is refused with exception 02 and runs
  nothing. A write may also cover Fields before the request; they are written
  first, as in any write over several Fields.
- It runs only when the number differs from the last one served. The same
  number again runs nothing and gets the answer the first one got - the normal
  reply, or the same exception - so a master's retry is never a second call,
  and a refused call is tried again with a new number.
- The request is checked first, as a write is: a value outside its type or the
  VL-1 range its member declares is exception 03, and nothing runs, nothing is
  recorded.
- The answer is the write's reply. A Command executed or accepted, or a
  Service's success, is the normal reply, and a Service's response is then in
  its response block. A refusal is an exception: 03 for an invalid argument
  (`InvalidValue`, `ArgumentCountMismatch`, a Service's `InvalidArgument`), 06
  for `Busy`, 04 for a failure or `Unavailable`.
- The status holds the last call number and its result code, for a master that
  checks later or lost the reply:

  | Code | Meaning |
  | --- | --- |
  | 0 | no call served since the device started |
  | 1 | done: a Command executed, a Service answered |
  | 2 | accepted: a Command queued by its owner to run later |
  | 3 | busy |
  | 4 | failed, or the endpoint unavailable |
  | 5 | invalid argument |

- The request block reads back the request last called with - never a
  getter's value: a call has no getter. The call number reads back the last
  one served. After a refused Service call its response block reads zeros.

Arguments and the trigger travel in one transaction, so two masters cannot mix
one's arguments with the other's trigger, which a separate trigger coil would
allow.

The server keeps, per call, its last number and code (4 bytes) and the bytes
of its request and response, in its own object; a map without Commands or
Services compiles none of this. Measured on Cortex-M7 at `-Os` with CubeIDE's
GCC 14.3: the object of tests/modbus_server's `Arm.cpp` with the server of
Fields alone has 6,200 bytes of code (6,096 before MB-1d; the difference is
mostly the 32-byte entries of `modbus.bin`), the same 48 bytes of RAM, and a
map 16 bytes larger in flash; a second server beside it, over a map of one
Field, two Commands and a Service, adds 4,106 bytes of code.

**Placement.** Calls come after every Field, in the Model's canonical order:
Commands, then Services, each table counting up after its highest Field, pin
or lock address, so adding a call never moves a Field. A pin
(`mb::pin("control/Reset", 0x4000)`) places a call's request and call number
from the address given, and its response and status at the same address in the
input table (after the call number under `readOnlyAsHolding()`). The lock
records each part as a line of its own, the part after the path:
`{"control/Scale#request", mb::Holding, 0x4000, 3}`,
`{"control/Scale#call", ...}`, `{"control/Scale#response", mb::Input, ...}`,
`{"control/Scale#status", ...}`. The request and the call number are one unit,
and so are the response and the status: a unit keeps its locked addresses only
when all its lines are there, of these widths and adjacent; otherwise it takes
new ones and its old lines stay holes. Refused at compile time: a scale on a
call (`scaleOnCall`), a pin on a call the scope leaves out, a call pinned past
address 65535 or over a pinned Field.

**Scope.** The default scope, everything Modbus can carry, takes Commands and
Services; `mb::only` and `mb::except` name them by path, or by a group above
them, as Fields; `mb::readOnly()` leaves every call out, since a call is a
write. A request or response Modbus cannot carry leaves its call out, as a
Field is left out.

**The wire.** The server's run table (`Server::image`, TMBR) becomes version 2:
each run's byte 22 is its part (0 a Field's value, 1 a request, 2 a call
number, 3 a response, 4 a status) and byte 23 its category (1 Field, 2
Command, 3 Service); version 1 had zeros there. `modbus.bin` becomes TMB1
version 2, whose entry is 32 bytes - the 24 of version 1, then `u8 category`
(a Command and a Field may share a packed id, so the id alone does not say
which), `u8 part` and six reserved bytes. A call's entries are one per value,
as a Field's: its request's and response's values at their byte offsets in
those types' canonical wire values, its call number one u16, its status two
(offsets 0 and 2). `wire/ModbusMapWire.hpp` and modbus_map.py read both
versions; a version-1 file is all Fields. `ConnectionSession` checks every
entry against the descriptor's endpoints of the entry's category.
`modbus_map.py verify --write` reads every part and writes back only Fields'
values: writing a request or a call number would call.

### RTU and device identification (MB-1e)

Built 12 December 2026.

**RTU.** `serveRtu(frame, reply)` takes one frame - the address, a PDU and its
CRC-16 (polynomial 0xA001 reflected, starting at 0xFFFF, low byte first) - as
the application's UART delivered it between two silences, and gives the reply
frame:

- A frame shorter than 4 bytes, a CRC that does not match, or another device's
  address gets no reply; the master times out, as the standard says.
- Address 0 is a broadcast. A write (05, 06, 15, 16) runs and is never
  answered; any other broadcast is ignored, its getters never called.
- The unit id is the RTU address. With unit 0 the server answers every address,
  so unit 0 belongs on a point-to-point link only, never on a shared bus.
- Finding frames is the application's: a frame is what arrives between two
  silences of 3.5 characters. `rtuFrameSilenceMicroseconds(baud)` and
  `rtuCharacterGapMicroseconds(baud)` give them for 11-bit characters, fixed at
  1750 and 750 microseconds above 19200 baud, for a UART's idle-line or timer
  set-up.

**Device identification.** Function code 43, MEI type 14, answers from two
sources: `setIdentity(identity)`, the object that serves `identity.bin` (any
object with `id()`, `name()`, `model()` and `firmware()`), and `mb::vendor()`
in the map, since the identity has no vendor:

| Object | Category | Value |
| --- | --- | --- |
| 0x00 VendorName | basic | `mb::vendor("...")`: printable ASCII, at most 64 characters |
| 0x01 ProductCode | basic | the identity's model |
| 0x02 MajorMinorRevision | basic | the identity's firmware |
| 0x06 UserApplicationName | regular | the identity's name, what the user calls the unit |
| 0x80 (private) | extended | the identity's id, unique to the unit |

- The conformity level is 0x83: basic, regular and extended, streamed (read
  codes 1-3) or one object at a time (read code 4).
- A stream starts at the object asked for, or at the first of its category when
  the device lacks that object, and a reply that cannot hold the next object
  says "more follows" and its id; the identity's texts are at most 64 bytes, so
  only an extended stream of long texts needs a second request.
- Without an identity the texts are empty, and so is the vendor without
  `mb::vendor()`.
- A read code other than 1-4 is exception 03, an object read alone that the
  device lacks exception 02, a MEI type other than 14 exception 01.
- The identity is borrowed. `IdentityFile` keeps a rename coherent; the
  application calls `setIdentity()` once, beside its file table.

A write that spans several Fields is not atomic. The Fields before the one that
fails stay written, and the reply is that Field's exception. This is how Modbus
devices behave, and the user documentation says so where it describes writes.

The getter and setter run in the owner loop, as for telemetry. The Modbus server
is never called from an interrupt, and `TELEMETRY_ASSERT_OWNER()` checks it.

## Switching it off

| Way | What is written | In the image | Descriptor | File list | Client |
| --- | --- | --- | --- | --- | --- |
| Not declared (the default) | nothing | no Modbus code or data | byte-identical | unchanged | no Modbus line; Export disabled, its tooltip "This device publishes no Modbus map" |
| Off at build time | `#define TELEMETRY_MODBUS 0` in `telemetry_config.hpp` (or `-D`) | the map is empty, `Server` is an empty stub, `telemetry::modbus::enabled` is false so the application skips port 502; `.modbus` is accepted and ignored | byte-identical | unchanged: no `modbus.bin` | as above |
| Off at run time | `modbus.serve(false)`, and the application closes port 502 | everything built in | byte-identical | `modbus.bin` listed with 0 bytes | as above: an empty file is no map |

`TELEMETRY_MODBUS` defaults to 1, and nothing is emitted unless a map is
declared, as with VL-1. It joins the ABI tag.

## The map as a device file: `/telemetry/modbus.bin`

By the owner's rule, a feature is a file under `/telemetry/`, present when the
feature is built in. It is a separate file, not a descriptor attribute,
because:

1. a map declared apart from the Model would otherwise have to be handed to
   every descriptor producer - `DeviceServer`, `DescriptorFile`, the code
   generator's input, the recorder - and one that forgot it would give the
   device a second fingerprint;
2. the fingerprint identifies the telemetry description; a moved register must
   not invalidate generated clients;
3. serving now, the unit id and the port are run-time facts, and the descriptor
   is constant;
4. an address belongs to one Field instance, while a member-shaped attribute
   describes the struct type every Field of that type shares.

The layout, TMB1: read-only, little-endian, no strings.

```text
header, 32 bytes
  0 char[4] "TMB1"      4 u8 version = 2      5 u8 wordOrder (0 high word first, 1 low word first)
  6 u8 unitId (0 any)   7 u8 flags = 0        8 u16 tcpPort (0 not known)    10 u16 reserved = 0
 12 u32 entryCount     16 u64 descriptorFingerprint (the TDS3 it belongs to)
 24 u64 mapHash (FNV-1a-64, WireV3's basis and prime, over every entry byte except origin)
entry, 32 bytes, sorted by table and then address
  0 u8 table (1 coil, 2 discrete input, 3 input register, 4 holding register)
  1 u8 registerCount (1, 2 or 4; 1 for a coil or a discrete input, meaning one bit)
  2 u16 address (0-based, as the protocol carries it)        4 u32 packedId (the Field's)
  8 u32 byteOffset (where the value starts in the Field's canonical wire value)
 12 u8 scalarCode (the value's, WireV3 1..11; an enum gives its underlying scalar)
 13 u8 servedCode (what the registers carry; equal to scalarCode unless scaled)
 14 u8 access (1 read, 3 read and write)                     15 u8 origin (0 automatic, 1 lock, 2 pin)
 16 f64 scale (1.0 unless scaled; value = registers x scale)
 24 u8 category (1 Field, 2 Command, 3 Service)
 25 u8 part (0 a Field's value, 1 request, 2 call number, 3 response, 4 status)
 26 u8[6] reserved = 0
```

Version 1, before MB-1d, had 24-byte entries ending at the scale, every one a
Field's value; a host reads both.

- The provider expands the entries from the run table as the file is read;
  `unitId` and `tcpPort` come from the `modbus` object.
- A host refuses a wrong size (not 32 + 32 x entryCount), an unknown version,
  overlaps, or a PackedId the descriptor lacks. It ignores a fingerprint that
  does not match, and says why, as for `values.bin`.
- Size: a 32-byte header and 32 bytes per value, about 9.6 KB for 300 scalar
  Fields (computed, not measured), bounded at 4 MiB. An empty file is no map.

A host joins the entries to the descriptor it has already read, which gives
paths, names, types, and VL-1's units, ranges and defaults; nothing is
repeated in the map.

## The telemetry client

The client shows and exports the map; it never speaks Modbus.

- **The SDK** parses TMB1 without Qt (`wire/ModbusMapWire.hpp`).
  `ConnectionSession` reads the file beside `subscribe.bin` as the connection
  becomes ready, checks the fingerprint, and offers `modbusMap()`. The file is
  a protocol file, so the host keeps it read-only.
- **Details**, for a selected Field, gets a Modbus line, for example
  `Modbus  Holding 0x3000 · 43001 · FC 03/06/16 · Int16 x 0.1 V · range 0..500 V`,
  with Copy. A struct shows the range of its members, and each member row its
  own address.
- **The Device tree**: the right-click menu of a group or a Field gets **Export
  Modbus map of "power/metrology"...**, which exports what is under that node.
- **Device › Export Modbus map...** exports the whole device. It is enabled when
  the device publishes a map; otherwise its tooltip says the device publishes
  none.
- **Offline.** With a project open, the client keeps `descriptor.bin` and
  `modbus.bin` in `devices/<device>/telemetry/`, so the map can be exported
  without the device. (A project keeps no descriptor today; this adds it.)
- The Viewer opens `modbus.bin` as a table, like the other protocol files.

The export dialog keeps the last choices, so a repeat export is a right click
and Save:

- **Format:** CSV, one row per value; Excel, a sheet per table, each with a
  header row, frozen panes and a filter. SCADA tag imports (KEPServerEX's CSV,
  then Ignition's tag JSON) when a user names one.
- **Columns:** the 0-based hex address and the Modicon number side by side,
  then table and function codes, path, name, type, served type and scale,
  registers, access, unit, range, default, origin (pin, lock, automatic), and a
  mark on a Field wider than one request.
- **Header:** the device, the map hash, the word order and the unit id.
- **Scope:** the node right-clicked, or the whole device.

The file is named after the device and the date, for example
`bench-a-modbus-2026-12-12.xlsx`, and saved in the project's folder when a
project is open.

## Steps

1. **MB-1a**: the constant map with the automatic layout, pins, scope and scale;
   the off switch; `modbus::Server` with function codes 01-06, 15 and 16 and
   Modbus TCP framing; `modbus.bin` served by `DeviceServer`. Checked on the
   host against a reference master (pymodbus), and on the Cortex-M7 build: no
   heap, the size and the compile time recorded.
2. **MB-1b**: the optional lock - `telemetry_modbus_lock.hpp`, the recorder with
   its tests and README, the CMake function, the CubeIDE line.
3. **MB-1c**: the TMB1 parser and `ConnectionSession`, then UX (Details, the
   Viewer codec, the export dialog), then the client (the menus, the project
   keeping both files).
4. **MB-1d**: Commands and Services as triggers, requests, responses and
   statuses. The SDK part is built (12 December 2026); the client's lines and
   export follow in UX and the client.
5. **MB-1e**: RTU framing, and device identification (0x2B/0x0E) from
   `identity.bin`. Built 12 December 2026.
6. Later, only when the owner says: the analyser's hand-written Acuvim mirror
   as a pinned map. That project is legacy and hands-off today.

## Decisions

Taken on 12 December 2026:

1. **The map is a separate file**, `/telemetry/modbus.bin`; the descriptor never
   carries Modbus.
2. **The declarations are separate** from the Model, in `modbus_map.hpp`.
3. **No Modbus client** in the SDK or the client; third-party masters poll the
   device.
4. **Scope by default: everything Modbus can carry**, narrowed by `mb::only`,
   `mb::except` or `mb::readOnly()`.
5. **Read-only Fields are input registers** (FC 04); `mb::readOnlyAsHolding()`
   for tools that read only FC 03.
6. **The lock is optional**, recorded after the build, and checked by
   `modbus_lock.py check` in the Release build or CI.

Proposed and not contradicted, to be confirmed when MB-1a starts:

7. **Word order:** high word first by default.
8. **Commands and Services** in MB-1d, after the Fields: built so on 12
   December 2026.
9. **Export formats first:** CSV and Excel; SCADA formats when a user names one.
10. **Addresses in the export:** the 0-based hex address and the Modicon number
    side by side.
11. **The automatic layout:** one continuous run per table.
