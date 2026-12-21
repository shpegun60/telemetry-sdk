# Four-surface SDK conformance

This host suite runs **C++ static, C++ dynamic, JS static and JS dynamic** through the same
real native Model and Encoded dispatcher. It reuses `../batch_static/Model.hpp` and
`Descriptor.cpp`; the persistent JS peer is `../client_dynamic_web/Bridge.cpp`.
There is no second protocol engine, Model or response mock.

The C++ consumers build against a **relocated CMake installation**. The runner rejects
source-tree SDK include paths in every consumer compilation. Both the checked-in JS
runtime/generated JS SDK and a fresh compilation of the TypeScript sources run the
same four-surface comparison. `Consumer.ts` compiles those public declarations in strict
mode, including generated DTOs and inferred ReadMany/Batch tuples, without type assertions.

## Public usage

After opening one session and discovering capabilities, a static TypeScript consumer uses
normal generated endpoints. Transport/discovery happens once, outside these calls:

```ts
const draft: control.types.Config = {
    number: 37, enabled: true, gains: [0, 65535, 17], mode: -123,
    large: 0xffffffffffffffffn, negative: -0x8000000000000000n, f32: 4.25, f64: -0
};
await client.write(control.Config, draft);
const reply = await client.service(control.Echo, draft);
const batch = await client.batch(tbm1, Batch.items(
    Batch.write(control.Config, draft), Batch.read(control.Config),
    Batch.command(control.Accepted, draft),
    Batch.service(control.Echo, draft)));
if (batch.items?.[1].valueStatus === 'Ok')
    console.log(batch.items[1].value.number);
```

`Consumer.ts` also shows the other operations and runtime `unknown` narrowing. The
executed public calls are in `NativeConformance.cpp` and `Conformance.mjs`; no happy-path
application code manually encodes bytes. The C++ runtime fixture prepares canonical DTOs
with `DynamicValueWriter`, independently of the generated static Codec. Its zero seed is
validated for this fixture and is **not** a device-default guarantee.

## Exact scenario and oracle

Session 17, group 1, deliberately overlapping Field/Command/Service numeric IDs:

1. Write Config with number 1111; the native setter normalizes it to 1000.
2. Read Config; verify 1000 and all other member values.
3. Configure Command with number 37; native state becomes `37 ^ 0x55 == 112`.
4. Echo Service with number 99.
5. ReadMany Counter and Bool; verify 112 and true.
6. Mixed Batch: write Config 888, read the same Field, Accepted Command, Busy Service,
   and successful Echo Service 55. Verify order and distinct per-item outcomes.
7. Read Config with its reply corrupted in transit: the Bool member's byte (frame byte 36)
   becomes 2, so the envelope checks and no decoder can read the value. The read is `Ok`,
   its value `InvalidPayload`.
8. Repeat that Batch as a separate stale postlude: dispatch executes, then admission is
   revoked after handoff and before receiving the reply. Known outcomes survive and all
   typed values disappear.
9. On a second connection, write Config 777 and lose the reply after the device ran it:
   `OutcomeUnknown`, recovery required, no reply frame.

All four surfaces must produce byte-identical complete TEQ1 request/reply frames, checked
operation facts, value presence, final native counters and the exact independently stated
18-event trace. Request magic, session and monotonically assigned IDs are checked separately.
Data includes exact U64 max/S64 min, open signed enum -123, array values, finite F32 4.25
and bit-exact negative-zero F64. This suite does not claim JS Number preserves arbitrary
NaN payloads; raw-byte NaN preservation has separate SDK tests.

## One value status, the remaining API distinctions

Every surface labels every step with the same `valueStatus` (ROADMAP A2): `NoValue` for
a write or a Command, `Ok` for a value read, `InvalidPayload` for the corrupted reply,
`Stale` for the revoked Batch and each of its items, `NoValue` for the lost write. The
report asserts the labels, then compares checked outcomes and value presence without them:

- Static JS ReadMany returns its checked tuple in `result.value`; runtime JS uses
  `result.items`. The report calls both collections `items`.
- C++ Batch results expose an operation object per item; JS items expose those facts
  directly. The report records the same fields without changing their values.
- After revocation every surface retains Accepted versus Executed and suppresses every
  typed value.
- The report's aggregate `hasValue` means at least one typed item value, rather than the
  existence of a tuple/container. This is a test observation, not a new public API.
- Generated/runtime JS DTOs may use a null prototype. DTO checks compare their exact own
  member keys and values, not Object.prototype identity.

These are conformance observations, not a claim that all language APIs have identical
object shapes or failure vocabulary.

## Negative cases N1-N13

After the scenario, each surface runs thirteen refusals and odd replies, each on a fresh
connection, and writes what it saw (`negatives` in its report). `Conformance.mjs` holds
all four to one table, `expectedNegatives`; the scenario's trace is not touched.

| # | Input | Every surface answers |
| --- | --- | --- |
| N1 | a read before any `admit` | `NotAdmitted`, nothing sent (Dynamic: `bind` is the first refusal) |
| N2 | a read after `close()` | `Closed`, nothing sent |
| N3 | after a write lost once it ran: `admit` without evidence | `RecoveryRequired` |
| N4 | the same, a new read | `RecoveryRequired`, nothing sent |
| N5 | `confirmQuiescence` with one flag false, then with all three; `admit` again; a read | `false`; `true`; `Ok`; `Ok` with the value, and the device's write count unchanged (no replay) |
| N6 | after N5, a ReadMany binding, a Batch binding and (Dynamic) an endpoint of the first admission | `NotAdmitted` each, nothing sent; Static JS has no Batch or endpoint binding to go stale (`null`) |
| N7, N7b | a Field read, a ReadMany and a Batch queued, then `invalidate()` (N7) or `close()` (N7b) | `Cancelled`, no value, value status `Stale` (an explicit `cancel()` keeps `NoValue`; not a case here) |
| N8 | a ReadMany reply whose envelope checks but whose Bool item is 2 | `Ok`, `InvalidPayload`, no item |
| N9 | the same for a mixed Batch reply | `Ok`, `InvalidPayload`; every item carries `InvalidPayload` and no value |
| N10 | a read whose only reply carries another operation's byte | `Timeout` at its deadline, no value |
| N11 | Command `Reject`; read of Field `Unavailable` | `Ok`, not `succeeded`, the device's endpoint status (Reject 5) or dispatch status (Unavailable 9), `NoValue` |
| N12 | a write to Field `ReadOnly` | `ReadOnly`, nothing sent (Dynamic: refused at `bind`) |
| N13 | ReadMany and Batch over a backend without the capability | `Unsupported`, nothing sent; the first refusal is compared, bind or submit |

N12 on the C++ Static typed handle: every Field is one `endpoint::Field<T>`, writable or
not by a run-time flag, so a write to a read-only Field compiles and is refused as
`ReadOnly` before it is queued. There is no compile-time refusal to check.

## Optional structural metadata

Generation explicitly requests `--structural-metadata`. JSON, generated JS metadata and
freshly compiled TS metadata must match; every module object/array is frozen. The full
wire type graph, enum code decimal strings, member offsets, catalog ranges and categorized
endpoints are independently reconstructed from the existing runtime Descriptor parser;
for a v3.1 descriptor so are the type names and endpoint paths (Dynamic/Static parity).
C++ versus JS member spelling is checked explicitly (`number_value` versus `number`).

`../sdk_metadata` separately checks edge-case metadata, default-output compatibility,
standalone standard-library-only C++ metadata and the offline ARM root. This suite does
not duplicate those probes or require UI hints, defaults or MCU-side metadata code.

## Run

```sh
python3 -B tests/sdk_conformance/run.py --build-dir /tmp/telemetry-sdk-conformance \
  --node /path/to/node --tsc /path/to/typescript/lib/tsc.js --cxx g++
python3 -B tests/sdk_conformance/run.py --build-dir /tmp/telemetry-sdk-conformance-asan \
  --node /path/to/node --tsc /path/to/typescript/lib/tsc.js --cxx clang++-18 --sanitize
```

Use a fresh external directory. `--cmake` and `--ninja` accept explicit tool paths. The
runner retains commands/logs, executed binary hashes, installed/generated file hashes,
both normalized observations and source hashes before/after. Minimum counted results:
742 native checks plus 401 for each JS/TS four-surface comparison (1544 per host profile).
No hardware is connected, reset or programmed; no ARM execution or total-stack/RAM claim
is made by this host suite.
