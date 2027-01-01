<a id="масштабування-telemetry-у-великому-проєкті"></a>

# Scaling Telemetry in a large project

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.

[Index](README.md) · [Architecture](Architecture.md) ·
[Tables and catalogs](TablesAndCatalogs.md) · [Model](user/Model.md) ·
[Application integration](user/ApplicationIntegration.md)

This document separates the number of endpoints, the number of unique C++ types,
the cost of compilation and the cost of execution. Its purpose is to help
organize a large application and to reproduce specific limits; it is not a promise
that an arbitrary 500-2000 endpoints build with the default flags of any
compiler or fit into the Flash of any STM32.

<a id="навігація"></a>

## Navigation

- [What has been measured](#what-has-been-measured)
- [Conditions of the compile-time check](#conditions-of-the-compile-time-check)
- [One large table and several catalogs](#one-large-table-and-several-catalogs)
- [Repeated roots and unique types](#repeated-roots-and-unique-types)
- [Reducing the registry roots](#reducing-the-registry-roots)
- [What a large device costs the compiler](#what-a-large-device-costs-the-compiler)
- [Host ELF sections](#host-elf-sections)
- [Limits of the library contract and of the compiler](#limits-of-the-library-contract-and-of-the-compiler)
- [How to organize a large application](#how-to-organize-a-large-application)
- [Runtime lookup and the Workspace](#runtime-lookup-and-the-workspace)
- [Separate scaling profiles](#separate-scaling-profiles)
- [Practical conclusion](#practical-conclusion)
- [How to repeat the check](#how-to-repeat-the-check)

<a id="що-вже-виміряно"></a>

## What has been measured

The initial compile-time slice was run on 2026-10-05 on the library baseline
`617d037a94e8761a6d70cdc45eafe97232a3c924`. In all included series the SHA-256 of the
**114 library source/header inputs** match. The complete generated
sources, compiler commands, logs, object/ELF sections and counters are kept by the
runner [compile_tables.py](../tests/core/scalability/compile_tables.py).

These initial numbers are kept as a historical baseline. Commit
`34cf1599614fe475b0823f7a0acfb6ee3aeff8f9` has the same committed library
inputs, and the new [RegistryRootTypes slice](#reducing-the-registry-roots) below
measures an already changed implementation on its working tree. The old rejections of
Field1024/Mixed256 do not describe the current sharded Model after this change.

49 profiles are included: 43 successful executions with 63,836 repeated assertions,
zero correctness failures and six separate compiler-budget rejections.
This is the number of checks executed in repeated profiles, not 63,836 different
scenarios. Every endpoint is checked: runtime routing, callback state,
canonical bytes, the completion of the Workspace lease and the shared TypeIds in the full Model.

The result of the initial slice: **splitting into small tables substantially reduced the compile
time and memory, but did not remove the recursive root collection in the full Model**.
The historical success of tables at 1024 Fields and the rejection of the Model at the same 1024 Fields are different
results that cannot be reduced to one statement "1024 endpoints supported".

<a id="умови-compile-time-перевірки"></a>

## Conditions of the compile-time check

| Parameter | Value |
| --- | --- |
| Host | x86-64 Linux in WSL, no execution on an MCU |
| GCC | Ubuntu GCC 13.3.0, `13.3.0-6ubuntu2~24.04.1` |
| Clang | Ubuntu Clang 18.1.3, `1ubuntu1`, with the host libstdc++ |
| Main flags | C++20, `-O2`, warnings as errors, function/data sections, linker section GC |
| Default budgets | No raising of the template depth, expression depth or constexpr budget |
| Reproduced default depth limits | GCC template900, Clang template1024; GCC constexpr evaluation512 |
| A separate diagnostic | GCC `-ftemplate-depth=2048`, only Field1024/shards32/full Model |
| Build bound | Up to 240 s per compile or link, up to 4096 MiB of address space per process |
| Memory metric | GNU `/usr/bin/time` maximum RSS; this is a quantity separate from the address-space cap |
| Timing metric | GNU time wall seconds for compiling one generated translation unit; the link is measured separately |
| Order | Sequential builds in an agreed window without other compiler runs |
| Statistics | One sample per profile; no median, no randomization and no claims about a small difference in time |
| Binding profile | One owner class, a separate stable owner instance per row, shared method targets |
| DTO profile | One exact `Payload { uint32_t, uint16_t, bool }`, canonical wire size 7 B |
| Registry | 12 builtins + one `Payload` = 13 unique types in every successful full Model |

`single` means one local table per active family. `shards32` means
distributing the same number of rows between local tables of up to 32 endpoints and joining them
into a catalog. **32 here is a measured profile, not a new library limit**.

For `Mixed N`, N Fields, N Commands and N Services are created: **3N
endpoints** in all. All three families use the same exact DTO.
Distinct-target specializations were checked only by a small smoke; the large
numbers given do not characterize thousands of different NTTP targets, DTOs or callback bodies.

An early Clang attempt, in which a private helper had C linkage and returned a C++ view,
was discarded as a harness error. The helper was fixed and the Clang profiles were repeated.
The early GCC Model profiles keep the C linkage of this helper; the later ones use C++ linkage.
This local difference of the generated programs is marked in the evidence, and their exact source
hashes are kept. The main GCC512 table-only rejection does not include the
helper at all, because it exists only in the full Model. The library's runtime source was not changed.

<a id="одна-велика-таблиця-та-кілька-каталогів"></a>

## One large table and several catalogs

The table of this section describes the initial unchanged library baseline;
the current default-budget sharded Model results are given in the
[new slice](#reducing-the-registry-roots).

The table gives **compile seconds / peak compiler RSS MiB**. PASS
includes the subsequent link and the correctness execution. An empty cell means
that the profile was not run; it means neither success nor rejection.

| Fields profile | GCC 13.3 | Clang 18.1 |
| --- | ---: | ---: |
| 32, single, tables | 1.14 s / 189.4 MiB — PASS | 1.06 s / 170.2 MiB — PASS |
| 128, single, tables | 1.64 s / 326.6 MiB — PASS | 1.58 s / 340.0 MiB — PASS |
| 128, shards32, tables | 0.99 s / 193.1 MiB — PASS | 0.96 s / 172.8 MiB — PASS |
| 256, single, tables | 6.00 s / 756.2 MiB — PASS | 4.39 s / 1107.3 MiB — PASS |
| 256, shards32, tables | 1.12 s / 197.7 MiB — PASS | 0.91 s / 174.2 MiB — PASS |
| 256, single, full Model | 6.20 s / 764.5 MiB — PASS | 4.53 s / 1117.7 MiB — PASS |
| 256, shards32, full Model | 1.24 s / 208.1 MiB — PASS | 1.00 s / 189.8 MiB — PASS |
| 512, single, tables | 64.45 s / 3271.9 MiB — constexpr budget | Not run |
| 512, single, full Model | 63.79 s / 3272.1 MiB — constexpr budget | Not run |
| 512, shards32, tables | 1.40 s / 207.0 MiB — PASS | 0.99 s / 181.5 MiB — PASS |
| 512, shards32, full Model | 1.52 s / 228.6 MiB — PASS | 1.09 s / 227.9 MiB — PASS |
| 1024, shards32, tables | 1.55 s / 229.2 MiB — PASS | 1.06 s / 200.3 MiB — PASS |
| 1024, shards32, full Model | 1.37 s / 261.2 MiB — template depth | 1.39 s / 360.5 MiB — template depth |
| 1024, shards32, full Model, depth2048 | 1.45 s / 290.7 MiB — PASS | Not run |

In [FieldTable](../lib/telemetry/field/FieldTable.hpp),
[CommandTable](../lib/telemetry/command/CommandTable.hpp) and
[ServiceTable](../lib/telemetry/service/ServiceTable.hpp) the definitions are kept
in a `std::tuple<Definitions...>`. Building the rows expands `std::get<I>` for every
position. Even when the exact Definition types repeat, a large tuple
remains a large compile-time construction.

These measurements agree with the cost of tuple construction/access. They do not
establish a universal asymptotic formula for seconds or RSS: the result is
affected by the standard library implementation, the compiler's evaluator and the profile.
GCC512 was rejected because of the default **constexpr evaluation depth 512**, not because of
`maxTypeCount`, the 16-bit position or an insufficient runtime Workspace.

The log literally says `constexpr evaluation depth exceeds maximum of 512`, with a
recommendation of `-fconstexpr-depth=`. This is the call depth of the constexpr evaluator;
the diagnostic does not report an exhaustion of the constexpr operation count.
Raising only the template depth does not change this separate evaluation limit.
Other compiler options or a new storage implementation need their own
measurement. The heavy 512 single profile was not repeated on Clang and was not continued
to 1024 single after the cost was already established; there is no blanket conclusion about its
Clang result.

<a id="repeated-roots-та-унікальні-типи"></a>

## Repeated roots and unique types

The number of positional root occurrences in the unchanged public `RootTypes`:

```text
R = FieldCount + CommandCount + 2 × ServiceCount
```

A Field adds a Value, a Command a Request, a Service a Request and then a Response for
each row, that is, two roots per Service even with the same exact types. Void
is also a root occurrence, although its builtin TypeId already exists. Root occurrences
and unique types are different counters.

In [Registry.hpp](../lib/telemetry/type/Registry.hpp) a repeated exact type does not
get a second descriptor and its dependencies are not collected again.
At the initial baseline `CollectRoots` walked every root
occurrence recursively, and the Model and the catalogs joined the full root lists of the local tables.
Then splitting the tables did not reduce the R of the full Model. The current implementation passes the
Model the reduced `RegistryRootTypes`; the [new slice](#reducing-the-registry-roots)
separates the positional R from the actual registry input.

| Full Model, shards32 | Endpoints in all | R | Unique types | GCC seconds / RSS MiB | Clang seconds / RSS MiB |
| --- | ---: | ---: | ---: | ---: | ---: |
| Command128 | 128 | 128 | 13 | 1.09 / 196.7 — PASS | 0.85 / 176.5 — PASS |
| Service128 | 128 | 256 | 13 | 1.15 / 202.1 — PASS | 0.94 / 187.5 — PASS |
| Mixed32 | 96 | 128 | 13 | 1.19 / 234.4 — PASS | 1.10 / 206.2 — PASS |
| Mixed128 | 384 | 512 | 13 | 1.28 / 259.0 — PASS | 1.41 / 251.6 — PASS |
| Mixed256 | 768 | 1024 | 13 | 1.18 / 277.6 — depth rejection | 1.55 / 372.1 — depth rejection |
| Field1024 | 1024 | 1024 | 13 | 1.37 / 261.2 — depth rejection | 1.39 / 360.5 — depth rejection |

This is a historical reproduced counterexample to the assumption that "500-2000 endpoints are fine"
has already been proved by O(1) runtime lookup and metadata deduplication alone. Mixed768
endpoints in these default builds did not build the full Model, although it had only 13 types
and all the local tables were small. At the same time a separate GCC depth2048 diagnostic
built the Field1024 Model. This proves the dependence on the compiler budget in the concrete
form of the root collection; it does not prove the automatic suitability of any
2000-endpoint application or toolchain.

<a id="скорочення-registry-roots"></a>

## Reducing the registry roots

The current implementation adds `RegistryRootTypes` to the local tables and the family
catalogs. The public `RootTypes` keeps the positions, the order and the repetitions: one
Value per Field, one Request per Command, a Request then a Response per
Service. `RegistryRootTypes` normalizes cv/ref and keeps the first occurrence of an exact
C++ type. Two different structs with the same wire shape stay different types.

A family catalog joins the already reduced local-table roots and reduces them again.
The Model concatenates the Field, Command and Service `RegistryRootTypes` in exactly this
order; **it makes no global unique union across the families**.
Catalog-like adapters with the old `RootTypes` are supported through a fallback.
A direct `TypeRegistry<Roots...>` keeps the previous `CollectRoots` recursion and the
dependency-first ordering. For the shared-Payload Field2048 the positional R stays
2048, but the registry input has one root; Mixed256 has R = 1024 and three roots in the
Model input, one per family. The registry itself has the same 13 exact types.

`detail::UniqueFirst<TypeList<...>>::type` processes blocks of 32 roots and
checks membership through normalized type markers. The approximate recursion
depth is N/32 + 32, not N. This is not a logarithmic algorithm and not an unbounded
capacity: distinct roots, large tuples, many groups and other compiler
budgets still have their own cost. 32 is the internal granularity of the work,
not a new API limit or a runtime buffer size.

Before is the raw Git archive `34cf159`; after is the uncommitted implementation on
this same HEAD with eight changed library headers. All 526 baseline
payloads were checked against the Git blobs. For the library identity only the
CRLF was normalized to LF: the Windows worktree and the raw archive have different exact byte hashes,
so the original hashes are kept in every report. The same
archived generators/runners were used, and the source hashes for the corresponding C++ profiles
match before/after. The old [results.json](../tests/core/scalability/results.json)
is kept; the new [root_dedup_results.json](../tests/core/scalability/root_dedup_results.json)
holds the commands, the compiler/input hashes, the generated source sizes, the time/RSS,
the sections and the hashes of the five final parity reports.

WSL GCC 13.3 and Clang 18.1.3, C++20/O2, shards32, shared targets, one exact
Payload. Default template/expression/constexpr budgets, 240 s and a 4096 MiB
address-space cap. The builds are sequential in an agreed CPU window; the numbers are one
sample, not a portable speed guarantee. RSS is given in MiB.

| Full Model | GCC before → after, s / RSS | Clang before → after, s / RSS |
| --- | --- | --- |
| Field512 | PASS 1.40 / 227.3 → PASS 1.20 / 213.1 | PASS 1.35 / 226.8 → PASS 1.07 / 184.5 |
| Field1024 | depth rejection 1.31 / 261.2 → PASS 1.26 / 236.0 | depth rejection 1.43 / 360.3 → PASS 1.23 / 204.4 |
| Field2048 | depth rejection 1.56 / 382.9 → PASS 1.47 / 294.1 | depth rejection 2.56 / 731.2 → PASS 1.54 / 269.1 |
| Mixed256, 768 endpoints | depth rejection 1.45 / 277.4 → PASS 1.34 / 255.6 | depth rejection 1.50 / 372.0 → PASS 1.35 / 216.2 |

Baseline2048 was actually compiled after 1024 with
`--no-skip-after-compiler-limit`; this is an attempted rejection, not a skipped profile.
All eight after profiles executed 59,432 conditions, failures0: every row,
callback state, canonical payload, TypeId and Workspace was checked. The improvement in
default-budget acceptance is proved for this shared/sharded profile; it
does not mean acceptance of arbitrary 2048 distinct DTOs or of a large single tuple.

In Field512 the linked section totals match before/after: GCC `.text` 1800 B and
`.rodata` 5810 B; Clang `.text` 1513 B and `.rodata` 5808 B. The `.data`/`.bss`
totals of this profile also did not change. This is a comparison of the sections of a concrete
host fixture, not a promise of whole-ELF identity or of the firmware size.

A separate distinct128/model control has no repeated-root gain. It includes
codec/descriptor work, 128 different DTOs and 143 exact types. All four builds
and executions passed with the default flags:

| Distinct128 full Model | Before, s / RSS MiB | After, s / RSS MiB |
| --- | ---: | ---: |
| GCC 13.3 | 8.55 / 1062.1 | 9.16 / 1070.3 |
| Clang 18.1.3 | 8.07 / 1022.2 | 8.38 / 1030.9 |

The additional uniqueness work is visible in these single trials; no speed is
promised for a distinct-root application. A direct TypeRegistry optimization
is not part of this slice.

The five final canonical parity runs (before/after GCC and Clang, and also
after Clang ASan/UBSan) each executed 4995 checks, 680 value-read cases.
The fixture has 8 Fields, 6 Commands, 7 Services and 19 types. In all five the
same descriptor1566 B, values67 B, type-ids236 B and the fingerprint
`724a6d8d17a90361`; the hashes of every payload and executable are kept in the new JSON.
This is evidence of canonical parity of the checked schemas and operations; this slice
does not measure hardware execution.

The offline CubeIDE ARM GCC 14.3.1 qualification passed the existing registry,
endpoints, Model and freeze suites on O2/Os/Og. A comparison of archive34cf159 with the
current implementation confirmed exact bytes for 99 named native `.text`
sections and three endpoint-layout sections. The separate compiler `.su` frames of
a large Field `readOne`, Field `writeOne` and Command `invokeOne`:
O2 24/12/12 B, Os 24/16/16 B,
Og 80/72/72 B. These are individual frames, not a total call-chain watermark.
The summary hash, the selected section hashes and the layout bytes are kept in the new JSON.
This is object-code/layout evidence; whole-ELF identity, board execution or MCU
cycles are not established.

Separately all 12 H7S qualification images were rebuilt through the existing runners
without `--run`, with CubeIDE GCC 14.3.1 and the saved Cube scaffolds. The raw firmware
binaries matched the measured images byte for byte. The current source hashes and the
full artifact verification are recorded in the
[offline equivalence record](../tests/resources/evidence/README.md).
The old hardware receipts were not changed; this is a link of the new source with the same
12 images, not a new execution on a board or a measurement of the Field2048/Mixed256 cycles.
The ELF symbol/debug bytes are not part of the claim of identity of the firmware bytes.

A focused host qualification also passed seven suites with coherent library
inputs: registry/Model on GCC; endpoints/descriptor on GCC with null checks;
endpoints/resources/freeze on Clang ASan/UBSan. The new JSON keeps the labels,
flags and summary hash of these correctness gates; their diagnostic durations are not
added to the comparative compile-time tables.

## Host ELF sections

These are the sections of the **host correctness application**, not an estimate of the library code alone.
They include the generated checks, owner instances, names, runtime rows,
type metadata and parts of the host C runtime. The `.data` below joins `.data` and
`.data.*`, in particular `.data.rel.ro`; RELRO is read-only after the ELF relocation.
These numbers must not be carried over as MCU Flash/RAM or as live heap consumption.

| GCC full Model | `.text`, B | `.rodata`, B | `.data*`, B | `.bss*`, B |
| --- | ---: | ---: | ---: | ---: |
| Field32 single | 1480 | 530 | 3496 | 416 |
| Field256 single | 1480 | 3890 | 21416 | 3104 |
| Field512 shards32 | 1800 | 5810 | 42792 | 6176 |
| Field1024 shards32, depth2048 | 1800 | 11442 | 84648 | 12320 |
| Mixed128 shards32, 384 endpoints | 3736 | 5298 | 25160 | 1568 |

The full report also contains the object sections and all the separate ELF section names.
Do not divide the `.text` or `.bss` of this executable by the endpoints and declare the
resulting number a universal cost of an endpoint: shared targets reduce the
number of different thunks, and `Mixed` uses shared owner instances.

For the verified 32-bit ARM layout the runtime entries have these sizes:

| Runtime row | `sizeof`, B | What this quantity does not include |
| --- | ---: | --- |
| `FieldEntry` | **32** | Definitions/binding storage, names, catalogs, types, generated code |
| `CommandEntry` | 20 | The same and the application Request/state |
| `ServiceEntry` | 24 | The same and the application Request/Response/state |

So the earlier approximate estimate `FieldEntry ≈ 28 B` is not valid for the current
layout. An array of 1000 ARM `FieldEntry` takes 32,000 B for the rows alone, not the whole Flash.
This also does not mean `alignas(32)`: the size of a row and its alignment are different facts.
These ABI/layout quantities are not by themselves a new hardware throughput measurement.

## What a large device costs the compiler

Measured on 1 January 2027, after 1.5.0: a Model, its `constexpr Descriptor` and the packed bytes in one file, twenty Fields in
a group, GCC 13.3 at `-Os`. Seconds of the processor, the least of several runs on a computer that did other work too, so
take them for a scale; including the SDK's headers alone is 0.5 s and 160 MB of each.

| Fields | 50 | 200 | 1,000 | memory at 1,000 |
| --- | ---: | ---: | ---: | ---: |
| variables: `ts::field("Gain", gain)` | 0.9 | 0.9 | 2.8 | 450 MB |
| the same with `range()`, `unit()`, `defaultValue()` and `step()` | 0.9 | 1.6 | 3.4 | 490 MB |
| arrays of 16 numbers with a unit | 0.7 | 0.9 | 2.9 | 500 MB |
| structs, each type used by ten Fields | 1.0 | 2.2 | 11 | 1,340 MB |
| a getter for each: `ts::field<&gain>("Gain")` | 1.0 | 2.3 | 17 | 1,380 MB |
| a getter for each, and a unit | 0.9 | 2.3 | 20 | 1,540 MB |

- **Variables grow straight:** 3 ms and 0.3 MB for each. Fields of one type share what the compiler makes of them.
- **Each struct type takes about 0.1 s and 9 MB**, here of four members with limits; more Fields of it take next to nothing.
- **A getter for each Field makes a type of each Field:** about 9 ms and 1.2 MB at first. From 500 on it grows faster than straight,
  since names in the compiler hold the type of the whole Model. Up to 1.5.0 one unit anywhere gave each Field such a name,
  and the last row took 131 s; [symbol_names.py](../tests/core/scalability/symbol_names.py) holds that it does not.
- **Groups of 20 to 60** are best: with 250 in a group, 1,000 Fields with a getter and a unit for each took four to seven times as
  long as with 20, and 4.3 GB of memory where those take 1.5 to 1.8.
- **The compiler's own limit comes first.** With groups of 20 Clang stops a `constexpr Descriptor` at about 300 to 400 Fields, and already
  between 200 and 300 with groups of 100; GCC stops at about 1,200 to 1,700, and a few hundred sooner in large groups. They say
  "constexpr variable must be initialized by a constant expression" or "operation count exceeds limit". Nothing is wrong with the device then: give that one file `-fconstexpr-steps=100000000` (Clang) or
  `-fconstexpr-ops-limit=1000000000` (GCC).

Every file that includes the Model pays for its part of this. Make the Descriptor in one `.cpp`, and give a file that names no path
of the device a `ModelView`.

<a id="межі-library-contract-і-компілятора"></a>

## Limits of the library contract and of the compiler

The [Limits](../lib/telemetry/type/Traits.hpp) set the acceptance ceilings;
[Id.hpp](../lib/telemetry/core/Id.hpp) the packed-ID position capacity. They do not
increase the compiler's resources or the physical memory of the device.

| Limit | Value | Its meaning |
| --- | ---: | --- |
| `maxTypeCount` | 4096 | Unique descriptors including builtins; not the number of root occurrences |
| `maxTypeDepth` | 32 | Structural nesting; not the C++ template instantiation depth |
| `maxEndpointCountTotal` | 65536 | The acceptance ceiling of the structural model; not the default-compiler capacity |
| `maxCatalogCountTotal` | 65536 | The acceptance ceiling of the model's catalogs |
| Local/group position capacity | 65536 each | The 16-bit component of the packed ID, positions 0…65535 |
| `maxDescriptorBytes` | 4 MiB | The maximum canonical descriptor extent; not a guaranteed Flash budget |
| `maxValueWireBytes` | 1 MiB | The maximum payload extent; not the available stack or Workspace |
| `maxStructMembers` | 256 | The normalized shape ceiling; the current pinned C++20 PFR backend has a separate limit of 200 |

Separately there exist the compiler template depth, expression nesting, constexpr
operation/step budgets, compile time, compiler memory, linker memory and
the physical Flash/RAM/cache budgets. A compiler-budget rejection in the tables above
does not rewrite the acceptance contract into "at most 256 endpoints".
The acceptance ceiling and the default-toolchain build capacity need different
checks and different wording.

<a id="як-організувати-великий-застосунок"></a>

## How to organize a large application

1. **Divide the local tables by modules and tasks.** Meter, motor,
   calibration and diagnostics naturally have their own table declarations and
   local position enums. Shards32 is a useful measured starting point;
   for another size, heterogeneous targets or DTOs make your own profile.
   Do not change the positional order unnoticed: it determines the packed ID.
2. **Reuse the exact DTO where the contract really is one.**
   One `Config` in a Field, a Command and a Service has one TypeId in the Model.
   Two different C++ structs with the same members are not one exact type.
   A shared DTO reduces the structural metadata and the current `RegistryRootTypes`.
   The positional `RootTypes` keeps all the rows; distinct DTOs do not get such a
   repeated-root gain. The [before/after measurement](#reducing-the-registry-roots)
   separately shows the acceptance and the additional distinct-root compile work.
3. **Do not include the full application schema in every consumer.** Assemble the
   concrete tables/catalogs/Model in a composition translation unit or a small
   group of composition units. The transport/UI/business consumers get a narrow
   application facade or a `ModelView`, not a header with thousands of `inline constexpr`
   definitions. A header with the DTOs and IDs may be shared without the full Model.
   [Device integration](../examples/device_integration/README.md) shows such a
   boundary; the concrete named header definitions are needed where compile-time typed
   access is really necessary, not by all runtime consumers.
4. **Have one composition point for the shared registry.** Distributing the tables
   over modules keeps a single Model/TypeRegistry. Creating separate Models only
   to get around a compile limit changes the discovery and the TypeId domains and needs
   a separate application/protocol decision; it is not a transparent optimization.
5. **Reuse named visitor types.** Different lambda expressions
   create different C++ types, even if their bodies are the same. `visit()`
   specializes the dispatch for a concrete visitor type. One reusable named
   visitor allows the specialization to be reused; pass the runtime context and
   the parameters in its instance. A quantitative ARM comparison is given
   below; the saving depends on the distinct targets and the compiler's optimization.
6. **Choose the access by the information at the call site.** A known local position
   or packed ID is the typed API. A runtime ID with a known needed value type is
   `readAs`/`writeAs` under the corresponding contract. Canonical wire bytes are the encoded
   indexes/adapter. Generic typed dispatch is `visit`; do not add it merely
   to repeat an already ready encoded operation.
7. **Record the build/code-size evidence for your own project.** The flags, compiler
   version, source hashes, layout, targets, DTO mix, sections and memory limits
   matter more than an abstract number of endpoints. If you change the compiler budgets,
   say so explicitly and check the bounded compile memory/time.

The organization scheme:

```mermaid
flowchart TD
    A[Shared application DTOs and IDs] --> B[Module-local declarations]
    B --> C[Composition TU: catalogs and one Model]
    C --> D[Typed module operations]
    C --> E[Runtime application facade / ModelView]
    E --> F[Business and transport consumers]
    C --> G[Descriptor / Values providers]
    G --> F
```

A schema header in all consumers increases the compile work regardless of
whether the linker later removes the repeated definitions. Header guards are not a cache of
template instantiations between different translation units. The quantitative fan-out
effect for this baseline has its own check below.

<a id="runtime-lookup-і-workspace"></a>

## Runtime lookup and the Workspace

The runtime index splits the packed u32 ID into `group = id >> 16` and
`entry = id & 0xffff`, checks the bounds and uses
`catalogs[group].entries[entry]`. This is **O(1) positional routing** without a linear
name search and without a walk of the TypeRegistry. The catalogs stay two-level;
they are not turned into one flat endpoint array merely for the lookup.

This estimate applies to selecting one endpoint. `forEach`, the full descriptor,
the Values stream and the codec for an array pay for the corresponding volume of traversal or
payload. The runtime `model.maxScratch()` also walks the rows if it is not
computed beforehand or in a constexpr context; this is not part of the indexed lookup.

O(1) does not mean the same number of nanoseconds or cycles for 32 and 4096 rows.
The locality, memory placement, cache state, callback/codec work
and code size may change. The separate host runtime profile below measures the indexes; it does not
allow extrapolating the earlier H7S cycles to a new large executable.

For the same payload types, storage policy and order of calls the required
Workspace capacity depends on the largest simultaneously live operation,
the alignment and the nesting, not directly on the number of endpoints.
`model.maxScratch()` estimates one encoded operation on a fresh Workspace.
Concurrent or nested calls need separate Workspaces, a total lifetime
budget or an external serialization. The application state/owner instances,
the transport buffers and the session storage are separate RAM costs.

<a id="окремі-профілі-масштабування"></a>

## Separate scaling profiles

These profiles separate the number of exact types, the consumer dependencies,
the resource representation and the visitor specialization from the repeated-DTO tables.
Their populations and counting rules differ; do not add all the
assertions into one imaginary number of different scenarios.

<a id="unique-types-і-structural-complexity"></a>

### Unique types and structural complexity

The numbers of this subsection belong to the initial baseline. The Shared1024 rejection
in the direct-registry profile remains its own result: the new change
does not optimize the direct `TypeRegistry<Roots...>`. The current Model profiles and the
distinct128 before/after control are given in the [new slice](#reducing-the-registry-roots).

[compile_types.py](../tests/core/scalability/compile_types.py) compares N repetitions of
one `Dto<0>` and N different `Dto<I>`. Every DTO has the same shape, a shared
enum, a nested `Common`, an array and two occurrences of the same `Common`. The native
size is 28 B, the canonical wire size 23 B. The shared registry has 16 exact types;
the distinct registry `N + 15`. The same layout does not make `Dto<0>` and `Dto<1>`
one C++ type.

| Registry profile | GCC 13.3, s / RSS MiB | Clang 18.1, s / RSS MiB |
| --- | ---: | ---: |
| Shared 512 roots, 16 types | 1.30 / 189 — PASS | about 1.0 / 203 — PASS |
| Distinct 32 DTO | 1.57 / 266 — PASS | See the retained summary |
| Distinct 128 DTO | 4.02 / 765 — PASS | 5.60 / 721 — PASS |
| Distinct 256 DTO | 12.64 / 2160 — PASS | Default expression nesting limit 256 |
| Distinct 512 DTO | 21.31 / 4066 — test address-space limit | Default expression nesting limit 256 |
| Distinct 256 DTO, explicit Clang bracket depth1024 | Not run | 16.30 / 2927 — PASS |
| Shared 1024 roots, 16 types | Default template depth900 | Not run in this profile |

4 GiB is the **address-space limit of the test process**, not a proved physical
shortage of the computer's memory or an impossibility of compiling with another budget.
Distinguish it from the measured maximum RSS. The Clang override is given explicitly:
`--compiler-extra-flag=-fbracket-depth=1024`; the runner does not raise the budgets itself.

Registry-only and full Model are different builds. The full Model additionally forms
the FieldTable, the codec thunks, the constexpr descriptor/fingerprint and the packed bytes.
This fixture uses a separate free-function target specialization per row,
unlike the shared method targets in `compile_tables.py`.

| Full Model | GCC 13.3, s / RSS MiB | Clang 18.1, s / RSS MiB |
| --- | ---: | ---: |
| Shared 128 DTO roots | 4.17 / 424 — PASS | 3.04 / 400 — PASS |
| Distinct 128 DTO | 8.86 / 1062 — PASS | 8.86 / 1023 — PASS |
| Shared 256 DTO roots | 16.81 / 1004 — PASS | 8.48 / 1253 — PASS |
| Distinct 256 DTO | 47.48 / 3064 — PASS | 10.97 / 1567 — expression-depth rejection |

The stored metadata grows linearly in this profile. The shared registry wire records
take 504 B regardless of N. Distinct is `428 + 76N` B; every new DTO
adds 160 B of host relocated constant storage and 24 B of names. The full descriptor:
shared `601 + 35N` B, distinct `525 + 111N` B. These are exact fixture formulas,
not a universal cost of an arbitrary C++ DTO. Wire bytes are not identical to Flash.

In [Registry.hpp](../lib/telemetry/type/Registry.hpp) membership is checked
against the accumulated list of types, and the positional type lookup is also recursive.
The compile work therefore depends on R, U and the dependency/member edges; the linearity of the emitted
metadata alone does not prove a linear compile time.

Separate boundary probes checked the structural depth 32/33, the array length
65536/+1, the wire payload 1 MiB/+1, the expanded-node count 262144/+1 and the tight
DescriptorProfile type/byte ceilings. Of 14 intended controls 13 gave the
expected result. **A positive aggregate with 256 members was rejected**:
the pinned Boost.PFR C++20 `core17_generated.hpp` has a decomposition only up to 200.
This is not a compiler budget: GCC and Clang accepted a separate aggregate200 and rejected
aggregate201. The normalized `Limits::maxStructMembers == 256` was left unchanged.
The current practical way is several nested DTOs with no more than 200 direct
members in each. Supporting 201-256 needs a separate backend slice;
this check did not change the vendor tree, the API, the wire or the frozen contract.

<a id="module-fan-out-та-incremental-builds"></a>

### Module fan-out and incremental builds

The [modular fixture](../tests/core/scalability/modular/README.md) has three independent
`.cpp` modules, one Field/Command/Service in each, one Model,
17 exact types and two transport-owned peers. Every consumer runs the same
encoded checks; the typed mode also specializes the native calls. The module headers
are needed by the composition point, the runtime consumers do not include them.

GCC 13.3, Linux, 12 consumers, a sequential build, one timing sample:

| Event | Full typed schema header | Runtime facade |
| --- | ---: | ---: |
| Full build | 26.146 s | 24.437 s |
| A comment edit in ModuleA.cpp | 1 TU, 1.271 s | 1 TU, 1.261 s |
| A comment edit in ModuleA.hpp | 14 TU, of them 12 consumers; 17.013 s | 2 TU, 0 consumers; 2.710 s |
| Dependencies of one consumer | 83 | 76 |
| Preprocessed bytes of one consumer | 3 577 528 | 3 570 210 |

Close full-build durations do not prove a stable percentage gain.
Instead the dependency fan-out was established directly from the compiler depfiles:
a change of the private schema does not rebuild the runtime consumers. The three modules and nine
endpoints are unchanged; this is a test of the **number of consumers**, not of the Model's capacity.
The large common library headers remain, so the reduction of the preprocessed bytes
here is only about 0.2%, not an order of magnitude.

The host GCC/Clang and Windows MinGW smoke confirmed access to all nine
endpoints, one retained registry, the absence of allocation in the checked
operations, the Bind/Exchange of two peers, the refusal of a third and an independent reset.
This is not evidence about the OS transport or a C runtime startup without allocations. The synchronization
of the application state stays external.

The timing series keeps an early fixture with an extra wrapper for the first metadata
query. In the final fixture the wrapper was removed: `fingerprint()` itself obtains the
cached descriptor, without a separate `init()` or a new lifecycle state.
The old timing hashes were not replaced by the hashes of the final fixture; its additional
smoke is given in the evidence. A real change of a DTO may change the fingerprint/payload,
even when the runtime consumer needs no rebuild.

<a id="descriptor-values-і-resource-read"></a>

### Descriptor, Values and the resource READ

[Resources.cpp](../tests/core/scalability/Resources.cpp) builds a real typed
FieldTable/Model with a repeated `u32`, 12 builtin types, a constexpr descriptor
and packed bytes. A separate runtime descriptor is constructed through an opaque factory,
so that the measurement does not collapse into a compile-time constant. Host GCC 13.3, O2:

| Fields | Local table bytes | Descriptor object / index bytes | Descriptor wire bytes | Values object / wire bytes | Required Workspace |
| --- | ---: | ---: | ---: | ---: | ---: |
| 32 | 2304 | 736 / 564 | 1341 | 320 / 184 | 0 |
| 128 | 9216 | 1888 / 1716 | 4221 | 1088 / 664 | 0 |

These are x86-64 native sizes, not a Cortex-M layout. The index storage grows with N;
a constexpr named instance may be placed in read-only storage, while a
runtime-constructed instance has its storage in RAM. The computed descriptor wire
extent does not oblige a streaming provider to have one more materialized binary
blob of the same size in Flash. The packed variant deliberately has this blob.

The median of nine host samples; the READ is twenty complete streams per sample.
All values in this fixture are local, so the Workspace is empty.

| Fields | Runtime constructor, µs | Streaming READ128 / READ512, µs | Packed READ128, µs | Values READ128, µs |
| --- | ---: | ---: | ---: | ---: |
| 32 | 2.480 | 1.201 / 1.065 | 0.075 | 0.066 |
| 128 | 11.773 | 3.824 / 2.786 | 0.212 | 0.260 |

The times include the loop and the cursor/status handling, the data are warm; this is **not MCU
throughput**. An empty GNU/Clang asm memory input keeps the produced bytes
materialized, so that the compiler does not remove an unused packed copy. The early
timings without this control were discarded and are not in the table.

Release and Clang ASan/UBSan each executed 187/571 checks for 32/128 Fields:
the full descriptor and the reconstructed chunks128/512 equal the packed
representation byte for byte, all Values payloads are correct. The metadata does not call getters;
a short token buffer and an invalid cursor do not sample a value; a direct resume
samples only the needed row; a full chunked Values stream samples every
getter once. The Leases end. The executable SHA-256 is in the summary.

The descriptor duplicate-name validation uses a heapsort and an adjacent scan:
this is O(N log N) comparisons, with the additional cost of comparing UTF-8 byte strings.
A full descriptor/Values stream pays for its volume, while a direct cursor resume
uses the stored index. A separate generic
[FileSystem constructor](../lib/resource/FileSystem.hpp) checks duplicate
paths with nested loops: O(F²) for F files. This is a conclusion from the code of the cold
construction path, not a new timing on thousands of files; `read(index, ...)`
remains an indexed operation. For arbitrarily large file lists or metadata
profiles your own measurement is needed, not an extrapolation of these 32/128 rows.

<a id="visitors-target-diversity-та-runtime-routing"></a>

### Visitors, target diversity and runtime routing

[Runtime.cpp](../tests/core/scalability/Runtime.cpp) checks 32/128/1024/16384/65536
rows **in a separate family index**, with catalogs of 256 rows. The real factory
thunks are copied into caller-owned arrays with the correct context binding.
This is not a typed Model of 65536 definitions and not a descriptor of 196608 endpoints.
The fixture vectors are allocated before the timed library calls.

GCC O2/Os and Clang ASan/UBSan each executed **581758 conditions**: every row
is correctly found, read, written, runs the Command/Service,
keeps the exact endpoint statuses and lengths; invalid IDs are rejected, local
operations do not take the Workspace. 50 timing profiles on the release executable:
five populations × fixed/spread ID × five operations.

GCC 13.3 O2, the median of five samples of 200000 calls, the spread-ID profile:

| Rows per index | find, ns | read, ns | write, ns | Command, ns | Service, ns |
| --- | ---: | ---: | ---: | ---: | ---: |
| 32 | 1.284 | 2.306 | 2.238 | 1.941 | 2.865 |
| 65536 | 1.289 | 5.236 | 3.871 | 3.619 | 5.447 |

The timed loop includes the ID generator, the operation call and the checksum; these are not separate
CPU instruction timings. Find did not get a linear scan as N grows, while the callback
operations changed the locality and the latency. The cache explanation is consistent with the access
to the owners, but hardware cache counters were not measured here. The fixed-ID samples
and all the intermediate N are kept in the evidence. Sanitized times are not compared.

CubeIDE ARM GCC 14.3.1 O2/Os/Og compiled an ABI/layout probe. `Catalog` is 12 B,
`ModelView` 60 B, the Values token index 8 B, the descriptor segment 12 B;
the runtime row sizes are given above. The O2 compiler frames: `find` 0 B,
the `readEncoded` wrapper 32 B. This is one dynamic function for all N, not
a specialization on the number of rows. `.su` gives individual frames, not a full call chain.

The visitor profile: the final Linux GCC O2 executed all 14 combinations of 128/256
distinct targets × 0/1/2/4/8 lambdas or a reusable named visitor4/8; 10780
repeated conditions, failures0. MinGW 13.1 accepted all seven 128-row profiles
and five 256-row lambda profiles, but the 256-row named4 variant hit a PE
assembler string-table overflow with very long section names. This is a separate
toolchain limit; it was not hidden by compiler flags or by a change of the library.

All 28 CubeIDE ARM GCC 14.3.1 O2/Os profiles compiled. `.text`, B:

| Visitor configuration | 128 targets, O2 / Os | 256 targets, O2 / Os |
| --- | ---: | ---: |
| 0: encoded baseline | 3564 / 2088 | 7144 / 4136 |
| 1 lambda type | 5568 / 3988 | 11200 / 8084 |
| 2 lambda types | 7656 / 5976 | 15336 / 12120 |
| 4 lambda types | 11816 / 9936 | 23592 / 20176 |
| 8 lambda types | 20148 / 17848 | 40116 / 36280 |
| 4 call sites, one named visitor type | 5952 / 4280 | 12096 / 8632 |
| 8 call sites, one named visitor type | 6056 / 4312 | 12200 / 8664 |

For 256 targets `.rodata` grows from 11546 B of the encoded baseline to 19712 B with
eight lambda types; named8 is 12544 B O2 / 12570 B Os. The owner state `.bss`
stays 1024 B, `.data` is 0 in these objects. The maximum individual `.su` frame
for the 256 encoded baseline is 48/40 B O2/Os, lambda8 24/32 B, named8 24/24 B.
This is not a sum of frame sizes and not a proved full stack watermark.

Object sections are not linked firmware totals: section GC/LTO may change the
composition of the retained code. Named reuse here explicitly reduced the specialization growth,
but does not promise exactly the same factor for another visitor body or target mix.
A new hardware session was not run in this pass.

<a id="практичний-висновок"></a>

## Practical conclusion

Runtime positional routing suits large catalogs: the number of rows does not
add a linear lookup. However the **default-toolchain capacity for arbitrary thousands of
typed endpoints is not confirmed**. Reproduced were the limitation of a large tuple,
the historical repeated-root recursion, the unique-type expression depth/memory, the pinned PFR and
the MinGW section-name storage. They arise much earlier than the formal ceilings
in the concrete profiles and are not cured by a larger Workspace.

For an application start with module-local tables, shared exact DTOs, one
composition point and a runtime facade for consumers that do not need native typed
access. Measure your own endpoint/type/visitor mix on the firmware's compiler.
The current `RegistryRootTypes` already reduces the repeated-root input and in the default
profiles proved Field2048/Mixed256. Large single tuples, arbitrary distinct
roots and the direct TypeRegistry recursion remain separate limits; this change
does not create a universal capacity. The details of the acceptance, the compile-cost control
and the canonical parity are given in the [new slice](#reducing-the-registry-roots).

<a id="як-повторити-перевірку"></a>

## How to repeat the check

The runner needs Linux/WSL, a C++20 compiler, GNU `time` and `size`.
`--build-dir` must be outside the repository: the generated sources,
objects, images, `.metrics`, logs and `summary.json` stay there. It does not change the library code.
For timing comparisons run one compiler series at a time.

```sh
python3 tests/core/scalability/compile_tables.py \
  --build-dir /tmp/telemetry-scale-gcc \
  --cxx g++ --rows 32 128 256 \
  --families field --layouts single sharded --stages tables model \
  --isolation-note "One coordinated compiler run; no concurrent builds"

python3 tests/core/scalability/compile_tables.py \
  --build-dir /tmp/telemetry-scale-clang-sharded \
  --cxx clang++-18 --rows 512 1024 \
  --families field --layouts sharded --stages tables model
```

The default bounds are 240 s and 4096 MiB of address space. The already known compiler-budget
rejections need not be repeated many times on larger homogeneous profiles.
The runner marks a skipped larger profile as **not run**, not as a new rejection.
`--generate-only` creates the profiles without compiling; `--targets distinct`
generates separate target specializations and has a price of its own.

For validation/CI add `--require-pass`: any attempted profile, or one skipped
after a compiler limit, with a status other than PASS ends the runner
with exit code 1. An ordinary exploratory run keeps the known compiler-budget
rejections as a research result; unexpected compilation/link failures
and correctness failures always give a nonzero exit. `generated-only` is not
counted as an execution failure and is not evidence of a successful compilation.

The historical explicit diagnostic that passed on the initial baseline:

```sh
python3 tests/core/scalability/compile_tables.py \
  --build-dir /tmp/telemetry-scale-gcc-depth2048 \
  --cxx g++ --rows 1024 --families field \
  --layouts sharded --stages model --template-depth 2048
```

The full local evidence of this pass is placed outside the checkout in
`C:/Users/admin/Documents/telemetry-validation/20261005-scalability/`:
`compile-tables/aggregate.json`, the type/runtime/resource/visitor/modular summaries
and the directories of each series. The exact commands,
the generated source hashes and the section breakdown let one tell a successful
default profile, an explicit compiler override, a harness smoke and a discarded attempt apart.
The later driver-only option `--require-pass` does not change the generated C++ program,
but does change the SHA of the runner. In the retained summaries the hash of the driver version
with which exactly those measurements were obtained stays; it was not replaced by the hash of the new validation policy.

The [published measured data](../tests/core/scalability/results.json) keeps the baseline,
114 production input hashes, the hashes of the source reports, compact profile metrics,
executable hashes and the labels of the earlier/final modular fixture. This is a
pre-publication measurement on an unchanged library baseline with new local
fixtures; it ascribes no hardware execution or measurements to a later commit SHA.
The [runner guide](../tests/core/scalability/README.md) describes repeating all the axes of
scaling and the bounded CI profiles. CI keeps the full artifacts of its own separate
runs; the status of a concrete commit must be checked by its exact SHA.
