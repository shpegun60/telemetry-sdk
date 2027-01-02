# Generated TypeScript and JavaScript

The JS target is a browser-compatible ES module plus `.d.ts`; the TS target is
a strict TypeScript source module. They expose the same runtime contract.
Neither imports the Descriptor parser or walks a runtime type graph.
Address endpoints by path. For every descriptor, `bindDevice(client)` (with
`--client-runtime`) gives `await device.read('adc/Config')`,
`await device.write('adc/Config', value)`, `await device.call('adc/Reset')`
and the handles `device.adc.channel1.Gain` and
`device.endpoint('adc/channel1/Gain')`; TypeScript checks the path and the
value type. The group objects hold their endpoints without a family level
(`adc.channel1.Gain`; for a flat descriptor one group per catalog name), and
named types are `types.adc.Config`. See [type names,
group trees and endpoint handles](GeneratedNamesAndHandles.md) and the
[API map](../user/APIOverview.md#одна-операція-в-чотирьох-місцях). The example
below uses the `device` group's exports (`device.Inspect`) of a flat
fixture.

```ts
import {device, codecs, fingerprint} from './generated/js/device.js';
const request: device.types.InspectRequest = {config, multiplier: 4};
const payload = device.Inspect.encode(request);
// Custom transport sends operation, endpoint.id and payload.
// Check transport, dispatch, endpoint status and exact length before decoding:
const response = device.Inspect.decodeResponse(responsePayload);
```

Catalog exports have `types`, `fields`, `commands`, `services`. Fields expose
`read` and, when writable, `write`; Command/Service exports carry their own
`operation`. The four Operation string constants are `FieldRead`, `FieldWrite`,
`Command`, `Service`. Type IDs, packed IDs and capability bits retain their
descriptor meanings. Exported contracts and enum label maps are frozen.

`codecs.Type_<id>` contains `wireBytes`, `encode`, `encodeInto`, `decode` for
each reachable canonical type. `encode` allocates a Uint8Array;
`encodeInto(value, callerBuffer)` reuses an exact-size caller buffer. Decode
returns owned arrays/objects. Byte inputs/outputs support ArrayBuffer, typed
views and DataView with correct byte offsets. DTO arrays are ordinary arrays
of the exact descriptor length. Decoded structs have null prototypes and
preserve original member names, including literal `__proto__` and Unicode.
Normalized exported symbols are recorded in the generated manifest.

## Units, ranges, steps and defaults

What the [device declares](../user/ValueLimits.md) for its values is in a module of its
own, `device.limits`, under the names `device.js` uses:

```ts
import {adc} from './generated/js/device.js';
import * as limits from './generated/js/device.limits.js';

const gain = limits.adc.channel1.Gain;              // the Field adc.channel1.Gain
label.textContent = gain.unit;                      // 'V/V'
input.min = String(gain.range.low);                 // 0
input.step = String(gain.step);                     // 0.25
await client.write(adc.channel1.Gain, gain.defaultValue);

limits.adc.Config.rateHz.range.high;                // a struct Field: its members
limits.adc.Config.window.members.size.unit;         // the struct inside a member
limits.adc.Measure.request.delayMs.unit;            // a Command or a Service
limits.adc.Measure.response.voltage.unit;

shown.textContent = value.toFixed(gain.decimals);    // 2
if (confirm(limits.adc.Measure.ask.text))            // 'Ten seconds without readings.'
  reply = await client.service(adc.Measure, {delayMs: 10});
```

- `range` (`low` and `high`), `unit`, `step` and `defaultValue` have the value's own
  type: a `bigint` for a 64-bit integer, a number for an enum, an array or an object
  where the value is one. `decimals` is a number. `members` leads into the struct that a member or an array
  holds.
- **Only what is declared is there.** Anything else - a part, a value, a group whose
  values declare nothing - is `undefined` in JavaScript and does not type-check in
  TypeScript. The module itself is generated only when the device declares something.
- **`ask` is there for a Command or a Service that asks the person first**, and `ask.text` is empty where the device has no
  sentence of its own for it. Your program asks: the client sends a call without a question.
- **They are advice.** `encode` and the client take a value outside the range; the
  device's setter decides.
- An `f32` is the number the codec decodes: 0.1 is `0.10000000149011612`, so a value
  read from the device compares equal to its declared default.
- `device.js` does not import the module, so a page that does not use it does not load
  it. A bundler drops the root groups that a program does not use.
- An editor shows the declared values with the Field and with the member as well, in
  the comments of `device.d.ts` and `device.ts`.

## Numeric semantics

| Wire type | JS/TS value |
| --- | --- |
| Bool | `boolean`; wire accepts only 0 and 1 |
| U8/I8/U16/I16/U32/I32 | integral finite `number` in exact range |
| U64/I64 | `bigint` in exact range |
| Enum | its underlying number/bigint, including unknown representable values |
| F32/F64 | `number`; NaN, infinity and negative zero are supported |

A finite number that rounds to F32 infinity is refused. F32 rounds through
the wire's IEEE representation. JavaScript Number does not promise preservation
of every NaN payload/signalling bit; tests compare the documented NaN semantic
exception, while ordinary values and signed zero have exact canonical bytes.
Nothing about a value is inferred from its wire type: a unit, a range, a step or a
default exists only where the device declares it, and the codec validates against none.

Invalid values, shapes, lengths and bool encodings throw TelemetryCodecError.
`encodeInto` may write an earlier member's prefix before a later member is
rejected; use a separate staging buffer if publication must be atomic. Each
struct member/array element is read once while its value is validated/written.
Caller-owned payload storage does not make the JavaScript engine allocation-free:
shape validation and decoded aggregates can allocate ordinary JS objects.
Codec errors do not represent transport or endpoint errors. In particular a
failed zero-byte Service must never be accepted by simply decoding its empty
payload. A pure codec can decode bytes from any source; the operation adapter
owns the separate status gate.

The [web example](../../examples/codegen_web/README.md) has a bounded optional
Resource/RPC adapter accepting an injected complete-packet exchange. It is
example transport code, not part of the generated codec or a new required
protocol. It preserves Command Accepted separately from physical completion.
For your own non-RPC protocol, use endpoint operation/ID plus encoded payload
and its explicit response status contract. See
[schema admission](GeneratedSchemaCompatibility.md).
