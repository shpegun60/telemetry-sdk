# Universal code generator

The optional host tool turns a **binary Descriptor v3.1** into C++20 DTOs,
endpoint contracts and standalone C++/TypeScript/JavaScript codecs. The native
STM32 model, structures, reflection, Encoded API, Descriptor v3.1, Values v3.0
and RPC v1.0 retain their existing contracts. Firmware does not run this tool.
A v3.0 descriptor is refused: "Descriptor v3.0 is not supported: this SDK reads
descriptor v3.1 only".

Every descriptor generates one form: group namespaces and objects
with endpoint constants (`device_api::adc::Config`) and endpoint handles by path:
C++ `device.read<"adc/Config">(callback)` and, with `--client-runtime`, TS/JS
`await device.read('adc/Config')`. A descriptor may carry type names, a group tree
and attributes. A flat descriptor's catalogs of one name form one root group of
all three families; two endpoints of different families that share a name there
take a kind suffix (`control::Reset_Field`, `control::Reset_Command`) and have no
path form. There are no per-family symbols (`fields::`, `commands::`,
`services::`): the group form is the one form. See
[type names, group trees and endpoint handles](GeneratedNamesAndHandles.md) and
the [API map](../user/APIOverview.md#одна-операція-в-чотирьох-місцях).

## Generate an SDK

Python 3.10 or newer and the repository checkout suffice for C++/JS/TS. No Python packages,
compiler, device, RPC connection or network access are needed for generation.
From the repository root:

```sh
python3 -m tools.telemetry_codegen inspect descriptor.bin
python3 -m tools.telemetry_codegen generate descriptor.bin --targets cpp,ts,js --namespace device_api --output /tmp/device-sdk
python3 -m tools.telemetry_codegen generate descriptor.bin --targets cpp,ts,js --namespace device_api --output /tmp/device-sdk --check
```

`--targets` accepts a comma-separated selection of `cpp`, `ts`, `js`; the
default is `cpp,ts,js`. The Qt/QML target and the UX starters left the generator
with the Static GUI (the client's ROADMAP B5): the GUIs use the Dynamic client,
which reads any device's descriptor at run time and needs nothing generated.
`--targets qml` and `--ux-starter` are refused before anything is written.
`--namespace` is a valid ASCII C++ namespace, optionally nested with `::`.
It changes C++ namespaces and their directory paths. JS/TS expose named catalog
exports from `device.js`/`device.ts` instead of an extra namespace wrapper.

Optional `--wire-editing` adds preserving codecs to selected C++/JS/TS targets.
They retain the original NaN wire representation when the edited value is still
NaN; finite values, infinities and signed zero encode normally. Ordinary
`encode` and generation without this option remain unchanged.

C++ adds `codec::encodePreserving(value, originalPayload, output)` with caller-owned,
exact-size, stable and disjoint spans. Complete original-payload validation,
length and overlap checks happen before output changes. No allocation or
scratch DTO is introduced. See the [C++ contract](GeneratedCppApi.md).

JS/TS adds `encodePreserving(value, originalPayload)` to value codecs and writable
bindings; it owns an original-payload copy before reading edited properties.

For the default namespace the outputs are:

| Target | Files |
| --- | --- |
| C++ | `cpp/device_api/Types.hpp`, `Schema.hpp`, `Endpoints.hpp`, `Codec.hpp`, `TelemetryBindings.hpp`, `EncodedBindings.hpp`, `RpcBindings.hpp`, `ClientBindings.hpp` |
| JavaScript | `js/device.js`, `js/device.d.ts`; with declared limits also `js/device.limits.js`, `js/device.limits.d.ts` |
| TypeScript | `ts/device.ts`; with declared limits also `ts/device.limits.ts` |
| Receipt | `manifest.json` |

Units, ranges, steps and defaults the device declares become constants: beside the
value in [C++](GeneratedCppApi.md#units-ranges-steps-and-defaults), in the module
`device.limits` in [JS/TS](GeneratedTsJsApi.md#units-ranges-steps-and-defaults). A
descriptor that declares none generates the same files as before, byte for byte. The
limits are part of the descriptor's bytes and of its fingerprint, so a device with
another range is another schema to the generated client
([schema admission](GeneratedSchemaCompatibility.md)).

The receipt records generator version, descriptor SHA-256, schema fingerprint,
wire version, options, generated-file hashes and original-to-generated symbol
mapping. Type IDs remain the original descriptor IDs. Definitions include the
endpoint-reachable dependency closure; arrays use loops instead of expanding
one expression per element. Void support is retained even in an empty schema.

The validated immutable IR is shared by all backends. The production parser
is the existing independently tested parser promoted from
`tests/core/descriptor/parser.py`; that path remains a compatibility
facade. There is one Python parser implementation.

## Read a descriptor: `inspect`

`inspect` prints JSON for a program: the identity, every endpoint, the symbols and
the attribute areas as raw hexadecimal. `--table` prints what a person looks for, a
line for each value with what the device
[declares](../user/ValueLimits.md) for it:

```sh
python3 -m tools.telemetry_codegen inspect descriptor.bin --table
python3 -m tools.telemetry_codegen inspect descriptor.bin --csv --output descriptor.csv
```

```text
path                 type                            access      unit     range                         step  default
-------------------  ------------------------------  ----------  -------  ----------------------------  ----  ----------------------------
adc/Config           adc::Config                     read/write
adc/Config.rateHz    u32                             read/write  Hz       100 to 10000                  100   1000
adc/Config.mode      adc::Mode                       read/write           Idle (0), Run (1), Fault (2)        Run (1)
adc/Config.gains     f32[3]                          read/write  V/V      -1.5 to 10                    0.5   [1, 2, 3]
adc/Config.window    adc::Window                     read/write                                               {size: 256, mode: Fault (2)}
adc/Windows[].size   u16                             read/write  samples  1 to 4096                           512
adc/channel1/Gain    f32                             read/write  V/V      0 to 10                       0.25  1
adc/Measure          (adc::Request) -> adc::Reading  service
adc/Measure.delayMs  u16                             request     ms       1 to 5000
adc/Measure.voltage  f32                             response    V        0 to 300
```

- A struct's members stand below its Field, the members of a request and of a
  response below their Command or Service. An array is one line; `[]` in a path is
  every element of an array of structs.
- A cell is empty where the device declares nothing. An enum shows its names and
  numbers in the range column.
- A struct's limits belong to its type, so a struct used in two Fields shows the
  same ones in both. A member that is a struct may have a default for the whole
  struct beside the defaults of that struct's own members; both are shown.
- An `f32` is the shortest decimal that reads back to the same `f32`.
- In a console the table is as wide as the window, from 80 to 160 columns, and a
  long cell goes on in the lines below. In a file it is up to 160 columns wide. The
  table cuts an array of more than 8 elements; the CSV has all of it.
- `--csv` writes the same rows as RFC 4180 says, with a byte order mark for Excel
  when it does not go to a console.

Units hold characters such as `°`, `µ` and `Ω`. A redirected table is UTF-8 on every
code page. The one exception is `>` in Windows PowerShell 5.1, which reads a program's
output in the console's code page and writes it again as UTF-16: give `--output FILE`
there. It writes the table, the CSV or the JSON as UTF-8.

## Output ownership

Generation validates and renders before publishing a sibling staging tree.
Existing manifests identify owned outputs. Unchanged owned outputs can be
updated or removed when targets change. Modified owned files and collisions
with unowned files are refused. Unrelated regular files are preserved.
Symlinks/junctions are refused. Failed publication restores the previous tree;
an unexpected backup is retained rather than deleting its only copy.

Output directories and their parents must be trusted and must not have path
components concurrently replaced by another process. Ownership checks and
publication are separate filesystem operations, so they do not provide an atomic
guarantee against concurrent symlink or junction substitution. The same
[output-root assumption](../Modules.md#cmake) applies to build and installation.

`--check` makes no changes and fails for changed, missing or obsolete owned
outputs, options or receipt data. Generated files are reproducible UTF-8 text
without timestamps. Keep edited application code outside generated files.

## Retrieve a descriptor

Offline input is the primary workflow. A bounded Resource downloader also
discovers an exact path through LIST, validates STAT, follows chunked READ
cursors and validates the complete descriptor and fingerprint before returning.
Its `exchange(bytes) -> bytes` callback consumes one complete Resource packet
and returns one complete reply. The application supplies framing, a timeout,
serialization and peer/session ownership for its transport.

```python
from tools.telemetry_codegen.resource import fetch
descriptor = fetch(my_complete_packet_exchange, "/telemetry/descriptor.bin")
```

For peers that explicitly place complete Resource packets directly in UDP
datagrams, a standard-library adapter is available:

```sh
python3 -m tools.telemetry_codegen fetch --host 192.0.2.10 --port 9000 --timeout 2 --path /telemetry/descriptor.bin --output descriptor.bin
```

This UDP adapter adds no retries or authentication. It cannot be used for an
arbitrary existing UART/TCP/UDP framing protocol. Supply its framing adapter
through the Python callback instead. No TCP framing format is introduced.

**From your own model.** The descriptor a `DeviceServer<model>` serves is in the
program as `DeviceServer<model>::packedDescriptor` (a `std::array` of bytes):
write it to a file on a computer, or from a tiny host program built on the
same model header, and generate from that file. A device with a
`DeviceServer` needs no fetch. [The Static client over TCP](../../examples/static_client_tcp/README.md)
does this and then talks to the server with the generated client.

## Use and verify

See [generated C++](GeneratedCppApi.md), [generated JS/TS](GeneratedTsJsApi.md)
and [schema admission](GeneratedSchemaCompatibility.md). Runnable examples:
[standalone/CMake](../../examples/codegen_cpp/README.md),
[Encoded](../../examples/codegen_cpp/ENCODED.md),
[RpcClient](../../examples/codegen_cpp/RPC.md),
[web](../../examples/codegen_web/README.md).

The [repeatable suite](../../tests/codegen/README.md) executes native canonical
fixtures, generated C++, generated JS and actual TS-compiled JS, direct Encoded
dispatch and real Resource/RpcMailbox exchanges. It also records identical-DTO
native/generated host timing, compilation, binary sizes and optional Cortex-M7
section/stack reports. Existing native Codec already uses compile-time templates;
generation is not a claim that a runtime type-graph walk was removed from it.
Report measured differences for the selected compiler/profile. Host timings
and offline ARM artifacts do not establish STM32 execution speed.

The [2026-10-18 qualification](../qualification/CodeGeneratorQualification.md) records executed
gates, review fixes, negative controls and measured native/generated costs.
