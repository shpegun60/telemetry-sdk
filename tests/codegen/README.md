# Code generator qualification

From the repository root, with a C++20 compiler, Node 22 and TypeScript 5.9.3:

```sh
python3 tests/codegen/run.py --cxx g++ --node node --tsc /path/to/typescript/bin/tsc --arm-cxx arm-none-eabi-g++ --build-dir /tmp/telemetry-codegen-gcc
python3 tests/codegen/run.py --cxx clang++-18 --node node --tsc /path/to/typescript/bin/tsc --sanitize --build-dir /tmp/telemetry-codegen-sanitized
python3 -m unittest discover -s tests/codegen -p 'test_*.py' -v
```

Add `--browser-python /path/to/playwright-venv/bin/python` to execute both emitted
JS and TS-compiled ESM in actual Chromium. Install the pinned CI browser tooling
into a separate environment with `pip install playwright==1.63.0` followed by
`python -m playwright install --with-deps chromium`.

All builds, generated SDKs, logs and `summary.json` remain outside the repository.
The runner downloads no tools and flashes no hardware. Standalone C++ compilation
deliberately has no Telemetry/PFR/magic_enum include paths. A second translation
unit exercises header linking. The optional native path checks explicit sparse
and 64-bit enum dictionaries. Direct Encoded and existing RpcClient integration
execute against an actual native Model; the RPC path includes fragmentation,
retry identity, one-shot execution and session/schema admission.

The native producer exports real Descriptor and canonical Config/Request/
Response/all-scalar/empty payloads. Both emitted JS and TS-compiled JS execute
against these bytes, the independent existing browser codec, direct Encoded
dispatch and Resource/RpcMailbox. Hostile names, integer limits, bool validation,
float semantics, offset views, arrays, open enum values, immutable metadata,
failed empty responses and malformed protocol envelopes have explicit checks.
Parser and publication controls include mutations, corrupted fingerprints,
readonly `--check`, modified/unowned output refusal, link traversal and rollback.

Counted execution floors are enforced by the runner. Compilation results and
runtime counts are separate. Benchmark records compare the same generated DTO
through native/generated codecs and retain checksums. Optional ARM measurements
record sections, undefined symbols and compiler stack reports. These are
compiler/host observations, not measured hardware speed or whole-firmware RAM.
Existing frozen golden files and historical hardware receipts remain unchanged.

`WireEditing.mjs` additionally checks opt-in JS and compiled TS preserving codecs
against the actual native Descriptor. It compares exact F32/F64 NaN/signed-zero
bytes, nested edits, offset views, seed ownership, invalid originals and ordinary
finite writes. A deliberately corrupted preservation branch must fail the same
byte oracle. Default generated SDKs retain their prior output without that option.

Declared units, ranges, steps and defaults ([limits.py](limits.py),
[test_limits.py](test_limits.py)): one readable device, one with names and values a
generator could trip over, a flat one with catalogs instead of a tree, and the descriptor of the real
[producer](../core/value_limits/README.md). Every C++ constant, encoded, is the bytes the
descriptor carries; every JS and TS constant is what the SDK's own reader decodes
([Limits.mjs](Limits.mjs)), and neither has one more. What `TelemetryBindings.hpp` declares for
each struct is, for a native Model, the same bytes again. [Limits.cpp](Limits.cpp) and
[LimitsUsage.ts](LimitsUsage.ts) use them as a program would, and what the device does not
declare must not compile. [LimitsProbe.cpp](LimitsProbe.cpp) builds the same object, byte
for byte, with and without limits it does not use, on the host and for the Cortex-M7. More
than four thousand `f32` texts are held against `std::to_chars`. The goldens include the
`inspect` table and its CSV.

**An update that is cut off** ([test_publication.py](test_publication.py), [cut.py](cut.py)): the process is ended before
every single step of an update, and once more in the middle of every file it writes, in both ways an update can go - the
whole folder in one move, and file by file when Windows refuses that. After each of them every file is whole, old or new, and the next
run settles the folder without a question. The same steps are made to fail one after the other: a full disk, a
locked file, any other error. Python itself announces each step (audit events), so there is no hook in the program and a
new step cannot be forgotten. The programs that hold a folder - a watcher, a terminal, an open or
a locked header - are real ones and only there on Windows.

**The answers for a window** ([test_plan.py](test_plan.py)): every state of a folder is made for real, asked for through the
command line, and the command the plan gives is run. [test_streams.py](test_streams.py) reads small servers that stand
for a device over TCP and over a serial line, and for everything that is not one ([fake_device.py](fake_device.py)); the serial
frames are held against [the C++ ones](../serial_trace/trace.golden).

**The lines a window shows when it is done** ([examples.py](examples.py)): the runner takes them as the generator gives them for
eight test devices, compiles the C++ against the generated headers and the SDK with `-Wall -Wextra -Werror` and runs it,
runs the JavaScript in Node and checks the TypeScript with `tsc --strict`. A path the device does not have must not compile.

Descriptor v3.1 ([names.py](names.py), [test_names.py](test_names.py)): goldens for a
named flat model and a two-branch tree ([goldens](goldens), refreshed only by
`python tests/codegen/names.py write-goldens`); flat inputs, which get the same group
form and handles (a kind suffix where two families share a name) and no per-family
symbols; a v3.0 input refused with the one wording of the three decoders; named, tree and
attributed fixtures through every web check; a native Model rebuilt from the generated
DTOs re-emits the named, tree, unnamed-tree, flat unnamed and native descriptors and three
with limits byte for byte; RuntimeSchema against
generated metadata and `typeName<T>()` for every name and path; code written for a
flat model compiles against the same model in the group form (C++ and TS); fifteen sets of
type names that TypeScript refuses or that come close to those, where the compiler is asked
what the declaration means by a name and the module has to have that name and to write that
type's bytes ([TypeNames.mjs](TypeNames.mjs)); every
path form of the generated device is its nested handle; `TelemetryBindings.hpp` is
refused for a descriptor with attributes beside the limits, naming the tags.
