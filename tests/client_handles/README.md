# Endpoint handles by path: generated and Dynamic clients

The generated (Static) device of a v3.1 descriptor and the Dynamic clients'
`endpoint(path)` give the same handles for the same paths
([reference](../../doc/codegen/GeneratedNamesAndHandles.md)). One native Model serves every
client: the group-tree fixture of [`../structured/group_tree`](../structured/group_tree),
whose descriptor is `tests/structured/descriptor/tree.hex` (the runner checks it).

- [`Parity.cpp`](Parity.cpp): in one process, the generated `tree_api::client::Device`
  over the generated `DeviceClient` and `DynamicClient::endpoint(path)` over
  RuntimeSchema, each behind its own Encoded backend dispatching into the Model.
  Every Field reads the same bytes; member paths read their part; a write through one
  client reads back through the other; Commands and Services answer the same; both
  refuse a read-only write with `ReadOnly`; the nested form, `device.endpoint<"...">()`
  and `tree_api::client::endpoint<"...">(device)` are one handle with the device's
  PackedId; a kept Dynamic handle refuses after its admission ends. The handle
  of a path that did not resolve refuses a chained call with `InvalidArgument`,
  and `accepts()` names why (`NoEndpoint`, `NoMember`, `MemberOfCall`). With no
  admission the chained call is still `NotAdmitted`. It prints the Dynamic
  refusals in `describePath()` wording.
- [`Bridge.cpp`](Bridge.cpp) and [`Parity.mjs`](Parity.mjs): the same in JS, the generated
  `bindDevice(client)` against `DynamicClient.endpoint(path)`, run once with the published
  JS and once with the compiled TS handles. The refusals both JS clients throw are
  compared with each other and, by the runner, with the C++ lines.
- [`Usage.ts`](Usage.ts): strict TypeScript over the path forms; every
  `@ts-expect-error` (unknown path, member path, wrong kind, read-only write, wrong
  value type, missing request) must be an error.
- The runner's C++ probes must fail for their reason: an unknown path (the diagnostic
  shows `Path<18>{"adc/channel9/Gain"}`), `read<P>()` of a Command, `call<P>()` of a
  Field, and a wrong value type (the note shows the path). A program using only the
  path forms, built without debug information (which spells every template argument),
  must keep no path text in its image.

```sh
python3 -B tests/client_handles/run.py --build-dir /external/handles \
  --cxx g++ --node node --tsc /path/to/typescript/bin/tsc
python3 -B tests/client_handles/run.py --build-dir /external/handles-asan \
  --cxx clang++-18 --sanitize --node node --tsc /path/to/typescript/bin/tsc
```

## On a Cortex-M7

A client on another microcontroller is what the generated client is for.
[`arm.py`](arm.py) generates `tree_api` from `tree.hex` alone (no native Model, Node
or TypeScript), compiles [`Arm.cpp`](Arm.cpp) - a read, a write, a Command and a
Service by path, with their completions - for a Cortex-M7 at `-Os` and `-O2`, and
links it with no start files. Each image must reference no allocation, keep no path
text in its loaded bytes, and stay within its budgets for code (`.text` and
`.rodata`) and the largest stack frame; `summary.json` keeps the sections and the
five largest frames. The CI's Cortex-M7 job runs it with ARM GCC 13.2.

| | code, 13.2 / 14.3 | largest frame | budget: code, frame |
| --- | --- | --- | --- |
| `-Os` | 6264 / 3540 bytes | 512 bytes | 8000, 640 |
| `-O2` | 8444 / 5684 bytes | 384 / 376 bytes | 11000, 512 |

The largest frame is the entry's, with the generated `Device` on its stack. These
are offline object measurements of the typed paths, not of a firmware image or a
backend's construction; nothing runs on a target.

```sh
python3 -B tests/client_handles/arm.py --build-dir /external/handles-arm \
  --arm-cxx arm-none-eabi-g++
```

The build directory must be outside the checkout or under its ignored `build/`.
No hardware is used.
