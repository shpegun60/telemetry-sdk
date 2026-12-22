# Optional integrations

Author: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.

Integration connects the independent Telemetry, Resource and Client modules.
Select the adapter needed by the application; portable models and queues do not
select a transport, Qt, an operating system or a second execution queue.

## Choose an adapter

Every CMake component, its public headers, what it depends on and what it is for are
in one table: [Components](../../doc/Modules.md#components). Headers are included using
the paths shown there. Their implementation files remain under `lib/integration`.

Client adapters, the runtime client, Inspector and TCP integration use
`telemetry::integration::<adapter>`. The Descriptor/Values/RPC file providers
use `resource::telemetry::v3`: this is an extension implemented here, and does
not add Telemetry knowledge to `lib/resource`. The shared byte contracts are in
`lib/wire`; native RPC client code is in `lib/client/rpc`.

The TCP component contains no socket implementation. The reusable Qt serial
adapter belongs to the optional SDK components described in
[Qt transport](../../doc/client/QtTransport.md). Socket implementations, serial-port
selection and GUI controllers belong to the application; maintained
examples are [Inspector QML](https://github.com/shpegun60/telemetry-ux/blob/main/examples/inspector/README.md),
[COBS integration](../../examples/cobs_integration/README.md) and
[NUCLEO-H7S3L8](../../examples/nucleo_h7s3l8/README.md).

## CMake

For an installed package, select both the client facade and a concrete backend:

```cmake
find_package(Telemetry REQUIRED COMPONENTS dynamic_client encoded_backend)
target_link_libraries(my_app PRIVATE
    Telemetry::dynamic_client Telemetry::encoded_backend)
```

For a source checkout, select the same components before adding the repository:

```cmake
set(TELEMETRY_COMPONENTS "dynamic_client;encoded_backend")
add_subdirectory(path/to/telemetry telemetry-build)
target_link_libraries(my_app PRIVATE
    Telemetry::dynamic_client Telemetry::encoded_backend)
```

Dependencies in the table are selected automatically. `core` is needed when the
application owns a native Model; a remote-only DynamicClient does not need it.
Use `inspector` instead of `dynamic_client` for the read-only browser facade.
The default root installation includes Inspector, Workbench and TCP; explicit component
selection keeps smaller applications independent. Installed targets export only
their selected component headers and dependencies.

## Component selection

Select the CMake components in the table; the installed targets export only the selected
components' headers and dependencies.

| Adapter | Component |
| --- | --- |
| Encoded/Retrying Encoded backend | `encoded_backend` |
| RPC backend | `rpc_backend` |
| TEQ1 server dispatcher | `encoded_server` |
| Descriptor and Values providers | `resource_adapter` |
| RPC mailbox provider | `rpc_server` |
| RPC session pool | `rpc_sessions` |
| Native TCP stream/server | `tcp_server` |
| DynamicClient, Inspector, FieldWrite Workbench | `dynamic_client`, `inspector`, `workbench` |
| The native RPC engine without DeviceClient | `rpc_client` |
| Mixed Batch client, server | `dynamic_client`, `batch_server` |

A project without CMake takes the sources and include directories of the same
components from the list CMake generates ([manual integration](../../doc/ManualIntegration.md)).
Mixed Batch's separate TBM1 capability enables operation 6;
TRM1 remains read-only. See [Mixed Batch](../../doc/client/MixedBatchEncoded.md) for
buffer budgets, ordered execution and explicit retry semantics.

## Ownership and completion

The application owns transport buffers, schema storage and the owner loop.
DynamicClient uses the existing DeviceClient FIFO. Inspector copies a response
before its borrowed callback ends and retains one selected snapshot. A changed
schema/session requires invalidation, drain and actual transport/peer cleanup.
Queue emptiness alone does not prove physical TX/DMA release.

See [module boundaries](../../doc/Modules.md),
[DynamicClient usage](../../doc/client/DynamicClientUsage.md),
[Inspector ownership](../../doc/client/InspectorModel.md),
[asynchronous client and transport](../../doc/client/AsyncClient.md) and
[RPC sessions](../../doc/RpcSessionsV1.md) for the complete contracts.
