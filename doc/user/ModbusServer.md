# Serving Modbus from the Model

[Value limits](ValueLimits.md) · [Modbus map design](../ModbusMap.md) ·
[the checks](../../tests/modbus_server/README.md)

A device with a telemetry Model can also answer Modbus, from the same Model and
the same getters and setters. Masters such as a SCADA, a PLC or a vendor tool
read and write it on port 502. Telemetry hosts read the map from
`/telemetry/modbus.bin` and keep using the device tree. The SDK has no Modbus
client.

## Declare a map

Put the map in its own header beside the composition file. The branch files
and the Model are not touched.

```cpp
// modbus_map.hpp, beside model.hpp
#include "model.hpp"
#include <telemetry/modbus/Map.hpp>

namespace mb = telemetry::modbus;
inline constexpr auto modbusMap = mb::map<model>();     // everything, automatic addresses
```

Writable Fields go to holding registers, read-only ones to input registers, and
a scalar bool to coils or discrete inputs. A struct or an array is one block of
registers, member after member, with a bool inside it taking one register.

| Value | Registers |
| --- | --- |
| u8, s8, u16, s16, an enum of that width, a bool inside a struct | 1 |
| 32-bit values | 2 |
| 64-bit values | 4 |

The map is computed at compile time and sits in flash as one 24-byte run per
Field. It adds nothing to the descriptor.

Options narrow it or fix addresses; each is optional:

```cpp
inline constexpr auto modbusMap = mb::map<model>(
    mb::only("power/metrology", "adc/Config"),                // scope; the default is everything
    mb::except("power/metrology/Debug"),
    mb::pin("power/metrology/Voltage", 0x3000),               // a whole Field at a fixed address
    mb::scaled("power/metrology/Current", 0.01, mb::UInt16),  // registers carry round(value / 0.01)
    mb::wordOrder(mb::LowWordFirst),                          // the default is high word first
    mb::unit(1));                                             // the default answers any unit id
```

- `readOnly()` serves every value as an input, so no master can write.
- `readOnlyAsHolding()` serves read-only values as holding registers, for tools
  that read only with function code 03. Writes to them are refused.
- A pin and a scale name a whole Field. A member path such as
  `adc/Config.gain` does not compile, and neither does a path that names
  nothing, overlapping pins, or a map past address 65535. The full list is in
  [the design](../ModbusMap.md#addresses).

## Serve it

Component `modbus_server` (it brings `core` and `resource`):

```cpp
#include <integration/modbus/Server.hpp>

telemetry::modbus::Server<modbusMap> modbus;

// In the owner loop, for each Modbus TCP ADU the application took from port 502:
std::array<std::byte, telemetry::modbus::maxTcpBytes> reply;
const auto out = modbus.serveTcp(request, reply);  // the bytes to send back; empty for none
```

`serve(pdu, reply)` handles a bare PDU, for a transport that frames its own.
The application owns the socket or the UART, as it does for telemetry.

**Function codes:** 01, 02, 03, 04, 05, 06, 15 and 16.

**Calls:**
- A Field's getter runs once per request, however many of its registers are
  asked for.
- Its setter runs once, after one read when the write covers only part of a
  struct or an array.
- The setter stays the authority.

**Values:**
- A read may start or end inside a value.
- A write must cover whole values.

**Exceptions:**

| Code | When |
| --- | --- |
| 02 | An address that maps to nothing, half a value, or a write to a read-only value |
| 03 | A value its type cannot hold (300 in a u8, a code its enum lacks), a value outside the range its Field or member declares ([Value limits](ValueLimits.md)) - checked before the setter runs - or a value the setter refuses |
| 06 | The setter answers Busy |
| 04 | A failure |

A write over several Fields is not atomic: the Fields before the one that
fails stay written.

**At run time:** `serve(false)` stops every reply and empties `modbus.bin`.
`setUnit(id)` changes the unit id and `setTcpPort(port)` the port the file
names.

**Cost:** no heap. On Cortex-M7 at `-Os` the server's code is about 5.2 KB for
the check's Model; its RAM is one value buffer and the Model's Field scratch.

## Publish the map

A `DeviceServer` built with `.modbus = true` takes the Modbus server first and
lists `/telemetry/modbus.bin` after the telemetry's files:

```cpp
tcp::DeviceServer<model, {.files = 1, .modbus = true}> server{
    modbus, resource::file("/logs/events.csv", eventLog)};
```

Without a `DeviceServer`, put `modbus.file()` in the application's own file
table. The file (TMB1) has one entry per value: table, address, width, Field,
byte offset, scalar, served scalar and scale. A host joins it to the descriptor
for names, units and ranges, and the design describes
[its layout](../ModbusMap.md#the-map-as-a-device-file-telemetrymodbusbin).

## Freeze the layout (optional)

Without a lock, a Field added in the middle moves the automatic addresses
after it. That is fine for one's own tools. For a SCADA project, pin the few
addresses it uses, or freeze the whole layout with the lock.

[tools/modbus_map/modbus_map.py](../../tools/modbus_map/README.md) records the
lock from the firmware it built: `telemetry_modbus_lock.hpp`, kept beside
`telemetry_config.hpp`. The map picks it up by itself. In the next build:
- every locked value keeps its address;
- a new value goes after the last address of its table;
- a removed one leaves a hole that is never reused;
- deleting the file starts a fresh layout;
- pins still win over the lock.

- **CubeIDE**, Post-build steps:
  `python ../tools/modbus_map/modbus_map.py record ${ProjName}.elf --lock ../Core/Inc/telemetry_modbus_lock.hpp`
- **CMake**: `telemetry_modbus_lock(firmware)`, or
  `telemetry_modbus_lock(firmware CHECK)` in a Release build, which fails
  when the lock would change.
- **One map without the project's lock**: `mb::map<model>(mb::noLock())`, or
  `mb::lock(otherLines)` for another lock.

`modbus_map.py verify <host> <modbus.bin>` polls a running device by its map
and names any entry that answers wrongly.

## Switch it off

| How | Effect |
| --- | --- |
| Not declared | No Modbus code or data in the image. |
| `#define TELEMETRY_MODBUS 0` in `telemetry_config.hpp` | Every map is empty. The Server answers nothing and its file is empty. `.modbus` is accepted and lists nothing. `telemetry::modbus::enabled` tells the application to skip port 502. |
| `modbus.serve(false)` at run time | The Server answers nothing, and the file stays listed with 0 bytes. |
