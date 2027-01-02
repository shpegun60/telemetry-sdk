<a id="документація-telemetry"></a>

# Telemetry documentation

[Repository](../README.md) · [Guide](user/README.md) ·
[API cheat sheet](user/API-CHEATSHEET.md) · [Architecture](Architecture.md) ·
[Runtime native and traversal](user/Ergonomics.md) ·
[Command/Service: one result](user/FlatNative.md) ·
[Wire v3.1](WireV3.md) · [A client without the SDK](user/ReadingAFieldByHand.md) ·
[Tests](../tests/README.md)

[Create client code: the window](codegen/CreateClientCode.md) ·
[C++/TS/JS SDK generator](codegen/CodeGenerator.md) ·
[Generated C++](codegen/GeneratedCppApi.md) · [Generated JS/TS](codegen/GeneratedTsJsApi.md) ·
[Type names, group trees and endpoint handles](codegen/GeneratedNamesAndHandles.md) ·
[Schema compatibility](codegen/GeneratedSchemaCompatibility.md) ·
[Asynchronous client](client/AsyncClient.md) ·
[Runtime schema and values](client/RuntimeSchema.md) ·
[DynamicClient contract](client/DynamicClient.md) · [Runtime client usage](client/DynamicClientUsage.md) ·
[Read-only Inspector Model](client/InspectorModel.md) ·
[FieldWrite, Command and Service Workbench](client/Workbench.md) ·
[Production C++ Encoded ReadMany](client/ReadManyEncoded.md) · [ReadMany: measured results of the earlier experiments](client/ReadManyEvidence.md) ·
[Typed C++ ReadMany](client/StaticReadMany.md) ·
[JS/TS ReadMany](client/JsReadMany.md) ·
[JS/TS Mixed Batch](client/JsBatch.md) ·
[Dynamic JS/TS client](client/DynamicJsClient.md) ·
[JS/TS connection Session](client/ConnectionSession.md) ·
[Optional structural metadata](codegen/GeneratedMetadata.md) ·
[Installed SDK packages](SDKPackages.md) ·
[A project without CMake (STM32CubeIDE)](ManualIntegration.md) ·
[Optional Qt transport components](client/QtTransport.md) ·
[Typed C++ Mixed Batch](client/StaticBatch.md) ·
[Mixed Encoded Batch](client/MixedBatchEncoded.md) ·
[Mixed Batch host example](../examples/batch/README.md) ·
[Qt/QML scalar Watchlist](https://github.com/shpegun60/telemetry-ux/blob/main/doc/ReadManyWatchlist.md) ·
[What a read costs on the wire](ReadCost.md) ·
[Qt/QML Inspector example](https://github.com/shpegun60/telemetry-ux/blob/main/examples/inspector/README.md) ·
[NUCLEO-H7S3L8 UART/DMA](../examples/nucleo_h7s3l8/README.md) ·
[All examples and build entry points](../examples/README.md)

[Optional Integration adapters](../lib/integration/README.md) join the independent
modules. The Inspector uses Resource to load the Descriptor and Encoded
for a live FieldRead; TCP and UART are separate transports of the application.

**[API Map: Native / Encoded / Codec / Resource](user/APIOverview.md)** —
a short choice of scenario with the headers, dependencies, references and runnable examples.

**One shape everywhere: a group tree, paths and handles.** `ts::group(name, items...)`
and `Model{branches...}` describe the device; the path `adc/channel1/Gain` addresses
the endpoint on the device, in the Static C++ client, in TS/JS and in the Dynamic client
([one operation in four places](user/APIOverview.md#one-operation-in-four-places)).
Flat catalogs, the public `makeId` and generated symbols by family have been
[removed](user/APIOverview.md#gone).

This index describes the current C++20 `telemetry` and descriptor v3.1, the only version
(v3.0 is rejected). For the first
integration start with [GettingStarted](user/GettingStarted.md); complete
programs have separate runnable source files. The tables below lead to the
document that owns each topic.

<a id="навігація"></a>

## Navigation

- [Connecting step by step](#connecting-step-by-step)
- [Reference by task](#reference-by-task)
- [Complete examples](#complete-examples)
- [Modules and contracts](#modules-and-contracts)
- [Checks and measurements](#checks-and-measurements)
- [Documentation upkeep and the archive](#documentation-upkeep-and-the-archive)
- [Records kept in Ukrainian](#records-kept-in-ukrainian)

<a id="підключення-за-кроками"></a>

## Connecting step by step

| Step | Document | Result |
| --- | --- | --- |
| 1 | [First integration](user/GettingStarted.md) | Source/include settings, your own Device, a Model group, handles and paths |
| 2 | [Application integration](user/ApplicationIntegration.md) | Validation, facade, lifetimes, slots and consistent access to state |
| 3 | [Transport walkthrough](user/TransportWalkthrough.md) | Receive chunks → complete packet → operation → reply |
| 4 | [Device integration](../examples/device_integration/README.md) | A multi-file project with CMake and host checks |
| 5 | [Diagnostics](user/Troubleshooting.md) | Solutions for compiler/linker, type, ID, status, Workspace and framing questions |

Steps 1–2 are enough for local typed access. For remote access
add transport framing and the encoded adapter; the file interface is a separate choice.
The [user guide](user/README.md) compares these routes on one diagram.

<a id="довідник-за-завданням"></a>

## Reference by task

| You need | Document |
| --- | --- |
| To recall the declarations and the names of the calls | [API cheat sheet](user/API-CHEATSHEET.md) |
| A model from branch files, paths and named handles | [Model: group tree](user/Model.md#group-tree-a-model-from-branch-files), [example](../examples/group_tree/README.md) |
| The same operation on the device, in Static C++, TS/JS and the Dynamic client | [API Map](user/APIOverview.md#one-operation-in-four-places), [client handles](codegen/GeneratedNamesAndHandles.md) |
| Getter/setter and concrete Field operations | [Fields](user/Fields.md) |
| A Field directly on a variable, without a getter and setter | [Fields bound to variables](user/FieldsBoundToVariables.md) |
| Only the parts of the SDK you need beside your own code and transport | [Using only what you need](user/UsingOnlyWhatYouNeed.md) |
| Range, unit, default value and decimals in the descriptor | [Value limits](user/ValueLimits.md) |
| A question before a Command that cannot be taken back | [Commands](user/Commands.md#ask-before-it-runs) |
| What a Field and its options cost in flash | [Flash cost](FlashCost.md) |
| The Request and the result of an application action | [Commands](user/Commands.md) |
| Request/Response, Service statuses and the reply payload | [Services](user/Services.md) |
| Local tables, packed IDs and the internal catalog engine under the tree | [Tables and catalogs](TablesAndCatalogs.md) |
| The structural TypeRegistry, ModelView and all runtime indexes | [Model](user/Model.md) |
| Large catalogs, unique DTOs, visitor code size and module dependencies | [Scalability](Scalability.md), [reproducible checks](../tests/core/scalability/README.md) |
| The canonical codec, Workspace/Lease, scratch and overlap | [Codec and Workspace](user/CodecAndWorkspace.md) |
| All callback/binding forms, exact/As access, enums, iteration and slots | [Native API](user/NativeApi.md) |
| Custom files, providers and cursors | [Resource files](user/Resources.md) |
| To give each board an ID of its own | [Which device it is](user/GettingStarted.md#step-11-say-which-device-it-is) |
| The Model descriptor, Values, fingerprint and whole-token READ | [Descriptor and Values](user/DescriptorAndValues.md) |
| LIST/STAT/READ/WRITE/SAVE, framing and transport integration | [Transport and resources](user/TransportAndResources.md) |
| Typed remote calls, retry and caller-owned result decode | [RpcClient v1](RpcClientV1.md) |
| N mailboxes, session handles, the ACK gate and a shared Workspace | [RpcSessionPool v1](RpcSessionsV1.md) |
| Connect telemetry resources and a real COBS endpoint | [COBS integration](user/COBSIntegration.md) |
| Return a `const T&` without an owning copy and secure the lifetime | [Borrowed native values](BorrowedNativeValues.md) |
| Understand the boundaries of the Model, codec, providers and transport | [Architecture](Architecture.md) |
| Implement an independent descriptor/Values decoder | [Wire v3.1](WireV3.md) |
| Write a client without the SDK: PackedId, value encoding, TEQ1 request and reply | [WireV3](WireV3.md#request-and-reply-frames-teq1-v1), [Reading a Field without the SDK](user/ReadingAFieldByHand.md) |
| Move a consumer from the previous API | [Migration guide](StructuredTelemetryV3MigrationGuide.md) |
| Update the headers and accessor types and fully rebuild the consumer | [Release notes](ReleaseNotes.md) |
| Build or check a specific example | [Example checks](../tests/docs/README.md), [test index](../tests/README.md) |

<a id="повні-приклади"></a>

## Complete examples

| Example | What it demonstrates |
| --- | --- |
| [Group tree](../examples/group_tree/README.md) | A model from branch files, named handles, access by path and type names |
| [User-guide programs](../examples/user_guide/README.md) | OrdinaryClass (a class bound as it is), QuickStart (a group, handles, a member path), Native, custom Resources and encoded access without files |
| [Device integration](../examples/device_integration/README.md) | A business class, a public facade, tables in the `.cpp` and a bounded stream receiver |
| [COBS integration](../examples/cobs_integration/README.md) | A real sibling COBS endpoint, a client/server resource exchange, TX backpressure and recovery on the host |
| [Custom resources](../examples/resources/README.md) | Add providers with your own paths |
| [RPC mailbox](../examples/rpc_mailbox/README.md) | RPC through a file table, an external connectionGeneration, the ACK before dispatch and a checked reply |
| [Typed RPC client](../examples/rpc_client/README.md) | The Begin/decode API, real Resource packets and a lost ACK |
| [Multi-session RPC](../examples/rpc_multi_session/README.md) | Independent mailboxes, generation/release, a shared Model and a serialized Workspace |
| [Structured client](https://github.com/shpegun60/telemetry-ux/blob/a336b8c2984d5adf235b0791b545a37d3da3cc8b/examples/structured_client/README.md) | Installed SDK payload tools in Telemetry UX |
| [Optional Bind/Exchange](../examples/structured_protocol/README.md) | A descriptor agreement and a control envelope owned by the application |

Fenced fragments explain a single step; take the complete program to build
from the linked translation unit or example project. The host receiver
and the simulated Device are not an execution of the HAL or of a transport on an MCU.

<a id="модулі-та-контракти"></a>

## Modules and contracts

| Module/contract | Technical reference |
| --- | --- |
| Native endpoints, TypeRegistry and Model | [Telemetry](../lib/telemetry/README.md) |
| Late binding | [Slots](../lib/common/Slots.md) |
| The independent filesystem/providers | [Resource](../lib/resource/README.md) |
| Packet processor | [Resource protocol](../lib/resource/protocol/README.md) |
| Device files: every `/telemetry/` path, its order, what a host may write, names for a device's own files | [Device file conventions](DeviceFileConventions.md) |
| A Modbus map from the Model (the map, the server and `/telemetry/modbus.bin` built; the device-side range check, the optional lock and its tool to come) | [Modbus map](ModbusMap.md) |
| The optional RPC provider: wire v1.0, retries, states and the session | [RpcMailbox contract](RpcMailboxV1.md), [host example](../examples/rpc_mailbox/README.md) |
| The optional typed caller and the server session manager | [RpcClient](RpcClientV1.md), [RpcSessionPool](RpcSessionsV1.md) |
| Descriptor/Values provider lifetime and storage | [V3 providers](../lib/integration/telemetry/v3/README.md) |
| Exact wire constants, default ceilings, goldens, PackedId, value encoding and TEQ1 frames | [Wire v3.1](WireV3.md), [freeze manifest](../tests/core/freeze/contract.json), [walkthrough bytes check](../tests/field_by_hand/README.md) |
| The JS native payload codec and parser | [Client API](../tests/structured_client/README.md) |

<a id="перевірки-та-вимірювання"></a>

## Checks and measurements

[Library audit 2026-11-02](https://github.com/shpegun60/telemetry-sdk/blob/v1.0.0/doc/evidence/library-audit-2026-11-02/README.md):
file coverage, reproduced defects, fixes, checks and the measured cost.

[Complete repeated line review of the library](https://github.com/shpegun60/telemetry-sdk/blob/v1.0.0/doc/evidence/library-line-review-2026-11-02/README.md):
221 `lib` files, the generator, Qt/QML, exact ranges and seven targeted fixes.

Start with the [test index](../tests/README.md): host execution, sanitizers,
ARM compile/link/disassembly and H7S execution are separate kinds of evidence.
Every receipt/report has its own captured inputs and source identity.
The success of an old checkpoint does not prove the status of a new commit.

| Evidence | What to look for in it |
| --- | --- |
| [Qualification suite index](../tests/core/README.md) | The supported suites and the command for the contract you need |
| [Borrowed software/ARM checks](../tests/core/borrowed/README.md) | Result/lifetime refusals, storage budgets, ABI and codegen gates |
| [Borrowed H7S harness](../tests/core/borrowed/h7s/README.md), [results](../tests/core/borrowed/h7s/RESULTS.md) | The actual owning/borrowed comparison profiles, cycles, observed stack and their limits |
| [MCU harness](../tests/core/mcu/README.md), [H7S contract](../tests/core/mcu/h7s/README.md), [results](../tests/core/mcu/h7s/RESULTS.md) | Mixed/Scale scenarios, captured source, image bounds and a full Flash restore/readback |
| [Descriptor](../tests/core/descriptor/h7s/README.md), [Values](../tests/resources/providers/h7s/README.md), [Exchange](../tests/structured_protocol/h7s/README.md) | Separate H7S receipts for the corresponding consumers |
| [Resource image equivalence](../tests/resources/evidence/README.md) | A file-only comparison with the retained images; this is not a new hardware run |
| [RpcClient / sessions qualification](qualification/RpcExtensionsQualification.md) | The API, the final host/ARM matrix, memory and the unchanged earlier firmware bytes |
| [Stage 15 freeze checkpoint](qualification/StructuredTelemetryV3FreezeQualification.md) | The historical baseline contract and its exact-SHA verification. A historical record, in Ukrainian |
| [Stage 20 qualification checkpoint](qualification/StructuredTelemetryV3FinalQualification.md) | The closed migration baseline, the software/H7S inputs of that time and the publication gate. A historical record, in Ukrainian |
| [Pre-borrowed receipt archive](https://github.com/shpegun60/telemetry-sdk/blob/v1.0.0/doc/evidence/pre-borrowed/README.md) | The exact earlier receipts/validators, kept apart from the updated input sets |
| [Pre-unification evidence](https://github.com/shpegun60/telemetry-sdk/blob/v1.0.0/doc/evidence/pre-unification/README.md) | The saved earlier measurements with unchanged source identities |

<a id="підтримка-документації-й-архів"></a>

## Documentation upkeep and the archive

The repository README is the landing page; this index routes the reader;
the user guide explains usage; the module guides and the wire reference own
the contracts. When the API changes, update the relevant guide and the runnable example
together and run the matching runner from the [test index](../tests/README.md).

The cancelled scalar plan, the completed implementation plan, old reviews,
transcripts and exploratory probes are kept outside the active checkout.
The exact inventory, the archive and the hash verification are described in
[Repository maintenance](RepositoryMaintenance.md). The saved receipts
and measurements stay with their original source identities: the current ones
in the evidence directories under `tests/`, the measurement records collected up
to 1.0.0 in tag `v1.0.0`. They are available to verify where the results came from;
the current API is defined by the references above.

<a id="records-kept-in-ukrainian"></a>

## Records kept in Ukrainian

The documents in the repository are in English, with these exceptions. Each is a
historical record or a piece of measured evidence: it describes what was done
and measured at one commit, not how the 1.0 API behaves, and translating it
would put new words into a record whose text is part of its evidence. They are
kept as they were written, in Ukrainian.

| Record | What it is |
| --- | --- |
| [Stage 15 freeze checkpoint](qualification/StructuredTelemetryV3FreezeQualification.md) | The qualification record of the frozen baseline contract |
| [Stage 20 qualification checkpoint](qualification/StructuredTelemetryV3FinalQualification.md) | The qualification record of the closed migration baseline |
| [RPC H7S results](../tests/rpc/mailbox/h7s/RESULTS.md) | The measured results of the RPC run on the H7S board |

[SDK + UX source audit](https://github.com/shpegun60/telemetry-sdk/blob/v1.0.0/doc/evidence/sdk-ux-audit-2026-11-05/README.md) — source coverage, confirmed repairs and qualification limits.
