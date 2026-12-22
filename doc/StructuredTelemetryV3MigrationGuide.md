<a id="перенести-consumer-на-поточний-telemetry-v3"></a>

# Move a consumer to the current Telemetry v3

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.

[Index](README.md) · [Guide](user/README.md) · [Architecture](Architecture.md) ·
[API](../lib/telemetry/README.md) · [Wire v3.1](WireV3.md)

This is the current map for moving a consumer. The present repository has one C++20
`telemetry`, exact native values, owning/borrowed outputs and binary
descriptor v3.1, the only version: descriptor v3.0 is refused
([below](#v31-only-v30-descriptors-are-refused)).
Source, in-memory ABI and wire compatibility with the earlier Scalar/v2.1
API are not provided. Start a new connection with
[GettingStarted](user/GettingStarted.md).

<a id="навігація"></a>

## Navigation

- [Includes, namespace and build](#includes-namespace-and-build)
- [Declarations and callback signatures](#declarations-and-callback-signatures)
- [Native access and lifetimes](#native-access-and-lifetimes)
- [Encoded transport and resources](#encoded-transport-and-resources)
- [One way: the group tree, paths and handles](#one-way-the-group-tree-paths-and-handles)
- [v3.1 only: v3.0 descriptors are refused](#v31-only-v30-descriptors-are-refused)
- [Descriptor v3.1: type names and the group tree](#descriptor-v31-type-names-and-the-group-tree)
- [Checking the migration](#checking-the-migration)
- [Where the earlier results come from](#where-the-earlier-results-come-from)

<a id="includes-namespace-і-build"></a>

## Includes, namespace and build

| Earlier name/path | Current integration |
| --- | --- |
| `lib/telemetry_structured/Structured.hpp` | `<telemetry/Telemetry.hpp>` with `lib` in the include paths |
| `telemetry::structured` | `telemetry`; `namespace ts = telemetry` may be an application alias |
| `structured.pri` | CMake component `core` (qmake support ended) |
| `lib/resource/structured/` | `<integration/telemetry/v3/...>` |
| `resource::structured` | `resource::telemetry::v3` |
| `resource_structured`, `resource_telemetry_v3` | The CMake component `resource_adapter` |
| `telemetry_no_json`, the old JSON/v2 backend | The configuration is removed; a consumer uses the native API or the v3 codec |
| `web/telemetryStructured.js` | `web/telemetry.js` |

C++20 and the include paths for `lib`, `lib/boost_pfr/include` and
`lib/magic_enum` are needed. The compiled telemetry sources are
`lib/telemetry/abi/StructuredAbi.cpp` and `lib/telemetry/model/Adapter.cpp`.
The resource packet layer adds `lib/resource/protocol/Protocol.cpp`; the v3 Values
provider is `lib/integration/telemetry/v3/detail/Values.cpp`.

The `resource_adapter` component selects the provider sources and their Telemetry/Resource
dependencies; the generic resource component does not link telemetry back. The optional
Bind/Exchange in `examples/structured_protocol` is added explicitly.
The complete portable/CMake steps and a ready project are in
[GettingStarted](user/GettingStarted.md#step-2-add-the-sources-and-include-paths)
and the [device example](../examples/device_integration/README.md).

Do not mix old and new object files, namespace definitions or headers
in one executable. Rebuild all TUs with the same configuration macros.
The current structured ABI revision is 6; the default local-object budget is 32 B.
The exact layout tag on the compiled boundary detects an ABI mismatch at linking.
Wire version 3.0 has an identity independent of this.

<a id="оновлення-result-accessor-headers"></a>

### Updating the result accessor headers

After the lifetime update `5d2bb93` do a full clean/rebuild of the consumer,
including dependent libraries and precompiled headers. The lvalue ref-qualifiers of
`valueOrNull()` in the three owning wrappers and of `FieldReadResult::operator->()`
change the pointer-to-member-function types and, for out-of-line methods,
the C++ mangled symbols. The layout or unchanged firmware `.bin` files do not guarantee
compatibility with old precompiled objects.
Store the result in a named lvalue before pointer access; `value() &&` for
moving out and the borrowed lifetime contract remain in force.
The concrete accessor types and the limits of compatibility are described in the
[release note](ReleaseNotes.md#a-full-clean-rebuild-of-the-consumer).

<a id="declarations-і-callback-signatures"></a>

## Declarations and callback signatures

| Earlier behaviour | Current solution |
| --- | --- |
| A getter/setter through a universal Scalar container | A getter with exact `T` or `const T&`; a setter with exact `T`/`const T&` → `WriteResult` |
| Implicit numeric conversions | Exact typed access or explicit checked `readAs`/`writeAs` |
| Several positional Command arguments | One supported aggregate Request or no Request |
| A Service with an application output | Zero/one aggregate Request; an aggregate Response or void; an owning/borrowed result |
| Unit/default/limits/flags in the declaration | The declaration is only name + binding; checks and UI semantics are in the application |
| Enum metadata/default | A scoped enum with a supported underlying integer; if needed an explicit `EnumReflection` dictionary |
| A late-bound callable/owner | The current FunctionSlot/ContextFunctionSlot/DelegateRefSlot/DelegateSlot/OwnerSlot |

Callbacks are `noexcept`. A Command returns `CommandResult`; `Accepted` means
an accepted action, not a guaranteed completion. A Service returns
`ServiceResult<Response>` or `BorrowedServiceResult<Response>`; the status and the
payload are checked together. A `const T&` getter gives `BorrowedValue<T>`.

Move the units, display labels, defaults, permitted enum codes and business limits
into the callback/UI/application storage if the consumer needs them.
A flag on the old declaration was not by itself an implementation of persistence.
Preserve explicitly the real application behaviour and the refusal-before-mutation.

`TypeKind::Scalar` and `ScalarCode` remain current leaf type categories of the
codec. This is not the former Scalar value container. The full supported types and
binding forms are in [Native API](user/NativeApi.md).

<a id="native-access-та-lifetimes"></a>

## Native access and lifetimes

Keep the local table ordering and the packed global IDs if the consumer
needs them. A local Position selects an entry; a PackedId holds a 16-bit group and a
16-bit entry. For external values check the width before a cast: the runtime-ID
methods `model.fields()`, `commands()` and `services()` do this themselves and
check the actual catalog bounds.

The compile-time `read/write/call`, the typed `forEach`, the runtime `visit` and the erased
encoded API are different routes to the same endpoints.
`forEach`, range-for and `get` do not execute callbacks themselves.
Numeric `As` conversions are checked; struct/array access needs the exact C++ T.

Owners, names, callable lvalues, slots, tables and views have stable
addresses and sufficient lifetime. After rebinding a slot, external
synchronization remains the application's responsibility.
Borrowed results do not extend the referent's lifetime and do not form a snapshot.
`readAs<T>` explicitly returns an owning copy. A lock for borrowed/encoded access
covers the whole period of using the const object, not only the getter.

[Application integration](user/ApplicationIntegration.md) and the
[borrowed contract](BorrowedNativeValues.md) show the practical lifetime,
snapshot and synchronization solutions.

<a id="encoded-transport-і-resources"></a>

## Encoded transport and resources

A remote consumer first receives a complete packet. The encoded Model
adapter takes an endpoint ID, payload bytes, a response span and a caller-owned
Workspace. The core does not own connections, Ready, requestId, retries or the
descriptor agreement state.

The Descriptor/Values paths are chosen by the application; the ready example uses
`/telemetry/descriptor.bin` and `/telemetry/values.bin`. Instead of the old
schema/commands files the consumer reads one descriptor and the v3 Values.
The file indexes are positions in the current filesystem; find a path through
LIST if the layout is not fixed by your application contract.

Check the receive/reply sizes, `model.maxScratch()` and, for Values,
`requiredWorkspace()`/`maxTokenSize()`. The local-object budget is not a packet
capacity. One Values token is indivisible; the READ payload must hold the
largest Field. The resource cursor is provider-owned state; continue an
operation from the returned `next`, not from an offset you guessed yourself.

The Descriptor/Values fingerprint and the canonical bytes do not change after
adding borrowed outputs. The in-memory ABI changes separately.
Keep two checks: dispatch and the endpoint status; hand over exactly the
committed payload bytes. The details are in the [wire reference](WireV3.md),
the [transport walkthrough](user/TransportWalkthrough.md) and the
[optional protocol example](../examples/structured_protocol/README.md).

## One way: the group tree, paths and handles

One way to write a device: the group tree, paths and handles, on the device,
the generated Static clients and the Dynamic clients. The flat Model, the
public `makeId` and the per-family generated symbols are removed. No device
used the SDK in its released form yet, so nothing is kept for compatibility.
The same holds for descriptor v3.0, which hosts now refuse
([below](#v31-only-v30-descriptors-are-refused)).

### What was removed and what replaces it

| Removed | Use instead |
| --- | --- |
| `Model{fields, commands, services}` over `FieldCatalogTable`, `CommandCatalogTable`, `ServiceCatalogTable` | `Model{branches...}`, each branch a `ts::group(name, items...)` |
| `ts::group(name, table)` over a local table, `emptyFields`, `emptyCommands` | `ts::group(name, items...)` holding the definitions, subgroups and nothing for an absent family |
| `ts::makeId<group, entry>()`, `ts::makeId(group, entry)`, `ts::tryMakeId` | `ts::idOf<model, "path">()`, `model.idOf<"path">()`, `handle.id`; `groupOf`/`indexOf` still split a PackedId |
| Typed access by a compile-time ID: `fields.read<id>()`, `write<id>(v)`, `get<id>()`, `readAs<T, id>()`, `commands.call<id>()`, `services.call<id>()` | A handle, `ts::endpoint<model, "path">`, with `.read()`, `.write(v)`, `.call(args...)` and its `Definition`; or `ts::read/write/call<model, "path">()` |
| `model.flat()`, a catalog's `index()` without a Model | `model.view()`, `model.fieldIndex()`, `commandIndex()`, `serviceIndex()` |
| Generated `api::motor::fields::RPM`, `motor::commands::Reset`, TS `motor.fields.RPM` | `api::motor::RPM`, `api::motor::Reset`, TS `motor.RPM`; `device.read<"motor/RPM">(callback)`, `await device.read('motor/RPM')` |

Runtime IDs stay: an ID from a packet goes through `model.fields()`,
`model.commands()` and `model.services()` (`readAs<T>(id)`, `writeAs(id, v)`,
`visit(id, visitor)`, `call(id[, request])`, `callRaw<R>(id[, request])`) or the
encoded functions over `model.view()`. Local tables (`FieldTable`,
`CommandTable`, `ServiceTable`) stay for native access without a Model. The
catalog engine under the tree is internal (`telemetry::detail`); only its own
checks name it.

### Before and after

Before, the flat form:

```cpp
inline constexpr ts::FieldTable motorFields{
    ts::field<&Motor::rpm>("RPM", motor),
    ts::field<&Motor::config, &Motor::setConfig>("Config", motor)};
inline constexpr ts::CommandTable motorCommands{ts::command<&Motor::reset>("Reset", motor)};
inline constexpr ts::FieldCatalogTable fields{ts::group("motor", motorFields)};
inline constexpr ts::CommandCatalogTable commands{ts::group("motor", motorCommands)};
inline constexpr ts::ServiceCatalogTable<> services{};
inline constexpr ts::Model model{fields, commands, services};

const auto rpm = fields.read<ts::makeId<0, 0>()>();
const auto reset = commands.call<ts::makeId<0, 0>()>();
const auto converted = fields.readAs<double>(runtimeId);
```

After, the group tree:

```cpp
inline constexpr auto motorBranch = ts::group("motor",
    ts::field<&Motor::rpm>("RPM", motor),
    ts::field<&Motor::config, &Motor::setConfig>("Config", motor),
    ts::command<&Motor::reset>("Reset", motor));
inline constexpr ts::Model model{motorBranch};
inline constexpr auto rpmHandle = ts::endpoint<model, "motor/RPM">;

const auto rpm = rpmHandle.read();                     // or ts::read<model, "motor/RPM">()
const auto reset = ts::call<model, "motor/Reset">();
const auto converted = model.fields().readAs<double>(runtimeId);
static_assert(rpmHandle.id == ts::idOf<model, "motor/RPM">());
```

Generated clients, before and after:

```cpp
client.read(api::motor::fields::RPM, callback);   // before
client.read(api::motor::RPM, callback);           // after: the group's constant
device.read<"motor/RPM">(callback);               // after: the path form
```

### What changes on the wire

- **IDs.** A group's position is its pre-order position in the tree, shared by
  the three families, so moving a flat model to a tree can renumber the IDs
  of the second and later groups. Paths do not change; a hand-written client
  that stores an ID stores it with the descriptor's fingerprint
  ([WireV3: PackedId](WireV3.md#packedid)).
- **Descriptor.** Every descriptor is v3.1, with `TELEMETRY_TYPE_NAMES 0` too.
  Hosts built with this SDK read v3.1 only; a host older than descriptor v3.1
  needs rebuilding.
- **A flat descriptor in the generator.** A flat descriptor generates the same
  group form: its catalogs of one name are one root group of the three
  families, and a Field and a Command sharing a name there get a kind suffix
  (`control::Reset_Field`, `control::Reset_Command`) and no path form.

## v3.1 only: v3.0 descriptors are refused

The owner, 26 November 2026: "All the old descriptors too - we migrate
nothing, there is not one project on this library yet." Descriptor v3.1 is
the only descriptor version. Every decoder refuses a v3.0 descriptor (header
minor 0) with one error, worded alike in the three languages:

```text
Descriptor v3.0 is not supported: this SDK reads descriptor v3.1 only
```

| Decoder | The refusal |
| --- | --- |
| C++ `telemetry::runtime::RuntimeSchema::parse` | `ParseError::Version`; its text is `telemetry::runtime::versionRefusal` |
| JS `web/telemetry.js` `parseDescriptor` | `TelemetryFormatError` with the message `versionRefusal` |
| Python `tools/telemetry_codegen/parser.py` (and the generator) | `InvalidDescriptor` with the message `VERSION_REFUSAL` |

Nothing converts a v3.0 descriptor, and the generator takes no v3.0 input.

| Situation | What to do |
| --- | --- |
| A device built with this SDK | Nothing: its `Model` is a group tree, and its descriptor is v3.1 |
| `#define TELEMETRY_TYPE_NAMES 0` | Nothing: it still leaves every type name out, and the descriptor is v3.1 without names |
| A host (Dynamic client, UX, Inspector) | Rebuild it with this SDK; it then refuses a v3.0 device with the message above |
| A v3.0 descriptor saved in a file, a project or a test fixture | Read the descriptor again from a device built with this SDK; a static SDK generated from v3.0 is regenerated from it |
| A check that used the testing-only `telemetry/testing/V30Model.hpp` | The header is removed; the catalog engine's own checks name `telemetry::detail::CatalogModel`, whose flat descriptor is v3.1 too |

The frozen goldens `mixed.hex`, `edge.hex`, `empty.hex` and `values.hex` keep
their models and are v3.1 now (minor 1, new fingerprints); the generator's
pinned v3.0 outputs (`tests/codegen/v30_output_hashes.json`) are removed.
Historical hardware receipts keep their recorded v3.0 bytes as archived
evidence and are not re-run.


<a id="descriptor-v31-імена-типів-і-дерево-груп"></a>

## Descriptor v3.1: type names and the group tree

Descriptor v3.1 appeared additively (2026-11-20); now a device is described only by
the group tree ([above](#one-way-the-group-tree-paths-and-handles)), so its
descriptor is always v3.1. Type names are on by default: a device with an
enum or a struct sends them and has the corresponding fingerprint.

| Situation | What to do |
| --- | --- |
| A host built with this SDK (Dynamic client, UX, Inspector) | Nothing: hosts read v3.1 and refuse v3.0 |
| A host older than this SDK | It refuses descriptor v3.1: rebuild the host; switching the names off does not help, the descriptor stays v3.1 |
| A static SDK generated from an old descriptor | Regenerate it; replace the per-family symbols (`fields::`) with the group's symbols ([above](#one-way-the-group-tree-paths-and-handles)) |
| A device without type names | `#define TELEMETRY_TYPE_NAMES 0` in the device's `telemetry_config.hpp` on the include path, or `-DTELEMETRY_TYPE_NAMES=0` for every translation unit; the tree stays v3.1 |
| Two types with the same name (`DuplicateName`) | `TypeReflection<T>` with `typeName("...")` for one of them, or `noTypeName()` |
| Recorded sessions bound to the fingerprint | The new fingerprint opens a new session; the old recordings open as before |

The value of `TELEMETRY_TYPE_NAMES` is part of the structured ABI tag, like
`TELEMETRY_STRUCTURED_LOCAL_BYTES`: rebuild all translation units and
SDK object files with the same switches, otherwise the compiled SDK sources will not
link. A translation unit that has no
`telemetry_config.hpp` on its include path silently takes the default value.

The group tree is the only form. `Model{branches...}` gives paths (`adc/channel1/Gain`)
and named handles (`telemetry::endpoint<model, "adc/channel1/Gain">`) instead of
positional IDs. A migrated model may get different IDs, because in a tree the position
of a group is counted in pre-order, shared by all three families; the paths do not
change because of this. [Model: group tree](user/Model.md#group-tree-a-model-from-branch-files),
[release note](ReleaseNotes.md#compatibility-old-hosts-and-a-new-device).

<a id="перевірка-перенесення"></a>

## Checking the migration

1. Build and run [QuickStart](../examples/user_guide/QuickStart.cpp)
   with the compiler you need; rebuild the whole consumer with the current headers/sources.
2. Check your getter/setter/Command/Service: exact types, status,
   refusal-before-mutation and the required side effects.
3. Check the IDs, lifetime, borrowed data stability, synchronized reads,
   the complete frame receive/reply and the capacities.
4. For a custom UI check that the units/defaults/labels/persistence are kept;
   the descriptor passes the shape of the data, these semantics belong to the consumer.
5. Run the corresponding [maintained checks](../tests/README.md) and your own
   application integration check. Host or ARM compile evidence does not
   mean a runtime check of your MCU firmware.

<a id="походження-попередніх-результатів"></a>

## Where the earlier results come from

The [Stage 15 freeze checkpoint](qualification/StructuredTelemetryV3FreezeQualification.md)
and the [Stage 20 qualification](qualification/StructuredTelemetryV3FinalQualification.md)
(both historical records, kept in Ukrainian)
describe their own recorded source identities, measured evidence and CI.
Their results are not an automatic confirmation of a new consumer or commit.

The earlier large stage-by-stage migration document was kept byte for
byte in an external archive before it was replaced by this map of the current API.
The inventory and the check of the archive are described in
[Repository maintenance](RepositoryMaintenance.md). The receipts are not
relabelled for a new source SHA.
