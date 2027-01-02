# Runnable examples

Author: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.

Choose an example here before selecting its build project. The repository's
root `CMakeLists.txt` builds and installs the library. Ready-to-run windows live
in Telemetry UX; the Universal Inspector has its own CMake project in
`telemetry-ux/examples/inspector`. Application-specific Qt windows do not belong
to the SDK.

Run commands in each linked README from the Telemetry repository root unless
that README explicitly changes directory. Put generated SDKs, build directories
and test receipts outside the source checkout. Qt, the STM32 SDK and COBS are
required only by the examples that explicitly select them.

## Start with a complete program

| Task | Example and build entry point |
| --- | --- |
| Read, write and call by name from a class of a Qt program | [Qt by name](qt_by_name/README.md), `qt_by_name/CMakeLists.txt`; no window |
| The same with the types of the device, made by the build; another firmware is refused | [Device types](device_types/README.md), `device_types/CMakeLists.txt`; no window |
| A page that watches a device over a WebSocket: values by themselves, members and elements | [Web watch](web_watch/README.md), `web_watch/CMakeLists.txt`; needs Qt Network for the device |
| Connect a browser to the reference WebSocket server with an owned Session | [Connection Session](connection_session/README.md), no GUI package required |
| Build the Model from one file per subsystem, with named handles, paths and type names | [Group tree](group_tree/README.md), `group_tree/CMakeLists.txt` |
| A first Model: one group, handles and a member path | [User-guide programs](user_guide/README.md); start with `OrdinaryClass.cpp`, then `QuickStart.cpp`; no Qt or transport |
| Local Native Field, Command and Service without a Model | [User-guide programs](user_guide/README.md), `NativeOnly.cpp` |
| Integrate your device class and receive complete requests | [Device integration](device_integration/README.md), `device_integration/CMakeLists.txt`; one group, `device`, with handles for the facade |
| The device's owner loop over a socket: `receive`, `outgoing`, `sent`, a request that must wait | [Device server loop](device_server_loop/README.md), compiled and run by `tests/docs/run.py` |
| Read a Field without the SDK, byte by byte | [Reading a Field without the SDK](../doc/user/ReadingAFieldByHand.md), checked by [field_by_hand](../tests/field_by_hand/README.md) |
| Inspect or transactionally edit unknown DTO bytes offline | [Runtime schema](runtime_schema/README.md); standalone reader/writer commands |
| Call unknown runtime endpoints | [DynamicClient](dynamic_client/README.md), `dynamic_client/CMakeLists.txt` |
| Write, execute Commands/Services and read in one ordered request | [Mixed Batch](batch/README.md), `batch/CMakeLists.txt` |
| Read 1–32 selected scalar Fields in one Encoded operation | [ReadMany](read_many/README.md), `read_many/CMakeLists.txt` |
| Read 8 to 32 Fields from the NUCLEO fixture over UART, without QML | [ReadMany over UART](read_many_uart/README.md), `read_many_uart/CMakeLists.txt`; needs Qt SerialPort, COBS and the board firmware |
| Use a portable read-only model without Qt | [InspectorModel](inspector/README.md), `inspector/CMakeLists.txt` |
| Open the Universal Inspector window | [Qt/QML Inspector](https://github.com/shpegun60/telemetry-ux/blob/main/examples/inspector/README.md), `telemetry-ux/examples/inspector/CMakeLists.txt` |
| Edit a Field and read back its applied value | [FieldWrite Workbench](https://github.com/shpegun60/telemetry-ux/blob/main/examples/inspector/README.md#read-edit-write-and-refresh), same Qt/QML project; choose Writable demo |
| Put your own Fields, settings and Commands on a NUCLEO-H7S3L8 | [my_device](nucleo_h7s3l8/my_device/README.md): edit `MyDevice.hpp`, double-click `FlashMyDevice.bat` |
| See what a device can have, on a NUCLEO-H7S3L8 | [showcase](nucleo_h7s3l8/showcase/README.md): waves, a spectrum, a motor, a value of every type, values the board sends by itself, its settings as a file; double-click `FlashShowcase.bat` |
| Connect that window to NUCLEO-H7S3L8 over UART/DMA | [Board firmware](nucleo_h7s3l8/README.md), `nucleo_h7s3l8/Build.ps1`; enable serial in the Inspector project |

The Inspector starts with an in-process Demo device. TCP can also be exercised
with its loopback demo server. UART requires Qt SerialPort, the documented COBS
revision and separately built device firmware. Importing a Descriptor file alone
provides metadata browsing, not live device values.

## Generated SDKs and clients

| Example | What to build |
| --- | --- |
| [Generated C++](codegen_cpp/README.md) | `codegen_cpp/CMakeLists.txt` generates the SDK and builds the standalone, Encoded and RPC programs |
| [Generated Encoded](codegen_cpp/ENCODED.md) | Build the `codegen_encoded` target through the C++ project above |
| [Generated RPC](codegen_cpp/RPC.md) | Build the `codegen_rpc` target through the C++ project above |
| [Generated web](codegen_web/README.md) | Follow its SDK generation and Node/browser commands |
| [Portable async client](async_client/README.md) | Bare-metal owner loop and FreeRTOS port examples; application supplies the backend and transport |
| [Static client over TCP](static_client_tcp/README.md) | The generated C++ client reaching a `DeviceServer` over TCP: descriptor from your model, `TcpTransport`, admission, packet pump; built and run by `tests/static_client_tcp/run.py` |
| [JS/TS async client](client_web/README.md) | Shared runtime, typed callbacks and application transport |

The [generator](../tools/README.md) is a Python host tool. Native API and a typed
client with an application Codec do not require a Generated SDK. Generated
clients address endpoints by path and handle (`device.read<"adc/Config">(cb)`,
`await device.read('adc/Config')`); see the
[API map](../doc/user/APIOverview.md#одна-операція-в-чотирьох-місцях).

## Resource and transport integration

| Example | Purpose |
| --- | --- |
| [Resource providers](resources/README.md) | Generic custom files and providers |
| [COBS](cobs_integration/README.md) | Real COBS framing/pools on a simulated host port |
| [RPC mailbox](rpc_mailbox/README.md) | Server request/result lifecycle through Resource |
| [RPC client](rpc_client/README.md) | Low-level client packet engine and host peer |
| [RPC sessions](rpc_multi_session/README.md) | Multiple independent server mailbox sessions |
| [Structured native fixture](structured_client/README.md) | Native DTOs and a Qt Core console payload smoke |
| [Structured browser payload tools](https://github.com/shpegun60/telemetry-ux/blob/a336b8c2984d5adf235b0791b545a37d3da3cc8b/examples/structured_client/README.md) | Telemetry UX over installed C++ and npm SDK packages |
| [Bind/Exchange](structured_protocol/README.md) | Optional application-owned agreement example |
| [Shared serial profile](../lib/integration/serial/README.md) | SDK header used by both Inspector and Nucleo; not a separate executable |

Reusable transport-neutral adapters belong to [Integration](../lib/integration/README.md).
The measured results of the experiments that preceded ReadMany (the read paths
compared, compact frames against a padded Service) are kept in
[ReadManyEvidence](../doc/client/ReadManyEvidence.md); the experiments themselves are retired.
Qt sockets, GUI objects and board HAL configuration stay in their application
examples. See [modules](../doc/Modules.md) for CMake selection (and the file list for a project without CMake) and
[maintained tests](../tests/README.md) for qualification commands.
