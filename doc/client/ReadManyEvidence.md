# ReadMany: the measured results of the experiments before it

Two experiments were run on 2026-11-01, before the production ReadMany
([ReadManyEncoded.md](ReadManyEncoded.md), TRM1) was chosen: a comparison of the
read paths that already existed, and a prototype of two candidate mappings for a
bounded batch read. Both are retired. Their code, runners, READMEs and design
prose were removed from the checkout on 2026-12-20 (AC-1h); they remain in Git
history at SDK `1443176` and, as verified copies with SHA-256, in the local
archive named at the end. This page keeps what they **measured**, so that a
future protocol audit can compare the production protocol with those numbers.
It does not keep the reasoning that led to the design.

Rules used on this page:

- **Measured** means an actual observation of the real library code (byte
  counts of real framing, counts of getters and exchanges, object sizes and
  linker output). **Arithmetic** means computed from assumptions, not observed.
  **Not measured** says what the experiment did not establish.
- A "revision" is the SDK commit whose documents recorded the figure. The
  figures were produced by the experiments' own runners in CI and locally; the
  runners' report files (`comparison.json`, `mapping.json`, `summary.json`)
  were CI artifacts and are **not** kept in this repository (not established
  whether any copy survives). What survives is the figure as written into the
  documents at the revision named. Where a figure was changed later, the
  revision of the last edit is named.
- All framed bytes count what the serial profile sends: a 2-byte length, the
  body and a CRC16 inside COBS, plus the delimiter (6 bytes a frame beyond the
  body), using the real COBS encoder and the 2048-byte serial body profile.
- Airtime is rounded-up 8N1 arithmetic on the framed bytes of both directions
  (10 bits a byte). It excludes the device's work, scheduling and the driver.

The measurements made later on the production ReadMany and on hardware are in
other places and are not repeated here: [ReadCost.md](../ReadCost.md) (the model
against the NUCLEO runs), [read-many-uart-2026-11-01](https://github.com/shpegun60/telemetry-sdk/blob/v1.0.0/doc/evidence/read-many-uart-2026-11-01/README.md),
[read-many-uart-load-2026-11-02](https://github.com/shpegun60/telemetry-sdk/blob/v1.0.0/doc/evidence/read-many-uart-load-2026-11-02/README.md)
and [read-many-uart-2026-12-12](https://github.com/shpegun60/telemetry-sdk/blob/v1.0.0/doc/evidence/read-many-uart-2026-12-12/README.md).

## 1. Read comparison: the paths that existed before ReadMany

Recorded at SDK `be32e9d` (2026-11-01 00:25 +0100), the commit that added the
experiment; text of the surrounding prose changed in `fd12cb9`, the figures did
not. Runner: `tests/read_comparison/run.py`, GCC and Clang with
AddressSanitizer, UndefinedBehaviorSanitizer and leak checking, in the CI job
that also built the Qt transports. It built and installed the selected modules
and ran the example as a standalone consumer of the installed package. The
real DynamicClient with the Encoded dispatcher and the Resource ValuesFile
protocol processor produced the traffic.

Fixture: eight 4-byte scalars wanted. Two Models: `all8` (a Model of exactly
these eight Fields) and `sparse8of32` (eight of a 32-Field Model, Fields at
indices 0, 4, 8 ... 28). The aggregate was a separate Model holding one
structured Field of eight U32, so ValuesFile would not carry the values twice.
Resource data capacity 32 bytes for the paged cases, 2036 otherwise. Values
`0x10203040 ^ (i * 0x01010101)` with element 0 equal to 0 and element 7 equal
to `UINT32_MAX`.

**Measured: one successful read cycle**

| Profile | Path | Exchanges | Getter calls | Protocol bytes, TX + RX | Framed bytes, TX + RX |
| --- | --- | ---: | ---: | ---: | ---: |
| all8 | Individual | 8 | 8 | 544 | 640 |
| all8 | Aggregate | 1 | 1 | 96 | 108 |
| all8 | Values cold | 1 | 8 | 89 | 101 |
| all8 | Values warm | 1 | 8 | 65 | 77 |
| sparse8of32 | Individual | 8 | 8 | 544 | 640 |
| sparse8of32 | Aggregate | 1 | 1 | 96 | 108 |
| sparse8of32 | Values cold | 1 | 32 | 209 | 221 |
| sparse8of32 | Values warm | 1 | 32 | 185 | 197 |

- Individual reads: each is 68 protocol bytes (a 32-byte TEQ1 header in each
  direction plus 4 bytes of value) and 80 framed bytes, so `80 * N` framed bytes
  for N reads; only N = 8 was run, the other counts are linear extrapolation.
- "Cold" starts at ValuesFile cursor 0 and reads the 24-byte identity header
  with the values; "warm" starts at cursor 24 after the header's identity was
  checked for this schema.
- The warm setup, which reads the header alone, is one exchange of 49 protocol
  bytes and 61 framed bytes with no getter call. It is separate from the
  cycles above and was never counted as free.
- With a 32-byte Resource data capacity (whole-token paging) a ValuesFile cycle
  took 3 (cold) / 2 (warm) exchanges for `all8` and 7 / 6 for `sparse8of32`;
  every Field getter still ran exactly once per cycle and no continuation
  repeated a getter.
- The runner's deterministic checks: returned values equal the dataset, getter
  and exchange counts, traffic, warm cursors and paging; COBS framing checked
  for empty, maximum-size and oversized input and by round trips.

**Arithmetic.** At 115 200 baud 8N1, 640 framed bytes is about 55.56 ms and
108 bytes about 9.38 ms. The report also gave 1 200 and 4 000 000 baud; those
columns are not kept in the documents.

**Not measured.** Host elapsed time was recorded per path as an observation
only (no pass/fail threshold, framing accounting excluded) and its values are
not kept in any document. No physical UART, STM32 cycles, firmware Flash or
worst-case stack. The same arithmetic on these figures is later confirmed
against hardware in [ReadCost.md](../ReadCost.md).

## 2. The bounded ReadMany mapping prototype

Recorded at SDK `17d1bc3` (2026-11-01 11:19 +0100), the experiment's commit;
the document that carries the results was committed in `bf9b7ff` (11:23). The
prototype compared a compact experimental frame (`RMX0`, capability record
`RCP0` served through an application-owned Resource BytesFile) against an
ordinary fixed-size application Service, with one shared executor. Neither is
the production TRM1.

### Qualification runs

| Run | Result |
| --- | --- |
| Host profile GCC 13.3 | 595,791 checks passed |
| Host profile Clang 18 with ASan, UBSan, leak checking | 595,791 checks passed |
| Host profile Windows MinGW 13.1 | 595,791 checks passed |
| No-heap probe, each profile | 55 checks passed |
| Allocation-trap controls (`new`, `aligned_new`, `malloc`, `calloc`, `realloc`, `free`), each profile | six traps, each exited with the expected code 86 |
| Baseline example `read_comparison` through the shared runner | 194,329 checks passed |

(The document says "595,791 checks per host profile" and names the three
toolchains; it does not give a separate count for each, so it is kept as one
figure per profile.) The report ran ten profiles: 1, 8, 12, 16 and 32 selected
U32 Fields from two catalogs, each with zero and with 128 iterations of
synthetic getter work, 200 timing iterations each.

### Traffic

**Measured: actual COBS output, framed bytes TX + RX, U32 values**

| Selected values | Compact experiment | Fixed 32-slot Service | Individual reads, 80 * N |
| ---: | ---: | ---: | ---: |
| 1 | 96 B | 720 B | 80 B |
| 8 | 208 B | 720 B | 640 B |
| 12 | 272 B | 720 B | 960 B |
| 16 | 336 B | 720 B | 1,280 B |
| 32 | 592 B | 720 B | 2,560 B |

The individual column is extrapolated except for N = 8 (section 1). The 592 B
at N = 32 is below the earlier generic bound of 593 B (section 3) because the
mandatory zero bytes of the frame keep every COBS run far under 254 bytes.

- Capability: one Resource READ of the known 24-byte `RCP0` record costs
  **61 framed bytes**, excluding LIST, path resolution, Descriptor download
  and session establishment.
- Frame layout of the compact experiment: a 32-byte header, then at most 130
  request and 514 reply payload bytes (32 IDs of 4 bytes plus a 2-byte count;
  32 records of 4 + 1 + 1 + 2 + 8 bytes plus the count), 162 / 546 bytes with
  the headers. The fixed Service had fixed request/reply wire sizes of 130 /
  514 bytes: every unused slot is sent, which is why its column does not move.
- **Arithmetic:** at 115 200 baud the 592-byte compact exchange is about
  51.39 ms of 8N1 airtime.
- Sparse ValuesFile in section 1 (221 B cold, 197 B warm, 61 B warm setup, all
  32 getters called) was the comparison point for eight selected of 32.

### Sizes

**Measured: offline ARM GCC 13.2.1, Cortex-M7, separate garbage-collected
images (a compact entry and a Service entry), no allocation symbols in either**

| Optimization / mapping | Linked `.text` | `.rodata` | `.data` | `.bss` | Entry frame only |
| --- | ---: | ---: | ---: | ---: | ---: |
| `-Os` compact | 5,568 B | 2,156 B | 0 B | 816 B | 232 B |
| `-Os` Service | 7,844 B | 3,380 B | 96 B | 1,472 B | 272 B |
| `-O2` compact | 5,604 B | 2,156 B | 0 B | 816 B | 264 B |
| `-O2` Service | 7,768 B | 3,400 B | 96 B | 1,472 B | 304 B |

These totals include the fixture and application code; they are not an
incremental cost for an existing firmware. "Entry frame" is one compiler stack
frame (`-fstack-usage`) of the selected root without its callees, not a
call-chain peak. No board was programmed.

**Measured: native objects on x86-64.** Capture 432 B, Batch 516 B, Context
9,928 B (of which schema metadata 4,456 B, request and reply buffers 2,048 B,
Workspace storage 690 B and the Batch are already inside), fixed request /
reply objects 132 / 516 B against canonical wire payloads of 130 / 514 B.
Caller locals such as reply views are additional. These are accounting
components, not a stack or RAM bound.

**Not measured.** Execution queue, cancellation, deadlines, retries and any
transport driver were absent from the prototype. The host timing (synthetic
getter work of 0 and 128 iterations) tested sensitivity only; no figure from it
is kept in a document. No physical latency, no CPU cycles.

## 3. The cost model of the proposal

Recorded at `fd12cb9` (2026-11-01 01:45 +0100), revised at `6e263b0` and later.
These figures are **arithmetic**, not measurements, kept only because the
production protocol's size claims descend from them. Assumptions: one 32-byte
TEQ1-like envelope each way, two count bytes a body, four request bytes per ID,
eight metadata bytes per result, four scalar payload bytes. Raw TX + RX is
`68 + 16 * N` bytes; the framed bound applies the serial profile's worst-case
COBS to each body.

| N, 4-byte values | Individual framed bytes (extrapolated except N = 8) | Candidate framed upper bound | Candidate airtime at 115 200, 8N1 |
| ---: | ---: | ---: | ---: |
| 8 | 640 | 208 | 18.06 ms |
| 12 | 960 | 272 | 23.61 ms |
| 16 | 1,280 | 336 | 29.17 ms |
| 32 | 2,560 | 593 | 51.48 ms |

- Eight values: 67.5 % less than the measured 640-byte individual cycle; the
  fixed aggregate (108 B) was smaller still.
- Against eight selected of 32 through ValuesFile (measured 221 B cold, 197 B
  warm, plus the 61 B warm setup) the 208-byte candidate saved 13 B against
  cold and cost 11 B more than warm; its possible gain was fewer getter calls
  and per-item outcomes, not bytes.
- 32 eight-byte scalars: 130 request and 514 reply payload bytes, 644 in total
  before envelopes, at most 722 framed bytes; the IDs alone are 128 bytes.

Measured after production ReadMany existed: the size of the production
request and reply is in [ReadManyEncoded.md](ReadManyEncoded.md); the
NUCLEO timings are in [ReadCost.md](../ReadCost.md).

## 4. Measured statements in the two archived roadmaps

`SdkUxRoadmap.md` and `HostApiRoadmap.md` (last changed 2026-11-07;
SDK `1443176` is the last revision that carries them) were plans. They contain
exactly one measurement: the provider experiment that checked independent
views sharing one client and FIFO ran **86 consumer assertions** with generated
modules and a real SDK client against a controlled backend (not a browser, a
network or a device). The paired SDK/UX revision that made S1-S5 qualification
claims was SDK PR #33 (merge `b4e372a`).

## Where the originals are

- Git: SDK revision `1443176`, for example
  `git show 1443176:doc/ReadManyMapping.md`, `git show 1443176:doc/ReadComparison.md`,
  `git show 1443176:doc/ReadMany.md`, and the directories `examples/read_many_mapping`,
  `tests/read_many_mapping`, `examples/read_comparison`, `tests/read_comparison`.
- Local archive with SHA-256 of every file, see
  [RepositoryMaintenance.md](../RepositoryMaintenance.md#retired-experiments-2026-12-20).
- The data set of the comparison, the 32 values and the `Sparse8of32` Model,
  lives on as the fixture of the maintained ReadMany suite,
  `tests/read_many/DataModel.hpp`.
