# Independent modules

Telemetry has five functional modules. They remain in one repository and can
be selected, built and installed independently.

CMake components are smaller selectable build units within those five modules;
they do not introduce additional runtime layers. The
[Integration entry point](../lib/integration/README.md) maps adapters to public
headers, dependencies and CMake selections.

| Module | Sources | Responsibility |
| --- | --- | --- |
| Telemetry | `lib/telemetry` | Definitions, iteration, Native, Encoded, Codec, descriptor construction and runtime wire inspection |
| Resource | `lib/resource` | Files, providers and the generic file protocol |
| Client | `lib/client` | Async requests, queue, callbacks, deadlines, cancellation, shutdown and native RPC packet engine |
| Integration | `lib/integration` | Optional Resource providers, server dispatchers and client backends |
| Generator | `tools/telemetry_codegen` | Host tool converting a Descriptor into an SDK |

`lib/common` supplies the existing fixed-storage callable utilities through
`tiny_delegate`. `lib/wire` supplies the shared TEQ1 and RPC byte contracts.
Neither utility requires a Model, a filesystem, a client or an operating system.
Vendored dependencies keep their existing pinned contents and licenses.

Telemetry and Resource do not include or link to each other or to Client.
Client core uses the standard library and common callable utilities. Generated
ClientBindings supplies standalone DTO codecs; a local Model is unnecessary.
Native RPC is an optional Client component with native Codec and Resource
packet dependencies. The native C++ backends belong to Integration.

The portable JS/TS runtime in `lib/client/web` remains a single distribution
containing DeviceClient and its Encoded/RPC adapters. The generator copies it
only when `--client-runtime` is selected. The C++ source and target boundaries
described here do not imply separate JS packages; generated standalone web
codecs do not require that runtime.

The separate [browser Descriptor helpers](../web/README.md) under `web` provide
runtime schema parsing and payload codecs for the structured browser example.
They do not own a request FIFO; asynchronous JS/TS operations use `lib/client/web`.

| API | Canonical include | Namespace |
| --- | --- | --- |
| Local Model | `telemetry/Telemetry.hpp` | `telemetry` |
| Protocol-free dispatcher | `telemetry/encoded/Dispatcher.hpp` | `telemetry` |
| Descriptor builder/reader | `telemetry/descriptor/Descriptor.hpp` | `telemetry::descriptor` |
| Runtime schema and wire views | `telemetry/runtime/DynamicValueView.hpp` | `telemetry::runtime` |
| Transactional wire edits | `telemetry/runtime/DynamicValueWriter.hpp` | `telemetry::runtime` |
| Optional Workbench Watchlist reads | `integration/read_many/Workbench.hpp` | `telemetry::integration::read_many` |
| Generic files | `resource/Resource.hpp` | `resource` |
| Portable client | `client/DeviceClient.hpp` | `telemetry::client` |
| Native RPC engine | `client/rpc/RpcClient.hpp` | `telemetry::client::rpc` |
| Shared TEQ1/RPC contracts | `wire/EncodedWire.hpp`, `wire/RpcWire.hpp` | `telemetry::protocol::encoded`, `telemetry::protocol::rpc` |
| Device identity file (`/telemetry/identity.bin`) | `wire/IdentityWire.hpp` | `telemetry::protocol::identity` |
| Values file layout (`/telemetry/values.bin`) | `integration/telemetry/v3/ValuesFormat.hpp` | `resource::telemetry::v3` |
| Values file read on a host, against its descriptor | `integration/telemetry/v3/ValuesReader.hpp` | `resource::telemetry::v3` |
| Resource providers | `integration/telemetry/v3/DescriptorFile.hpp`, `ValuesFile.hpp`, `IdentityFile.hpp`, `RpcMailbox.hpp`, `RpcSessionPool.hpp` | `resource::telemetry::v3` |
| TEQ1 server | `integration/encoded/Dispatcher.hpp` | `telemetry::integration::encoded` |
| Encoded backend | `integration/encoded/Backend.hpp` | `telemetry::integration::encoded` |
| Retrying Encoded backend | `integration/encoded/RetryingBackend.hpp` | `telemetry::integration::encoded` |
| RPC backend | `integration/rpc/Backend.hpp` | `telemetry::integration::rpc` |
| Runtime client | `integration/dynamic/DynamicClient.hpp` | `telemetry::integration::dynamic` |
| Optional ReadMany | `integration/read_many/Client.hpp` | `telemetry::integration::read_many` |
| Optional Mixed Batch client | `integration/batch/Client.hpp` | `telemetry::integration::batch` |
| Optional Mixed Batch Workbench bridge | `integration/batch/Workbench.hpp` | `telemetry::integration::batch` |
| Optional Mixed Batch server | `integration/encoded/BatchDispatcher.hpp` | `telemetry::integration::encoded` |
| Read-only Inspector Model | `integration/inspector/InspectorModel.hpp` | `telemetry::integration::inspector` |
| FieldWrite, Command and Service Workbench | `integration/workbench/WorkbenchModel.hpp` | `telemetry::integration::workbench` |
| Native TCP framing/server | `integration/tcp/Server.hpp` | `telemetry::integration::tcp` |
| Optional combined TCP capabilities | `integration/tcp/EncodedProfile.hpp` | `telemetry::integration::tcp` |
| Descriptor discovery, no Qt or heap | `integration/files/Discovery.hpp` | `telemetry::integration::files` |
| Optional Qt transport/bootstrap | `integration/qt/DeviceTransport.hpp`, `DescriptorBootstrap.hpp` | `telemetry::integration::qt` |
| Optional Qt UART transport, the list of the serial ports | `integration/qt/SerialTransport.hpp`, `SerialPorts.hpp` | `telemetry::integration::qt` |

The Resource provider namespace denotes an extension implemented by Integration;
generic Resource contains no Telemetry headers or providers. The descriptor
builder is independent of Resource read results. DescriptorFile performs the
actual result mapping at the file boundary. Values retains its existing wire
format and sampling behavior. Its layout is in the header-only `wire` component, which
`resource_adapter` writes on the device and `values_reader` reads on a host:
`readValues` checks a whole values.bin against a parsed RuntimeSchema - magic,
version, size, the descriptor's fingerprint, every status and blank - before
it hands out one span per Field for DynamicValueView. `qt_connection` brings it.
Device-pushed values split the same way: `resource_adapter` serves
`subscribe.bin` and makes the pushes (`BasicListEndpoint`), `files_client`
holds a host's list (`BasicListSubscriber`), and both share `ListWire.hpp`
from `wire` ([Device-pushed values](DevicePushedValues.md)). `SubscriptionEndpoint`, `Subscriber`
and `SubscribeWire.hpp` are the same of the form before SDK 1.8.0.

Old Client and Resource/Telemetry include trees and compatibility facades are
removed. Applications must update their includes and client/transport namespaces
and rebuild their C++ modules. Descriptor v3.1, Values v3.0, RPC v1.0, TEQ1 and
Resource bytes remain unchanged. Native endpoint definitions and DeviceClient behavior remain
unchanged.

## CMake

```sh
cmake -S . -B /tmp/telemetry-core -DTELEMETRY_COMPONENTS=core \
  -DCMAKE_INSTALL_PREFIX=/tmp/telemetry-install
cmake --build /tmp/telemetry-core
cmake --install /tmp/telemetry-core
```

Downstream projects use the installed package:

```cmake
find_package(Telemetry REQUIRED COMPONENTS core)
target_link_libraries(application PRIVATE Telemetry::core)
```

### Components

A CMake component is a selectable build unit inside the five modules. There are 38 (49
before the regrouping of 2026-12-20), in one table: this one. Other documents name a
component and link here.
The seven groups follow the conceptual layers: the model and its codec (`core`), the
generic files (`resource`), the byte contracts (`wire`), the portable clients
(`client`, `dynamic_client`), the Workbench (`workbench`) and the integration
adapters. Everything except the rows marked Compiled is header-only, so a microcontroller
program that selects it adds no object code until it includes a header; those rows
carry the sources a project without CMake adds ([manual integration](ManualIntegration.md)).
No component needs more than its row says, and a component never needs Qt unless its name
starts with `qt_`.

| Component | Public headers | Direct dependencies | What it is |
| --- | --- | --- | --- |
| `delegate`, `common`, `reflection` | `delegate/tiny_delegate.hpp`, `common/*`, `boost/pfr.hpp`, `magic_enum.hpp` | - | Shared utilities, selected automatically |
| `core` (compiled) | `telemetry/*` except `runtime/` and `encoded/Batch.hpp` | `common`, `reflection` | The Model, reflection, Encoded dispatcher with ReadMany, descriptor builder, Native |
| `codec` | `telemetry/codec/*`, `reflection/*`, `result/*`, `type/Traits.hpp`, `type/WireTypes.hpp` | `common`, `reflection` | Standalone DTO codecs, no Model |
| `runtime` | `telemetry/runtime/*` | - | Descriptor v3 and canonical payload inspection and transactional edits |
| `resource` | `resource/*`, `resource/protocol/Wire.hpp`, `Packets.hpp` | - | Files, providers and the Resource packet bytes (the old `resource_wire`) |
| `resource_protocol` (compiled) | `resource/protocol/Protocol.hpp` | `resource` | The generic file protocol processor |
| `wire` | `wire/EncodedWire.hpp`, `ReadManyWire.hpp`, `BatchWire.hpp`, `SubscribeWire.hpp`, `ListWire.hpp`, `RpcWire.hpp`, `IdentityWire.hpp`, `ModbusMapWire.hpp`, `integration/telemetry/v3/ValuesFormat.hpp` | - | The byte contracts: TEQ1 with ReadMany, Batch and Subscribe, RPC, the identity file, the Modbus map, the values file layout |
| `client` | `client/*`, `integration/read_many/StaticClient.hpp`, `integration/batch/StaticClient.hpp` | `common`, `wire` | The portable client and its one FIFO, with typed ReadMany and Mixed Batch over generated or handwritten Codec policies ([Typed ReadMany](client/StaticReadMany.md), [Typed Mixed Batch](client/StaticBatch.md)) |
| `dynamic_client` | `integration/dynamic/*`, `integration/read_many/Client.hpp`, `Watch.hpp`, `integration/batch/Client.hpp` | `runtime`, `client` | The runtime client over `runtime`, with ReadMany, the Watch by paths and Mixed Batch ([DynamicClient](client/DynamicClientUsage.md), [ReadMany](client/ReadManyEncoded.md), [Mixed Batch](client/MixedBatchEncoded.md)) |
| `inspector` | `integration/inspector/*` | `dynamic_client` | A bounded owned snapshot and lazy value navigation; read-only ([Inspector](client/InspectorModel.md)) |
| `workbench` | `integration/workbench/*`, `integration/read_many/Workbench.hpp`, `integration/batch/Workbench.hpp` | `inspector` | Field edits, Write/Refresh, Command and Service, and the ReadMany and Mixed Batch bridges over the one FIFO ([Workbench](client/Workbench.md), [Scalar Watchlist](https://github.com/shpegun60/telemetry-ux/blob/main/doc/ReadManyWatchlist.md)) |
| `files_client` | `integration/files/Client.hpp`, `Discovery.hpp`, `integration/encoded/Subscriber.hpp`, `ListSubscriber.hpp` | `client`, `resource`, `wire` | The device's files over the client's queue, `DescriptorDiscovery` without Qt or heap, and a host's half of pushed values: `BasicListSubscriber`, and `Subscriber` for a device built before SDK 1.8.0 |
| `files_workbench` | `integration/files/Workbench.hpp` | `files_client`, `workbench` | The same over the Workbench's FIFO; separate so `workbench` needs no `resource` |
| `resource_adapter` (compiled) | `integration/telemetry/v3/DescriptorFile.hpp`, `ValuesFile.hpp`, `IdentityFile.hpp`, `integration/encoded/Subscription.hpp`, `ListEndpoint.hpp` | `core`, `resource`, `wire` | The Descriptor, Values and identity files and the pushed-values endpoints |
| `values_reader` | `integration/telemetry/v3/ValuesReader.hpp` | `runtime`, `wire` | A host reads values.bin against a parsed schema |
| `encoded_server` (compiled) | `integration/encoded/Dispatcher.hpp` | `core`, `wire` | A TEQ1 envelope checked and handed to the core dispatcher |
| `batch_server` (compiled) | `telemetry/encoded/Batch.hpp`, `integration/encoded/BatchDispatcher.hpp` | `core`, `wire`, `encoded_server` | Mixed Batch executor and its admission mapping |
| `rpc_server` (compiled) | `integration/telemetry/v3/RpcMailbox.hpp` | `core`, `resource`, `wire` | One deferred RPC mailbox provider |
| `rpc_sessions` | `integration/telemetry/v3/RpcSessionPool.hpp` | `rpc_server`, `resource_protocol` | Independently owned mailboxes and Resource packet routing |
| `tcp_wire` | `integration/tcp/Framing.hpp` | `resource`, `wire` | TCP framing, without the server |
| `tcp_server` | `integration/tcp/Server.hpp`, `ReadManyProfile.hpp` | `encoded_server`, `resource_protocol`, `tcp_wire` | Resource and TEQ1 streams framed in caller-owned storage |
| `tcp_encoded_profile` | `integration/tcp/EncodedProfile.hpp` | `tcp_server`, `batch_server` | TRM1 and TBM1 discovery with one write-once Resource session |
| `device_server` | `integration/tcp/DeviceServer.hpp` | `tcp_encoded_profile`, `resource_adapter` | A Model served over TCP in one object |
| `modbus_server` | `integration/modbus/*` | `core`, `resource` | A Modbus server over the Model's map and its `modbus.bin` ([Modbus map](ModbusMap.md)) |
| `encoded_backend` | `integration/encoded/Backend.hpp`, `RetryingBackend.hpp` | `client`, `wire` | The client's TEQ1 packets, with optional retries |
| `rpc_client` (compiled) | `client/rpc/*` | `codec`, `resource`, `wire` | The native RPC engine |
| `rpc_backend` | `integration/rpc/Backend.hpp` | `client`, `rpc_client` | The RPC engine as a DeviceClient backend |
| `link`, `tcp_link` | `integration/link/Framer.hpp`, `integration/tcp/ProfileFramer.hpp` | `resource`; `link`, `tcp_wire` | The Qt-free framer contract and the TCP profile's framer |
| `qt_transport` | `integration/qt/DeviceTransport.hpp`, `DescriptorBootstrap.hpp`, `Link.hpp`, `LinkTransport.hpp`, `SessionTransport.hpp` | `client`, `resource`, `wire`, `link`, `files_client`, Qt Core | The host transport boundary, over any link and framer |
| `qt_tcp_transport` | `integration/qt/TcpTransport.hpp`, `TcpLink.hpp` | `qt_transport`, `tcp_link`, Qt Network | The Qt TCP carrier |
| `qt_serial_transport` | `integration/qt/SerialTransport.hpp`, `SerialPorts.hpp` | `qt_transport`, Qt SerialPort | The UART adapter, COBS built privately; the serial ports of the computer |
| `qt_connection` | `integration/qt/ConnectionStorage.hpp`, `ConnectionSession.hpp`, `Values.hpp`, `Answer.hpp`, `DeviceTypes.hpp`, `DescriptionChanges.hpp` | `qt_tcp_transport`, `workbench`, `files_workbench`, `encoded_backend`, `values_reader`, Qt | One owned host session ([ConnectionSession](client/QtConnectionSession.md)); [`telemetry_device_types()`](user/DeviceTypes.md) for CMake, with the code generator and pyserial under `share/telemetry/tools` |
| `qt_device_server` | `integration/qt/DeviceListener.hpp` | `device_server`, Qt Network | A TCP port for a `DeviceServer` on a computer |
| `device`, `host` | `telemetry/Device.hpp`, `telemetry/Host.hpp` | see below | The two sets |

Compiled components and the Qt rows are marked in the generated manual-integration list;
a Qt component is not for a microcontroller.

#### Names that changed

Folding made the components fewer; the old names stay as aliases in both
`TELEMETRY_COMPONENTS` and `find_package(Telemetry COMPONENTS ...)`, and
`Telemetry::<old>` is the same target as `Telemetry::<new>`. Nothing the old name
brought is lost, and a component that is selected alone adds no object code:
the folded parts are headers.

| Old name | Now | What a selection adds beyond the old one |
| --- | --- | --- |
| `read_many_static_client`, `batch_static_client` | `client` | the other typed header and `wire`, header-only |
| `read_many_client`, `batch_client` | `dynamic_client` | the other header, `wire` through `client`, header-only |
| `read_many_workbench`, `batch_workbench` | `workbench` | the other bridge and, through `client`, `wire`, header-only |
| `resource_wire` | `resource` | none: `resource_wire` already needed `resource` |
| `encoded_wire`, `rpc_wire`, `identity_wire`, `modbus_wire`, `values_wire` | `wire` | the other contracts, header-only |

`files_workbench`, `files_client`, `tcp_wire`, `link`, `tcp_link`, `values_reader` and the
servers keep their names: each needs something its neighbour does not (`resource`, a Qt
class, compiled code), so folding it would give a consumer a heavier dependency.

Available components are in the table above. Shared header components `common`, `delegate`,
`reflection` and `wire` are selected automatically as needed. Multiple components use a semicolon list.
The native RPC engine is `rpc_client`; its DeviceClient adapter is `rpc_backend`.
The default root build includes the Inspector, Workbench and TCP components. Set
`TELEMETRY_COMPONENTS` explicitly to build and install a smaller selection.
The two Qt components are excluded from that default. `qt_transport` requires
Qt Core; `qt_serial_transport` adds Qt SerialPort and builds the existing COBS
implementation privately. Installed serial consumers need Qt and the SDK prefix,
without a COBS checkout. Select Qt components explicitly in downstream
`find_package(Telemetry ... COMPONENTS ...)`; requesting only `client` does not
search for Qt, even when the prefix also contains transport libraries. See
[Qt transport](client/QtTransport.md) for source and installed builds.
`rpc_server` supplies the mailbox provider with `core`, `resource` and `wire`;
it does not compile the generic Resource packet processor. `rpc_sessions` adds
`resource_protocol` because the session pool actually routes Resource packets.
The header-only `modbus_server` component (`core` and `resource`) serves a
Model's Modbus map: `telemetry::modbus::Server` and its `/telemetry/modbus.bin`;
the map itself, `telemetry/modbus/Map.hpp`, is part of `core`. A
`tcp::DeviceServer` built with `.modbus = true` lists that file; nothing in
`device_server` depends on it ([Modbus map](ModbusMap.md)). It also brings
`telemetry_modbus_lock()` for CMake and installs
[tools/modbus_map](../tools/modbus_map/README.md), the host tool that records
the optional lock. A host reads that file
with `wire/ModbusMapWire.hpp`, in the header-only `wire` component that
`qt_connection` brings.
The header-only `runtime` component inspects Descriptor v3 and canonical payloads
and stages transactional edits of those values.
It has no dependency on reflection, Model, Codec, Resource, Client or Integration.
Its public types share only the fixed wire kinds and limits used by native types.
See [Runtime schema](client/RuntimeSchema.md) for workspace and borrowed-buffer lifetimes.
Two components are sets rather than parts, for the two programs a newcomer
writes. `device` brings `device_server` and its dependencies and installs
`<telemetry/Device.hpp>`: the Model, its descriptor, `tcp::DeviceServer` and
device-pushed values. `host` brings `encoded_backend`, `dynamic_client`
and `files_client` and installs `<telemetry/Host.hpp>`: the async
`DeviceClient`, the `DynamicClient` with ReadMany and Mixed Batch, the device's
files, a host's half of pushed values and a watch by paths, without Qt. A project without
CMake compiles a device from one source, `lib/telemetry/DeviceSources.cpp`
([tests/component_sets](../tests/component_sets/README.md)).

The optional `dynamic_client` component binds `runtime` to `client`, privately
using the existing FIFO. It includes no Model, Resource or Qt; choose a transport
backend separately. See [Using DynamicClient](client/DynamicClientUsage.md). It carries the
Encoded scalar batch mapping (ReadMany) over the same private FIFO and ordered
FieldRead/FieldWrite/Command/Service requests (Mixed Batch); both are headers that
add `wire` only. Select a concrete enabled Encoded backend separately. See
[ReadMany](client/ReadManyEncoded.md) and [Mixed Batch](client/MixedBatchEncoded.md). Its `Watch.hpp`
reads the Fields a device pushes - ReadMany items - by path: `BasicWatchPaths`
([Device-pushed values](DevicePushedValues.md)). `batch_server` selects the
transport-independent executor and its explicit Encoded admission mapping; selecting
`core` alone does not link either Batch implementation.
The `client` component provides, beside the FIFO, typed scalar ReadMany for generated
or handwritten Codec policies and the same ordered operations with typed requests and
caller-owned response slots. Neither needs RuntimeSchema, a Model or UI headers. See
[Typed ReadMany](client/StaticReadMany.md) and [Typed Mixed Batch](client/StaticBatch.md).
The optional `workbench` component reuses Inspector ownership and the same client
FIFO for transactional Field edits, Write/Refresh, Command execution and Service calls,
and carries the snapshot-preserving background reads and the Mixed Batch requests
([Scalar Watchlist](https://github.com/shpegun60/telemetry-ux/blob/main/doc/ReadManyWatchlist.md)), which add no storage to the base Workbench.
Its shared request editor has no independent scheduler or storage allocation.
Service responses use an explicitly supplied caller-owned buffer and the same
SnapshotStore implementation as Field snapshots.
It has no Qt, native Model, Resource or concrete backend dependency. See [Workbench](client/Workbench.md).
The optional `inspector` component adds a bounded, owned snapshot and lazy value
navigation to `dynamic_client`. It lists all endpoint categories but issues only
FieldRead operations. It has no Qt, Resource, native Model or concrete transport
dependency. See [Inspector Model](client/InspectorModel.md) for ownership and lifecycle.
The optional `tcp_server` component frames existing Resource and TEQ1 packets
into caller-owned storage and invokes the existing dispatchers. Its dependencies
are `resource_protocol` and `encoded_server`; it creates no socket, task, heap
allocation or execution queue. See [TCP integration](../lib/integration/tcp/README.md).
`encoded_backend` exports both `EncodedBackend` and the optional
`RetryingEncodedBackend`; including the latter adds no server, Resource, Qt or
native Model dependency. Both share `client` and `wire` dependencies.

Each target exports only its own headers and declared dependencies. Neither
in-tree targets nor installed exports grant access to the entire `lib` tree.
Each installed header directory is owned by its component; upgrading removes
obsolete headers from that directory. Installation prefixes are relocatable.
Before cleanup, CMake resolves existing path ancestors and requires the real
destination to remain inside its build directory or installation prefix.
Internal symlinks are supported; intermediate links escaping those roots are
refused, including when the destination header directory does not yet exist.
Windows junctions are expanded component by component on the build host because
some CMake versions leave them unresolved in `REAL_PATH`. Dangling/cyclic links,
unsupported Windows device targets and more than 64 link expansions are refused.
Cleanup still unlinks an owned leaf link without deleting its target.
Install destination directories are normalized before GNUInstallDirs derives
paths and exports. The install script also normalizes runtime `--prefix` and
nonempty DESTDIR before cleanup or copying, so `symlink/..` cannot make those
operations use different directories. Relative runtime prefixes resolve against
the installation invocation directory; CMake's stripped root-prefix sentinel
retains root semantics. Root installation tests use an external POSIX DESTDIR.

Build and installation output roots must be trusted directories whose path
components are not concurrently replaced by another process. Path validation
and filesystem cleanup are separate operations; they do not provide an atomic
guarantee against concurrent symlink or junction substitution.

## Projects without CMake

A build that is not CMake (STM32CubeIDE) adds the SDK by hand from a list CMake
generates from this component graph: for each component, its sources, include
directories, definitions and the components it needs. The list is installed as
`share/telemetry/manual-integration/manual-integration.{md,json}`, is never edited
and is checked against a real Cortex-M7 build without CMake on every pull request.
See [Adding the SDK to a project without CMake](ManualIntegration.md). qmake support
ended; the release notes say what replaced it. The Generator remains a Python
host tool; standalone generated codecs have no Client, Resource, Qt or Model dependency.

## Verification

`tests/modules/run.py` builds isolated components, installs and relocates them,
then builds independent downstream projects. Positive controls accompany
expected include and link rejections. The suite checks removed headers on
reconfigure/upgrade and refuses source changes during qualification. `--arm`
compiles and links Cortex-M7 images without executing them.
Cleanup controls cover escaping symlinks with unchanged canaries, allowed
internal/leaf links, fresh output, prefix overrides and POSIX DESTDIR staging.
Windows hosts that cannot create symlinks record that platform limitation.
Junction controls remain mandatory on Windows and need no symlink privilege;
synthetic UNC conversion checks do not access network shares.

Focused dispatcher, descriptor, client, SDK and wire regressions cover preflight,
overlap, error precedence, family statuses and exact bytes. Runtime sanitizers
and the existing CI matrix remain required. All build outputs and receipts
belong outside the source repository. Historical hardware evidence retains its
original source identity; this refactoring does not establish new board results.

## Optional owned Qt connection

`qt_connection` exports [ConnectionSession](client/QtConnectionSession.md), one host
owner/FIFO and its Resource/Encoded TCP reference profile. `qt_tcp_transport`
exports only the Qt Network carrier; `tcp_wire` holds framing without native
server dependencies. A host transport is a link plus a framer: `link` holds the
Qt-free `Framer` contract, `tcp_link` the TCP profile's framer, and
`qt_transport` the `Link` channel and `LinkTransport`, which carries discovery
and exchange for any medium. `TcpTransport` is that transport over a `TcpLink`;
[tests/link_transport](../tests/link_transport/README.md) proves the split
changed nothing it does. `qt_device_server` is the other side: a TCP port on a
computer for a `tcp::DeviceServer`, for an emulator, a simulator or a test
([DeviceListener](../lib/integration/tcp/README.md#from-a-computer-devicelistener)).
It depends on `device_server`, never the reverse: a firmware's components find no
Qt and no socket, and `tests/modules` refuses a portable component that installs
its header. These components are explicit opt-ins and are absent from
the portable default selection. QML/HTML presentation remains in Telemetry UX.
