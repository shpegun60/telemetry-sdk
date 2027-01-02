# Browser Descriptor and payload helpers

Author: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.

Every module here is one TypeScript source (`telemetry.ts`, `DynamicClient.ts`,
`push.ts`, `WebSocketTransport.ts`, `WebSocketConnection.ts`, `Session.ts`; with
`lib/client/web/Client.ts`). The `.js` and `.d.ts` beside each are emitted with
TypeScript 5.9.3, ES2022, strict mode, and stay committed because `telemetry-ux`
installs this package from git. Edit the `.ts`, never the emitted files, then run
`web/build.py --node NODE --tsc TSC --output DIR --update` (output outside the
checkout); without `--update` it fails when a committed file differs from a fresh
build, which every suite that compiles the runtime runs.

For an owned host connection, start with [Connection Session](../doc/client/ConnectionSession.md):
`connectStatic({sdk, transport})` or `connectDynamic({transport})`, using the named
`demoWebSocket(origin)` reference-server profile or a custom `ConnectionProfile`.
It coordinates the existing FIFO, bootstrap, cancellation and local close. Advanced
client, codec and borrowed-carrier entry points remain available.

[telemetry.js](telemetry.js) validates Descriptor v3, provides runtime type and
endpoint lookup, and encodes/decodes values without a Generated SDK. It is used by
the [structured browser example](https://github.com/shpegun60/telemetry-ux/blob/a336b8c2984d5adf235b0791b545a37d3da3cc8b/examples/structured_client/README.md).
U64/S64 use JavaScript BigInt. This helper does not own an asynchronous request
queue, transport or connection lifecycle.

[DynamicClient.js](DynamicClient.js) adds an optional headless runtime session
over that parser and the existing asynchronous client FIFO. Bind the validated
model and exact peer header, cache endpoint handles, and use ordinary runtime
values for all supported operations. See the [checked usage and lifecycle
contract](../doc/client/DynamicJsClient.md) and [native parity tests](../tests/client_dynamic_web/README.md).
It introduces no DOM/Qt dependency or second execution engine.

`valueLimits(model, path)` gives the range, unit, default, step and decimals a device declares
for a Field, a member or an element ([Value limits](../doc/user/ValueLimits.md)),
`typeLimits(model, typeId, member)` the same from a type - a Service's reply has
no path;
`parseDescriptor` refuses a malformed one, as the C++ reader does, and puts
them on each Field and struct member too. `ask` of a Command or a Service is there where a person is to be
asked before it is called, and `ask.text` is the device's sentence, which may be empty; your page
asks ([Commands](../doc/user/Commands.md#ask-before-it-runs)).

[push.js](push.js) takes [device-pushed values](../doc/DevicePushedValues.md), as a list from a device since SDK 1.8.0 and by ids from one built
before. What the page does is the same for both, when it has parsed the description and gives `start()` what the device offers:
- `decodeSubscribeCapability(bytes)` of `/telemetry/subscribe.bin`;
- `new PushSubscriber()` and its `start({mode, periodMs, leaseMs, ids}, session, file, capability)`, or `items` in the place of `ids`,
  from `watchItems(model, ["adc/Ua", "scope/Samples[3]"])` or `watchItems([adc.channel1.Gain])` of generated code. An id does not say how
  wide its value is, so `ids` need a description that the page has parsed; `items` of generated code need none. False when the
  device does not offer it, and `problem` says why: then ask for the values;
- `due(now)`, every quarter of a second or so and after each push, gives the write to send: a list, which may be several, its lease at half
  its time, the end. After each push, for a page that is hidden has its timers once a minute, and its lease would run out;
- send them in their order, one after the answer to the other, tell it `sent(now)`, and `refused()` when the answer is not Ok. Then `problem`
  says so, unless it was a lease, after which the list goes again. Take one subscriber for a connection, as the device has one list: the next
  `start()` is in the place of the one before, without a `stop()` between. Keep an answer to a write of before from it;
- `onPush(frame)` gives the values that came, each with its place (`item.index`), id, status and bytes, and how many pushes were missed.
  `decodeValue(model, items[item.index].typeId, item.payload)` reads one.

[examples/web_watch](../examples/web_watch/README.md) has all of it in one page, and [which files](../examples/web_watch/README.md#on-a-device-of-your-own)
a device has to keep for it, and how large they are. `encodeSubscription`, `decodePush` and `decodePushItems` are of
the form before. A frame `isPush()` accepts goes to the subscriber, never to the
client waiting for a reply ([tests/push_web](../tests/push_web/README.md)).

`decodeIdentity(bytes)` reads the device's `/telemetry/identity.bin`
([IdentityWire.hpp](../lib/wire/IdentityWire.hpp)) as the C++ reader does - the
first four texts, a later version's extra texts skipped - and returns `{id, name,
model, firmware}`, so a web client names a device as the Qt client does; bytes
that are not an identity throw a `TelemetryFormatError` with the C++ reader's
words and the refusal's name as `problem`. It is checked on the C++ writer's own
bytes ([tests/identity_web](../tests/identity_web/README.md)).

For editing a previously read DTO, `encodeValuePreserving(model, typeId, edited,
originalPayload)` snapshots the original bytes and uses the same checked writer.
When an original floating leaf and its edited value are both NaN, its exact
original wire bits are retained. A finite edit uses ordinary encoding. Invalid
old Bool representations, lengths or new values refuse the whole operation;
neither caller buffer is modified. Plain `encodeValue` keeps its existing behavior.
`DynamicClient.writePreserving(endpoint, edited, originalPayload, timeoutMs)`
uses this codec through the same admission, FIFO and handoff path. The caller
must retain the corresponding FieldRead payload for the intended DTO/session.

For a known schema, `--wire-editing` adds the equivalent `encodePreserving` method
to generated JS/TS codecs and writable bindings. The UX web starter enables this
option automatically. Default generated output is unchanged.

For asynchronous Field/Command/Service requests, use the shared
[Client runtime](../lib/client/web/README.md) under `lib/client/web`. For known
schemas, the [generator](../doc/codegen/CodeGenerator.md) can instead emit standalone
TypeScript/JavaScript types and codecs. These are distinct usage paths, not
separate implementations of the client FIFO.

The local `package.json` declares ES modules and is private; this directory is
not a published package. The [example index](../examples/README.md) identifies
the maintained browser and generated-SDK entry points.
