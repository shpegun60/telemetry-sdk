# Telemetry checks

## Which suite checks which part of `lib`

A name is the suite's directory under `tests/`. A suite that touches several parts
stands at the part it is about.

| Part | Suites |
| --- | --- |
| `lib/telemetry`: Model, Fields, Commands, Services | [core/endpoints](core/endpoints/run.py), [core/model](core/model/run.py), [core/service](core/service/run.py), [core/group_tree](core/group_tree/README.md), [core/traversal](core/traversal/README.md), [core/borrowed](core/borrowed/README.md), [core/ergonomics](core/ergonomics/README.md), [core/field_variables](core/field_variables/README.md), [core/ordinary_class](core/ordinary_class/run.py), [docs](docs/README.md), [core/scalability](core/scalability/README.md) |
| `lib/telemetry`: types, reflection, codec, encoded dispatch | [core/types](core/types/run.py), [core/reflection](core/reflection/run.py), [core/facade](core/facade/run.py), [core/registry](core/registry/run.py), [core/codec](core/codec/README.md), [core/encoded_dispatch](core/encoded_dispatch/README.md), [runtime_schema](runtime_schema/README.md) |
| `lib/telemetry`: descriptor and Values | [core/descriptor_core](core/descriptor_core/README.md), [core/descriptor](core/descriptor/README.md), [core/type_names](core/type_names/README.md), [resources/providers](resources/providers/README.md), [core/value_limits](core/value_limits/README.md), [field_by_hand](field_by_hand/README.md) |
| `lib/telemetry`: contract, build and size | [core/freeze](core/freeze/README.md), [core/qualification](core/qualification/README.md), [core/mcu](core/mcu/README.md), [component_sets](component_sets/README.md), [manual_integration](manual_integration/README.md), [modules](modules/README.md), [sdk_packages](sdk_packages/README.md), [sdk_metadata](sdk_metadata/README.md), [stack_measure](stack_measure/README.md) |
| `lib/common`, `lib/delegate`: IDs, slots, numbers, delegates | [core/ids_and_slots](core/ids_and_slots/README.md) |
| `lib/resource` | [resources](resources/README.md), [cobs](cobs/README.md) |
| `lib/wire`: parsers | [wire_bounds32](wire_bounds32/README.md), [identity_web](identity_web/README.md), [device_files](device_files/README.md) |
| `lib/client`: queue, DeviceClient, RPC client, web runtime | [async_client](async_client/README.md), [client_module](client_module/README.md), [client_web](client_web/README.md), [client_handles](client_handles/README.md), [rpc/client](rpc/client/README.md), [transport_dma](transport_dma/README.md) |
| `lib/integration/dynamic` | [dynamic_client](dynamic_client/README.md), [client_dynamic_web](client_dynamic_web/README.md), [sdk_conformance](sdk_conformance/README.md) |
| `lib/integration/batch` | [batch](batch/README.md), [batch_static](batch_static/README.md), [client_batch_web](client_batch_web/README.md), [qt_batch](qt_batch/README.md) |
| `lib/integration/read_many` | [read_many](read_many/README.md), [read_many_static](read_many_static/README.md), [client_read_many_web](client_read_many_web/README.md), [qt_read_many](qt_read_many/README.md), [read_many_serial](read_many_serial/README.md) |
| `lib/integration/encoded`: pushed values | [lists](lists/README.md), and of the form before SDK 1.8.0 [push](push/README.md), [push_web](push_web/README.md) |
| `lib/integration/inspector`, `workbench` | [inspector](inspector/README.md), [workbench](workbench/README.md) |
| `lib/integration/rpc`, `telemetry/v3` mailbox and sessions | [rpc/mailbox](rpc/mailbox/README.md), [rpc/sessions](rpc/sessions/README.md) |
| `lib/integration/tcp`, `link`, `qt`, `serial`, `files` | [tcp_stream](tcp_stream/README.md), [link_transport](link_transport/README.md), [qt_transport](qt_transport/README.md), [serial_trace](serial_trace/README.md), [serial_port](serial_port/README.md), [lost_answers](lost_answers/README.md), [unknown_numbers](unknown_numbers/README.md), [device_files](device_files/README.md), [device_types](device_types/README.md), [device_server_buffers](device_server_buffers/README.md), [files_discovery](files_discovery/README.md), [connection_session](connection_session/README.md), [static_client_tcp](static_client_tcp/README.md) |
| The protocol as a whole: bytes and exchanges of every scenario | [wire_cost](wire_cost/README.md) |
| `lib/integration/modbus`, `lib/telemetry/modbus` | [modbus_layout](modbus_layout/README.md), [modbus_map](modbus_map/README.md), [modbus_server](modbus_server/README.md) |
| `web` and `tools` | [structured_client](structured_client/README.md), [codegen](codegen/README.md), [create_client_code](create_client_code/README.md), [cpp_wire_editing](cpp_wire_editing/README.md), [telemetry_cli](telemetry_cli/README.md), [sdk_metadata](sdk_metadata/README.md), [connection_session](connection_session/README.md), [api_listing](api_listing/run.py) |
| Hardware builds and receipts, editor | [h7s_support](h7s_support/README.md), [nucleo_h7s3l8](nucleo_h7s3l8/README.md), [editor](editor/README.md) |

Every suite has a step in [the CI workflow](../.github/workflows/ci.yml), directly or through
another runner (`workbench` runs with `inspector/run.py`). For `nucleo_h7s3l8`, CI verifies the saved
evidence and runs the hardware script and the owner's flash tool against mocks (`CheckRunner.ps1`,
`CheckFlashMyDevice.ps1`), never a board. The firmware's own checks are in
[its example](../examples/nucleo_h7s3l8/README.md#host-contract-checks).

`tests/core` holds the suites of the CMake component `core`. Beside it,
`tests/rpc` holds the three RPC suites, `tests/resources/providers` the Values and
Descriptor providers, and `tests/structured_protocol` and `tests/structured_client`
check the examples of the same names.

| Directory | Covers |
| --- | --- |
| [core/borrowed](core/borrowed/README.md) | `const T&` Field and Service results, their lifetime, wire parity and ARM code |
| [core/codec](core/codec/README.md) | canonical little-endian decode, exact lengths, object lifetime, Workspace, both byte orders |
| [core/descriptor](core/descriptor/README.md) | the descriptor bytes: golden files, fingerprint, an independent Python parser |
| [core/descriptor_core](core/descriptor_core/README.md) | the descriptor without the Resource layer |
| [core/encoded_dispatch](core/encoded_dispatch/README.md) | encoded dispatch over a group-tree Model |
| [core/endpoints](core/endpoints/run.py) | mixed Fields and Commands: scalar, enum, array and struct; storage budgets and code |
| [core/ergonomics](core/ergonomics/README.md) | the ergonomic helpers against the manual forms, and their ARM code |
| [core/facade](core/facade/run.py) | the reflection facade and the rules for callables |
| [core/field_variables](core/field_variables/README.md) | Fields bound to variables |
| [core/ordinary_class](core/ordinary_class/run.py) | A class that knows nothing of telemetry, bound as it is: setters that return nothing, functions without `noexcept`, exceptions on and off, and what stays refused |
| [core/freeze](core/freeze/README.md) | the frozen API, type, status, limit and wire contract |
| [core/group_tree](core/group_tree/README.md) | a Model mounted from branch files, path access and named endpoint handles |
| [core/ids_and_slots](core/ids_and_slots/README.md) | IDs, slots, numeric conversions and delegates |
| [core/mcu](core/mcu/README.md) | probe bodies on the host, Cortex-M7 builds and the H7S board receipt |
| [core/model](core/model/run.py) | Service tables and the encoded Model: local, global and encoded routing |
| [core/qualification](core/qualification/README.md) | a multi-file consumer: retained ARM symbols, bounds, direct code |
| [core/reflection](core/reflection/run.py) | the pinned PFR and compiler probes behind reflection |
| [core/registry](core/registry/run.py) | compile-time TypeRegistry: deduplication and structural type identity |
| [core/scalability](core/scalability/README.md) | bounded catalogs, type graphs and module integration |
| [core/service](core/service/run.py) | native Service binding and weak overrides |
| [core/traversal](core/traversal/README.md) | ordered metadata access, visit, runtime `readAs` and `writeAs` |
| [core/type_names](core/type_names/README.md) | descriptor v3.1 type names and attribute areas in C++, JavaScript and Python |
| [core/types](core/types/run.py) | the supported wire types, enum dictionaries and compile refusals |
| [core/value_limits](core/value_limits/README.md) | ranges, units, defaults, steps, decimals and questions in three decoders |
| [rpc/mailbox](rpc/mailbox/README.md) | RpcMailbox: transfer and state contract, retries, no heap, H7S UART |
| [rpc/client](rpc/client/README.md) | the typed outgoing RPC client: packets, retry, uncertain outcomes |
| [rpc/sessions](rpc/sessions/README.md) | several independent mailboxes, sessions, tickets and reuse |
| [resources/providers](resources/providers/README.md) | DescriptorFile, ValuesFile and the application resource facade |
| [structured_protocol](structured_protocol/README.md) | the optional Bind/Exchange example of `examples/structured_protocol` |
| [structured_client](structured_client/README.md) | the JavaScript payload codec against a C++ device; the Qt Core console example |

## The suites

The optional [connection Session suite](connection_session/README.md) checks a
packed, offline-installed JS/TS consumer, deterministic bootstrap/recovery,
actual local close fences and native Encoded parity over the existing FIFO.

The active checks use the final C++20 telemetry API. Core tests do not require
Qt. The resource, protocol and client suites have separate runners; the CI
matrix also builds Cortex-M7 objects and the optional Qt transport and client modules.

The generator emits C++, JS and TS only: the Qt/QML target and its UX extension
hook left with the Static GUI (the client's ROADMAP B5). The generator's one group
form is checked by the [code generator suite](codegen/README.md).

The optional [code generator suite](codegen/README.md) independently executes
generated C++ and JS/TS through direct Encoded and Resource/RPC paths, with
native canonical fixtures, strict TypeScript, sanitizers and offline ARM reports.
Its build directory must be outside the repository.

The [DynamicClient suite](dynamic_client/README.md) exercises runtime admission,
the existing FIFO and real Encoded/Retrying/RPC backends. Independent
[policy and lifetime probes](dynamic_client/POLICY.md) cover execution
guards, passive completion and metadata deallocation after invalidation.

The [descriptor discovery suite](files_discovery/README.md) runs the discovery
before admission without Qt, against a real `DeviceServer` with the heap
trapped, and holds its Cortex-M7 object to code and stack budgets.

The optional [Mixed Batch suite](batch/README.md) checks ordered Read/Write/Command/
Service operations, global preflight, independent item results, explicit repeated
execution, no-heap, relocated SDK consumers and offline Cortex-M7 roots. It uses
the existing DynamicClient FIFO and adds no transaction journal or deduplication.

The [typed Static ReadMany suite](read_many_static/README.md) checks generated and
handwritten Codec policies over that same core FIFO, exact scalar/item outcomes,
controlled lifecycle and malformed replies, noheap, isolated installed consumers
and offline Cortex-M7 roots without RuntimeSchema or UI dependencies.

The [typed Static Batch suite](batch_static/README.md) checks typed ordered
operations, explicit storage and callable lifetime, whole-reply publication,
noheap and installed consumers without RuntimeSchema or UI dependencies.

The [JS/TS ReadMany suite](client_read_many_web/README.md) checks inferred generated
tuples, owned results, canonical scalar validation, controlled clocks and the
actual C++ Encoded dispatcher, including a sanitized native peer.

The [JS/TS Mixed Batch suite](client_batch_web/README.md) checks all four item
operations through that FIFO, inferred DTO tuples, independent mutation outcomes,
canonical payload failures, deterministic lifecycle and the native Model trace.

The [dynamic JS/TS suite](client_dynamic_web/README.md) uses a full validated
Descriptor and compares all six operations with the generated static SDK over
the native Model. It checks opaque admission, passive invalidation, explicit
quiescence and controlled Encoded/RPC deadlines without a browser or GUI.

The [Inspector suite](inspector/README.md) checks read-only runtime browsing,
owned snapshots, exact scalar presentation, stale node/callback rejection and
real Encoded/RPC reads without Qt. Installed-module checks isolate its public
dependency closure from native Model, Resource and concrete backends.

The same maintained runner executes [FieldWrite Workbench checks](workbench/README.md)
with shared snapshot ownership, transactional scalar edits, real Encoded/RPC
Write/Refresh, deterministic mutation deadlines and independent result handling.

The [Qt/QML Inspector suite](https://github.com/shpegun60/telemetry-ux/blob/main/tests/inspector_qml/README.md) checks real Qt model
invariants, lazy snapshot browsing, exact scalar text, asynchronous read-only
controller behavior and actual QML edit/Apply handlers over the native Encoded peer.

The [native TCP suite](tcp_stream/README.md) checks bounded Resource/TEQ1 stream
framing, real dispatch, preflight, reentrancy, no-heap and Cortex-M7 compilation.
The [device files suite](device_files/README.md) checks `files::FileReader` and
`files::FileWriter` against the real Resource protocol handler without a network -
every way a read, a write or a save ends -
and the files of a live `ConnectionSession` over TCP with Field reads between the
pieces and a connection lost mid-read.
The [device types suite](device_types/README.md) holds a Qt program to the types of its device: another firmware is refused
before anything of its values is asked for, counted at the device; mistakes that must not compile; and a project as it lives,
with the build that makes the types and names the places which use what changed.
The [link transport suite](link_transport/README.md) checks the Qt-free TCP
framer, `LinkTransport` over an in-memory link, and a TCP session trace that must
equal the golden recorded before the transport was split into link and framer.
The [TCP Inspector suite](https://github.com/shpegun60/telemetry-ux/blob/main/tests/inspector_tcp/README.md) adds actual Qt sockets,
Resource Descriptor discovery, partial transmission, connection failures, stale
replies, recovery and a separate-process TCP/QML window smoke test.

The [endpoint handles suite](client_handles/README.md) runs the same paths through
the generated device and DynamicClient::endpoint(path), in C++ and JS, against one
native group-tree Model: equal values and refusals, one handle for the nested and
path forms, TS path checks at compile time, C++ build-time refusals naming the path.

The [runtime schema suite](runtime_schema/README.md) reads real Descriptor v3
files and wire payloads with caller-owned storage, compares generated codecs,
and checks malformed descriptors against the independent Python parser.

The [type-names suite](core/type_names/README.md) qualifies descriptor
v3.1: independent named and attribute goldens, one decoder table with one
verdict in C++, JS and Python, the `typeName<T>()` seam and its compile-time
refusals, the `TELEMETRY_TYPE_NAMES` switch (names off reproduces the frozen
goldens without names, still v3.1; mixed objects fail to link), the
configuration file, the
cross-compiler bytes of automatic names (host g++, clang++-18, MinGW, ARM GCC),
the not-yet-established cross-backend test and the ARM decoder size.

The [group-tree suite](core/group_tree/README.md) qualifies a Model
mounted from branch files: `tree.hex` from every compiler, the outline and
shared IDs, compile-time path access and named endpoint handles
(`endpoint<model, "adc/channel1/Gain">`), their refusals at the declaration
and at the use, the tree's live Values file read back by the host's reader,
and on ARM a handle's code against the free path function and access by a
`detail::makeId` ID (identical instructions) and an image with no path text.

Every check builds its device as a group tree, `Model{ts::group(...)}`, and
names endpoints by path (`idOf<model, "adc/Gain">()`, `read<model, path>()`)
or handle. Two kinds of check need the per-family catalog form instead, and
take it from the catalog engine, `telemetry::detail::CatalogModel`: the
producers of flat descriptors (the frozen goldens `mixed`, `edge`, `empty` and
`values.hex`, the type-names switch, the runtime schema's mutation corpus,
the scalability root-type gate) and the checks of that catalog engine itself
(its empty catalogs, runtime calls, scale probes and refusals, and repeated or
duplicate names a tree cannot hold). Every descriptor they write is v3.1;
every decoder refuses v3.0 (minor 0) with one wording, which the
[type-names suite](core/type_names/README.md) holds alike in C++, JS and
Python. Checks of the ID packing call `detail::makeId`.

Run the shared ID, slot and numeric checks from the repository root:

```sh
python3 tests/core/ids_and_slots/run.py --cxx g++ --build-dir build/checks-gcc
python3 tests/core/ids_and_slots/run.py --cxx clang++-18 --build-dir build/checks-clang
python3 tests/core/ids_and_slots/run.py --cxx g++ --null-checks --build-dir build/checks-null
python3 tests/core/ids_and_slots/run.py --cxx clang++-18 --sanitize --build-dir build/checks-sanitized
python3 tests/core/ids_and_slots/arm.py --build-dir build/arm
python3 tests/core/ids_and_slots/arm.py --null-checks --build-dir build/arm-null
```

`--source-root PATH` selects a library checkout for preparation runs while
the fixtures remain beside the runner. It defaults to the repository containing
the runner. The shared tests link no compiled telemetry adapter or serializer.

Every command keeps its arguments, exit status and diagnostic in a log. Each
build directory also contains `summary.json` with actual command, intended
refusal, execution, runtime-check and intentional-abort counts. Runtime counts
come from executed fixtures. Compiler-only checks do not claim runtime coverage.

The shared coverage preserves:

- Packed ID width and signedness before narrowing, local enum positions,
  rejected implicit ID wrappers and explicit template-type narrowing,
  using/ADL name controls, and intentional failures at runtime and before main.
- All five stable slot forms, ownership and destruction, exact capacity and
  alignment, replacement of an aliased owned target, reference forwarding,
  callable overload selection, exact signatures, and no heap fallback for
  owning slots even when the companion delegate permits one.
- Hand-derived numeric boundaries and constexpr/runtime parity, unchanged
  destination on refused conversion, signed zero, subnormal and NaN/Inf cases,
  and the independent extended-precision numeric oracle. The oracle explicitly
  reports a skip when the platform has fewer than 64 long-double mantissa bits.
- Standalone `.h` and `.hpp` headers, null-check compiler modes, ELF weak targets
  and strong overrides, `-Og` compilation, and unsupported floating-point modes.
- Cortex-M7 high-word rejection before ID use, native-width extraction without
  added work, and controls that reject a changed high-word register.

The ARM shared runner compiles objects and checks diagnostics and disassembly.
It also writes the [descriptor size report](#arm-descriptor-size-report).
Its `.su` files describe individual compiler frames. It does not execute the
firmware or establish full call-chain stack usage. The dedicated
[MCU qualification](core/mcu/README.md) and frozen typed-core runners
carry their separate runtime, codegen, frame, ABI and evidence gates.

[Structured suites](core/README.md) retain native mixed endpoints,
reflection facade checks, types, codec/workspace lifetime, registry, services,
model, descriptor and values goldens, resources, traversal, optional protocol,
client interoperability, multi-TU qualification, MCU qualification and the
frozen API/wire contract. [Resource checks](resources/README.md) preserve the
independent flat filesystem, lazy `FileView`, borrowed `BytesFile` and
`resource::protocol` checks without telemetry dependencies. The optional
[v3 provider checks](resources/providers/README.md) validate descriptor/value
providers and the application's resource facade separately.

[RPC mailbox checks](rpc/mailbox/README.md) execute fragmented requests,
duplicate/final handling, state polling and checked Model dispatch through the
existing Resource protocol. They also qualify the integration example,
allocation traps, temporary-borrow diagnostics and retained Cortex-M7 roots
with bounded individual frames under O2/Os/Og.
The separate [typed-client suite](rpc/client/README.md) checks
canonical begin/decode, exact packet retry, malformed replies, local type
identity, caller-buffered large objects and uncertain outcomes. The
[session suite](rpc/sessions/README.md) checks independent N=1/2/4
mailboxes, local generation/tickets, deferred release and bounded scheduling.
Both exercise actual Resource packets on host and compile retained ARM roots;
neither establishes additional device execution.
The separate [H7S UART integration](rpc/mailbox/h7s/README.md) checks actual
packets, ACK ordering and duplicate Service/Command requests on the selected
board. Its session controls simulate application disconnects; Ethernet and
physical cable-removal behavior require separate integration checks.

[User-guide checks](docs/README.md) compile the complete native, resource and
encoded examples linked from the [public guide](../doc/user/README.md).
Host mode executes the examples with assertions enabled; ARM mode compiles
and links them without running an image on a device.
The [push check](push/README.md) puts a device's `subscribe.bin` and its
pushes back to back with a host on one simulated clock: admission, Every and
Changed, the heartbeat, the lease, coalescing and the session's end.
The [walkthrough bytes check](field_by_hand/README.md) runs the group_tree
example's Model behind the real TCP server and encoded profile and holds every
hex block of [Reading a Field without the SDK](../doc/user/ReadingAFieldByHand.md),
and the value-encoding example of [WireV3](../doc/WireV3.md#value-encoding), to
the bytes the server sends.
The [value limits check](core/value_limits/README.md) holds the ranges, units,
defaults, steps, decimals and questions a producer writes to what the C++, JS and Python decoders
read, to the same refusals of damaged descriptors in all three, to
39 build refusals, and to the decoders of releases, which skip what they do not know.
The [Modbus layout check](modbus_layout/README.md) holds the Modbus maps
`telemetry::modbus::map` computes at compile time to the layout of the
[Modbus map design](../doc/ModbusMap.md), and to sixteen build refusals.
The [Modbus server check](modbus_server/README.md) holds
`telemetry::modbus::Server` to the design's answers request by request, reads
`/telemetry/modbus.bin` from a `DeviceServer` and parses it on its own, checks
every entry over a real TCP port with a master written on the standard library
and with pymodbus, builds it with `TELEMETRY_MODBUS=0`, and with an ARM compiler
holds the Cortex-M7 object to no heap.
The [variable Fields check](core/field_variables/README.md) holds
[Fields bound to variables](../doc/user/FieldsBoundToVariables.md) to the
native API, the encoded dispatch, the descriptor bytes, ten build-time
refusals and, with an ARM compiler, the Cortex-M7 code of a member read by
path.

[COBS integration checks](cobs/README.md) execute the real framing endpoint with
telemetry and resource operations, including busy ownership, split input and
gap recovery. The [cross-endian runner](core/codec/endian.py) executes
native little/big-endian targets and compares complete canonical wire files.
It also executes resource client request/reply byte goldens, malformed-input
controls and client/server round trips on both targets.
[Source conventions](../tools/source_style/README.md) are checked in CI too.
[API listing rules](api_listing/run.py) hold what `tools/api_listing/check.py` allows and refuses
against a base: [what may still change](../api/README.md#what-may-still-change) and what is frozen.
[Production ReadMany checks](read_many/README.md) exercise the optional C++ Encoded
mapping, real DynamicClient FIFO/lifecycle, relocated packages and allocation controls.

[Ergonomic API checks](core/ergonomics/README.md) execute native runtime selection,
borrowed reads, detailed read failures, stoppable traversal and bounded resource
client parsing. ARM profiles compare manual/helper dispatch at 128/256 targets,
large-response stack frames and unchanged generic protocol codegen.
Its separate flat-outcome runner qualifies one-level Command/Service results,
exact owning/borrowed selection, 1/4 KiB final storage and manual/detailed/flat
128/256-target ARM profiles without changing the existing detailed API gates.

[Scalability checks](core/scalability/README.md) separate typed-table compilation,
exact type diversity, erased indexes, resources, visitor objects and module
dependencies. Their bounded CI profiles gate correctness and build capacity;
larger exploratory runs retain compiler limits as findings. See the
[measured report](../doc/Scalability.md) for the populations and limitations.

Scalar, legacy Field metadata/limits/arguments, JSON adapter, binary v2 and old
ABI suites are retired after their source and measured evidence are archived.
The fourteen obsolete `telemetry_*check.pro` targets referenced removed legacy
sources and are retired too. Their original files remain in Git history and the
local cleanup archive; the active tests live under `tests/`.
Their historical counts and receipts are evidence for those source snapshots;
they do not describe the final C++20 test matrix. The final API has no source,
ABI or wire compatibility promise with v2.1. See the
[migration guide](../doc/StructuredTelemetryV3MigrationGuide.md).

## ARM descriptor size report

`core/ids_and_slots/arm.py` links [DescriptorSizeProbe.cpp](core/ids_and_slots/DescriptorSizeProbe.cpp)
alone (`descriptor_probe`, `--gc-sections`) for three models, two ways to
serve a descriptor and the `TELEMETRY_TYPE_NAMES` switch, and prints
`.text`, `.rodata` and `.data` with the packed descriptor's size. A
**packed** descriptor is `packDescriptor<descriptor>()`, consteval bytes in
`.rodata` that the probe copies out; a **streaming** one is made at run time
by `DescriptorView::read()` from the Model's tables. It fails if a named image
lacks one of its model's type names or a stripped image holds any, and the
probe asserts at compile time that names cost exactly their records (a u32
length and the bytes per name). `summary.json` keeps every number.

Measured on 20 November 2026 with arm-none-eabi-g++ 14.3.1 (STM32CubeIDE
2.0.0), Cortex-M7, in bytes:

| Model, form | `.text` O2 | `.text` Os | `.rodata` O2 names / off | `.rodata` Os names / off |
| --- | ---: | ---: | ---: | ---: |
| NUCLEO demo, packed | 56 / 52 | 40 / 40 | 963 / 873 (+90) | 963 / 873 (+90) |
| NUCLEO demo, streaming | 7704 / 7704 | 2136 / 2136 | 2376 / 2152 (+224) | 2360 / 2136 (+224) |
| Group-tree fixture as a tree, packed | 56 / 52 | 40 / 40 | 1130 / 1025 (+105) | 1130 / 1025 (+105) |
| Group-tree fixture as a tree, streaming | 7832 / 7832 | 2200 / 2200 | 2793 / 2553 (+240) | 2758 / 2518 (+240) |
| The same endpoints as flat catalogs, packed | 52 / 56 | 40 / 40 | 1192 / 1087 (+105) | 1192 / 1087 (+105) |
| The same endpoints as flat catalogs, streaming | 7832 / 7832 | 2200 / 2200 | 2601 / 2361 (+240) | 2566 / 2326 (+240) |

- **Names against none.** A packed descriptor grows by exactly its name
  records: the NUCLEO demo's four names (`nucleo_demo::Voltage`, `Status`,
  `Probe`, `Mode`) are 90 B, the fixture's six 105 B. The code does not
  change: packing is consteval (the 4 B `.text` steps at O2 are the copy
  loop's bound, in both directions). Streaming keeps the same code too and
  adds the name strings with their segment entries, 224 and 240 B. With names
  off no name string reaches either image.
- **Packed against streaming.** Streaming adds the emitter, 7.7 KB at O2 and
  2.1-2.2 KB at Os, plus the metadata it reads, and saves the descriptor bytes
  only when the Model's tables are in the image anyway; for these small
  models packed is the smaller form.
- **Tree against flat.** The same endpoints are 62 B smaller as a tree (1130
  against 1192 B, names on): one group record replaces a catalog record per
  family. Streaming the tree costs 192 B more `.rodata` than the flat form
  (one row per group in each family, empty where a group has none of it);
  the emitter code is the same.

The NUCLEO demo has been a tree of two Fields-only groups since 23 November
2026 (re-measured then): its packed descriptor keeps its size, and streaming
it reads 144 B more `.rodata`, the empty Command and Service rows of each
group. The real firmware agrees: the NUCLEO-H7S3L8 image built by
[Build.ps1](../examples/nucleo_h7s3l8/README.md#offline-build) (packed,
`-Os`, LTO) has 23,660 B of text and 72 B of data with names, against 23,576
and 72 B built the same way with `-DTELEMETRY_TYPE_NAMES=0`: 84 B of Flash for
the 90-byte descriptor difference, after alignment. As flat catalogs the image
had 22,984 and 22,892 B. These are offline linked sizes; no image is run.
