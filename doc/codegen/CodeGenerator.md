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

On Windows [a program with a window](CreateClientCode.md) does the same without a
command line: it reads the device, shows every file before it makes one, and gives the
first lines of code.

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

Optional `--qt-session` is for a Qt program: it adds `<namespace>::Device`, the device with its types over a
[`ConnectionSession`](../client/QtConnectionSession.md), and the description that every connection is compared with. In a CMake project
[`telemetry_device_types()`](../user/DeviceTypes.md) runs it when the description changes, and the generator that comes with an
installed `qt_connection` (`share/telemetry/tools/telemetry_codegen`) is the one it runs.

For the default namespace the outputs are:

| Target | Files |
| --- | --- |
| C++ | `cpp/device_api/Types.hpp`, `Schema.hpp`, `Endpoints.hpp`, `Codec.hpp`, `TelemetryBindings.hpp`, `EncodedBindings.hpp`, `RpcBindings.hpp`, `ClientBindings.hpp`; with `--qt-session` also `Device.hpp`, `Description.cpp` |
| JavaScript | `js/device.js`, `js/device.d.ts`; with declared limits also `js/device.limits.js`, `js/device.limits.d.ts` |
| TypeScript | `ts/device.ts`; with declared limits also `ts/device.limits.ts` |
| Receipt | `manifest.json` |

Units, ranges, steps, decimals and defaults the device declares, and what it asks before a Command, become constants: beside the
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
path                 type                            access      unit     range                    step  default               decimals  ask
-------------------  ------------------------------  ----------  -------  -----------------------  ----  --------------------  --------  -----------------------
adc/Config           adc::Config                     read/write
adc/Config.rateHz    u32                             read/write  Hz       100 to 10000             100   1000
adc/Config.mode      adc::Mode                       read/write           Idle (0), Run (1),             Run (1)
                                                                          Fault (2)
adc/Config.gains     f32[3]                          read/write  V/V      -1.5 to 10               0.5   [1, 2, 3]             1
adc/Config.window    adc::Window                     read/write                                          {size: 256, mode:
                                                                                                         Fault (2)}
adc/Windows[].size   u16                             read/write  samples  1 to 4096                      512
adc/channel1/Gain    f32                             read/write  V/V      0 to 10                  0.25  1                     2
adc/Measure          (adc::Request) -> adc::Reading  service                                                                             "Ten seconds without
                                                                                                                                         readings."
adc/Measure.delayMs  u16                             request     ms       1 to 5000
adc/Measure.voltage  f32                             response    V        0 to 300                                             1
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
- `decimals` is how many digits are shown of the value, and `ask` what a person is asked before the Command
  or the Service is called: the device's sentence in quotes, or `yes` without one. A table of a device that says neither
  has no such columns; the CSV has them always, at its end.
- `--csv` writes the same rows as RFC 4180 says, with a byte order mark for Excel
  when it does not go to a console.

Names and units hold characters such as `°`, `µ` and `Ω`. The JSON, the table and the
CSV are UTF-8 on every code page when they are redirected. The one exception is `>` in
Windows PowerShell 5.1, which reads a program's output in the console's code page and
writes it again as UTF-16: give `--output FILE` there. It writes each of them as UTF-8.

## Output ownership

Generation validates and renders before publishing a sibling staging tree.
Existing manifests identify owned outputs. Unchanged owned outputs can be
updated or removed when targets change. Modified owned files and collisions
with unowned files are refused. Unrelated regular files are preserved.
Symlinks/junctions are refused.

With `--keep-changed` files that were changed by hand are updated too: the version
that was there stays beside the new one as `Types.hpp.mine`, the next one as
`Types.hpp.mine2`. No compiler and no `*.hpp` in a project picks such a file up.

**An update that is cut off leaves every file whole.** The new files are written
beside the folder first, and a journal says what is being done; only then are they put
in place. When a step fails - a full disk, a locked file - the old files are put back
at once. When the process itself is ended, the next run on that folder first finishes
or undoes what was begun, before it does anything else; `--plan` does so too, `--check`
changes nothing. Two runs on one folder at the same time are refused.

Usually the whole folder is exchanged in one move. Windows does not allow that while
an editor watches the folder or a terminal stands in it; then the files are exchanged one
by one, with the same promise. Only a file that another program really locks
makes the update fail, and then nothing is changed.

A process that is stopped can leave three things beside the folder until the next run: the journal
`.telemetry-codegen-<folder>.journal` and the folders it names. They can be deleted by
hand only when the folder itself is complete.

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

This UDP adapter adds no retries or authentication.

A device with the SDK's [TCP profile](../../lib/integration/tcp/README.md), or its serial
one (COBS frames with a CRC-16), is read with `--link`:

```sh
python3 -m tools.telemetry_codegen ports
python3 -m tools.telemetry_codegen fetch --link tcp --host 192.0.2.10 --port 5577 --identity --output descriptor.bin
python3 -m tools.telemetry_codegen fetch --link serial --device COM3 --baud 115200 --identity --output descriptor.bin
```

It sends LIST, STAT and READ only, so nothing is written to the device. `--identity`
keeps the device's `identity.bin` beside the descriptor, which gives the code its name
in a plan. Serial needs nothing to be installed: [pyserial](../../tools/pyserial/README.md)
is a file of this repository. For any other framing supply an
adapter through the Python callback.

**From your own model.** The descriptor a `DeviceServer<model>` serves is in the
program as `DeviceServer<model>::packedDescriptor` (a `std::array` of bytes):
write it to a file on a computer, or from a tiny host program built on the
same model header, and generate from that file. A device with a
`DeviceServer` needs no fetch. [The Static client over TCP](../../examples/static_client_tcp/README.md)
does this and then talks to the server with the generated client.

## Answers for a program

A window over the generator does not have to know any of its rules. With `--json` the
commands answer in JSON, in ASCII, with a state by a fixed name, its facts and, for a
problem, the text of the console as `detail`. Another program starts the generator by its
path, from any folder:

```sh
python -I <sdk>/tools/telemetry_codegen fetch --link tcp --host 192.0.2.10 --port 5577 --identity --json --output D/descriptor.bin
python -I <sdk>/tools/telemetry_codegen generate D/descriptor.bin --plan --inside --json --output FOLDER
```

`generate --plan` says what would happen and does nothing:

- `--inside`: `FOLDER` is the one the user chose for the code of any device. The code goes into a folder of the
  device's own name in it, in safe letters: `Motor drive` into `motor_drive`. When `FOLDER` itself holds
  generated code it is that folder. Without `--inside` the files go into `FOLDER` itself.
- `--targets` and `--namespace` that are not given are taken from the folder's own `manifest.json`, else from the
  device. So is `--device-name`, from `identity.bin` beside the descriptor.
- The exit code is 0 whenever there is a plan, and 1 for a description that cannot be used.

```json
{
  "state": "changed-by-hand",
  "facts": {"count": 1, "path": "cpp/motor_drive/Types.hpp"},
  "device": {"id": "MD-0042", "name": "Motor drive", "model": "MD7", "firmware": "1.4.2"},
  "summary": {"fields": 5, "commands": 1, "services": 1, "groups": ["adc", "metrology"], "fingerprint": "0x..."},
  "suggested_namespace": "motor_drive",
  "output": "C:\\Projects\\motor\\generated\\motor_drive",
  "from_folder": true,
  "targets": ["cpp"],
  "namespace": "motor_drive",
  "files": [
    {"path": "cpp/motor_drive/Types.hpp", "state": "changed by hand", "becomes": "updated",
     "kept_as": "cpp/motor_drive/Types.hpp.mine"},
    {"path": "manifest.json", "state": "same"}
  ],
  "count": 9,
  "manifest": "manifest.json",
  "examples": {"cpp": {"code": "#include <motor_drive/ClientBindings.hpp>...", "reads": "adc/channel1/Gain",
                       "folder": "cpp", "path": "C:\\Projects\\motor\\generated\\motor_drive\\cpp"}},
  "create": ["generate", "D\\descriptor.bin", "--output", "...", "--keep-changed"]
}
```

`create` is the command that does it; add `--json` and it answers `created` or why not. It is
missing when there is nothing to do (`up-to-date`) or something has to be chosen first. For a folder that
holds another device's code, `alternative` names a free one beside it. `examples` are the first lines of a program that
reads one value of this device; a check compiles them. Those of `js` and
`ts` are there with `--client-runtime`, which makes the `handles` file they import.

The states are listed in [answers.py](../../tools/telemetry_codegen/answers.py), with what a
person is told for each in [the window's table](../../tools/create_client_code/README.md#what-it-says).
Later versions may add states and keys; the ones that are there keep their meaning. `fetch --json` answers with a line for
each step (`{"progress": "reading", "read": 1200, "size": 3656}`) and one with the state at the end.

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
