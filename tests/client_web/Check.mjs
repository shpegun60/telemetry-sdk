// Deterministic queue, wire correlation and lifetime checks for both emitted runtimes. MIT.
import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import {pathToFileURL} from 'node:url';
import {FakeClock, flush, bindings, u32Bytes, u32Value, invoke, runTrace} from './Trace.mjs';

const runtime = await import(pathToFileURL(process.argv[2]).href);
const {DeviceClient, EncodedBackend, Status, ValueStatus} = runtime;
let checks = 0;
const equal = (actual, expected) => {
	++checks;
	assert.deepEqual(actual, expected);
};
const truth = actual => {
	++checks;
	assert(actual);
};
const header = new Uint8Array(64);

function controlled(options = {})
{
	const clock = new FakeClock(), starts = [];
	const backend = {
		execute : (request, context) => new Promise(resolve => {
		    // This fake owns no physical I/O; abort therefore makes it quiescent.
		    context.signal.addEventListener('abort', () => resolve({}), {once : true});
		    starts.push({request, context, resolve});
		})
	};
	const client = new DeviceClient({
		backend,
		clock,
		matchesHeader : input => input.byteLength === 64,
		maxPending : 3,
		maxPayloadBytes : 12,
		timeoutMs : 100,
		...options
	});
	return {clock, starts, client, operations : bindings()};
}

const reply = (record, payload = new Uint8Array(0), endpointStatus = 0, dispatch = 0) =>
    record.resolve({payload, endpointStatus, dispatch});
const tests = JSON.parse(await readFile(new URL('./traces.json', import.meta.url)));
for (const test of tests) {
	const events = await runTrace(runtime, test);
	truth(events.length >= 4);
	truth(events.some(line => line.startsWith('DONE ')));
}
equal(Object.values(Status), Array.from({length : 19}, (_, index) => index));
equal(Object.keys(Status), [
	'Ok', 'QueueFull', 'PayloadFull', 'NotAdmitted', 'ReadOnly', 'Closed', 'Cancelled', 'Timeout',
	'SessionLost', 'OutcomeUnknown', 'MalformedReply', 'TransportError', 'CodecError',
	'BufferTooSmall', 'InvalidArgument', 'Busy', 'RecoveryRequired', 'IdsExhausted', 'Unsupported'
]);
{
	const {client, starts, operations} = controlled();
	equal((await client.command(operations[2], 1)).status, Status.NotAdmitted);
	equal(client.admit(new Uint8Array(63), 1), Status.NotAdmitted);
	equal(client.admit(header, 1), Status.Ok);
	equal(client.admit(header, 1), Status.Busy);
	const a = client.command(operations[2], 11), b = client.command(operations[2], 22),
	      c = client.read(operations[4]);
	await flush();
	equal(starts.length, 1);
	equal(client.pendingCount, 3);
	equal(client.snapshotBytes, 8);
	let observed = false;
	a.then(() => {
		observed = true;
		equal(starts.length, 1);
	});
	starts[0].context.handoff(true);
	reply(starts[0]);
	await flush();
	truth(observed);
	equal(starts.length, 2);
	equal(u32Value(starts[1].request.payload), 22);
	starts[1].context.handoff(true);
	reply(starts[1], new Uint8Array(0), 1);
	await flush();
	equal(starts.length, 3);
	reply(starts[2], u32Bytes(44));
	const results = await Promise.all([ a, b, c ]);
	equal(results.map(result => result.succeeded), [ true, true, true ]);
	equal(results[1].accepted, true);
	equal(results[1].executed, false);
	equal(results[2].value, 44);
	equal(client.snapshotBytes, 0);
	equal(client.pendingCount, 0);
	equal(a.cancel(), false);
}
{
	const {client, starts, operations} = controlled({maxPending : 2, maxPayloadBytes : 4});
	equal(client.admit(header, 1), Status.Ok);
	let reads = 0, state = 17;
	const source = {
		get value() {
		    ++reads;
		    return state;
		}
	};
	const binding = {...operations[2], encode : value => u32Bytes(value.value)};
	const a = client.command(binding, source);
	state = 99;
	equal((await client.command(operations[2], 2)).status, Status.PayloadFull);
	await flush();
	equal(reads, 1);
	equal(u32Value(starts[0].request.payload), 17);
	const b = client.read(operations[4]);
	equal((await client.read(operations[4])).status, Status.QueueFull);
	equal((await client.write({read : operations[4]}, 1)).status, Status.ReadOnly);
	equal(b.cancel(), true);
	equal((await b).status, Status.Cancelled);
	equal(a.cancel(), true);
	equal((await a).status, Status.Cancelled);
	equal(client.recoveryRequired, false);
	equal(client.snapshotBytes, 0);
}
{
	const {client, starts, operations, clock} = controlled();
	equal(client.admit(header, 1), Status.Ok);
	const a = client.command(operations[2], 11);
	await flush();
	const b = client.command(operations[2], 22, 5);
	clock.advance(5);
	await flush();
	equal((await b).status, Status.Timeout);
	equal(starts.length, 1);
	equal(client.recoveryRequired, false);
	truth(starts[0].context.handoff(true));
	a.cancel();
	equal((await a).status, Status.OutcomeUnknown);
	truth(client.recoveryRequired);
	equal(client.recoveryGeneration, 1);
	equal(client.admit(header, 2), Status.RecoveryRequired);
	equal(
	    client.confirmQuiescence(
	        {session : 2, txReleased : true, oldFramesExcluded : true, remoteSessionClosed : true}),
	    false);
	truth(client.confirmQuiescence(
	    {session : 1, txReleased : true, oldFramesExcluded : true, remoteSessionClosed : true}));
	equal(client.ready, false);
	equal(client.admit(header, 2), Status.Ok);
	const c = client.command(operations[2], 33);
	await flush();
	reply(starts[0]);
	await flush();
	equal(client.pendingCount, 1);
	reply(starts[1]);
	equal((await c).status, Status.Ok);
	equal(client.pendingCount, 0);
	equal(starts[0].context.handoff(true), false);
}
for (const operation of [1, 2, 3, 4]) {
	const {client, starts, operations, clock} = controlled();
	equal(client.admit(header, 1), Status.Ok);
	const a = invoke(client, operations[operation], 44, 10);
	await flush();
	truth(starts[0].context.handoff(true));
	clock.advance(10);
	await flush();
	equal((await a).status, operation === 4 ? Status.Timeout : Status.OutcomeUnknown);
	truth(client.recoveryRequired);
	equal(client.ready, false);
	equal(starts[0].context.handoff(true), false);
	equal(a.cancel(), false);
}
{
	const {client, starts, operations} = controlled();
	equal(client.admit(header, 1), Status.Ok);
	const a = client.command(operations[2], 1), b = client.read(operations[4]);
	await flush();
	client.close();
	equal((await a).status, Status.Cancelled);
	equal((await b).status, Status.Cancelled);
	equal((await client.command(operations[2], 3)).status, Status.Closed);
	reply(starts[0]);
	await flush();
	equal(client.pendingCount, 0);
	equal(client.admit(header, 2), Status.Closed);
}
{
	const {client, operations} = controlled();
	equal(client.admit(header, 1), Status.Ok);
	let called = 0;
	const reentrant = {
		...operations[2],
		encode : () => {
		    ++called;
		    client.resetSession();
		    // A5 (G4): admitting again takes the evidence that session 1 is over.
		    equal(client.admit(header, 2), Status.Busy);
		    truth(client.confirmQuiescence({
			    session : 1,
			    txReleased : true,
			    oldFramesExcluded : true,
			    remoteSessionClosed : true
		    }));
		    equal(client.admit(header, 2), Status.Ok);
		    return u32Bytes(55);
		}
	};
	equal((await client.command(reentrant, 55)).status, Status.NotAdmitted);
	equal(called, 1);
	equal(client.pendingCount, 0);
	const bad = {
		...operations[2],
		encode : () => {
		    throw Error('Invalid input');
		}
	};
	equal((await client.command(bad, 0)).status, Status.CodecError);
	equal(client.recoveryRequired, false);
}

// Identity checks cannot roll back an epoch admitted by a reentrant callback.
{
	let client, inspecting = false;
	({client} = controlled({
		 matchesHeader : () => {
		     if (!inspecting) {
			     inspecting = true;
			     equal(client.admit(header, 2), Status.Ok);
		     }
		     return true;
		 }
	 }));
	equal(client.admit(header, 1), Status.Busy);
	equal(client.session, 2);
	truth(client.ready);
	equal(client.admit(header, 2), Status.Busy);
	client.close();
}
{
	let client;
	({client} = controlled({
		 matchesHeader : () => {
		     client.close();
		     return true;
		 }
	 }));
	equal(client.admit(header, 1), Status.Closed);
	equal(client.session, 0);
	equal(client.ready, false);
}

function response(request, payload = new Uint8Array(0), dispatch = 0, endpoint = 0)
{
	const frame = new Uint8Array(32 + payload.length);
	frame.set(request.subarray(0, 32));
	const view = new DataView(frame.buffer);
	frame[5] = 1;
	frame[7] = dispatch;
	frame[28] = endpoint;
	view.setUint32(20, payload.length, true);
	frame.set(payload, 32);
	return frame;
}

for (const operation of [1, 2, 3, 4]) {
	const packets = [], backend = new EncodedBackend(packet => packets.push(packet));
	const client = new DeviceClient({backend, matchesHeader : () => true, timeoutMs : 1000});
	equal(client.admit(header, 17), Status.Ok);
	const promise = invoke(client, bindings()[operation], 0x01020304);
	await flush();
	equal(packets.length, 1);
	const packet = packets[0], view = new DataView(packet.buffer);
	equal(view.getUint32(0, true), 0x31514554);
	equal(packet[4], 1);
	equal(packet[5], 0);
	equal(packet[6], operation);
	equal(view.getUint32(8, true), 17);
	equal(view.getUint32(12, true), 1);
	equal(view.getUint32(16, true), 7);
	equal(view.getUint32(24, true), operation >= 3 ? 4 : 0);
	const payload = operation >= 3 ? u32Bytes(77) : new Uint8Array(0),
	      good = response(packet, payload);
	for (const offset of [6, 8, 12, 16]) {
		const late = good.slice();
		late[offset] ^= 1;
		equal(backend.receive(late), false);
	}
	equal(client.pendingCount, 1);
	equal(backend.receive(new Uint8Array(7)), false);
	const padded = new Uint8Array(good.length + 9);
	padded.set(good, 5);
	truth(backend.receive(new DataView(padded.buffer, 5, good.length)));
	const result = await promise;
	truth(result.succeeded);
	equal(result.value, operation >= 3 ? 77 : undefined);
	equal(backend.receive(good), false);
	equal(client.recoveryRequired, false);
}
for (const operation of [2, 4]) {
	// At 7 and 28 is what the device says of the request: of a Command any number is
	// an answer, and beside a value none but zero.
	for (const offset of operation === 2 ? [ 0, 4, 5, 20, 24, 29 ]
	                                     : [ 0, 4, 5, 7, 20, 24, 28, 29 ]) {
		const packets = [], backend = new EncodedBackend(packet => packets.push(packet));
		const client = new DeviceClient({backend, matchesHeader : () => true, timeoutMs : 1000});
		equal(client.admit(header, 17), Status.Ok);
		const promise = invoke(client, bindings()[operation], 11);
		await flush();
		const bad = response(packets[0], operation === 4 ? u32Bytes(3) : new Uint8Array(0));
		bad[offset] = offset === 28 ? 255 : bad[offset] ^ 0x80;
		equal(backend.receive(bad), false);
		equal((await promise).status,
		      operation === 4 ? Status.MalformedReply : Status.OutcomeUnknown);
		truth(client.recoveryRequired);
	}
}
// The last of them are numbers of a device made later: that request failed.
for (const [operation, dispatch, endpoint] of [
         [ 2, 0, 1 ], [ 2, 0, 7 ], [ 3, 0, 3 ], [ 4, 9, 0 ], [ 1, 0, 12 ], [ 2, 0, 255 ],
         [ 3, 0, 12 ], [ 4, 0, 12 ], [ 2, 12, 0 ], [ 3, 255, 0 ], [ 4, 12, 0 ]]) {
	const packets = [], backend = new EncodedBackend(packet => packets.push(packet));
	const client = new DeviceClient({backend, matchesHeader : () => true});
	equal(client.admit(header, 17), Status.Ok);
	const promise = invoke(client, bindings()[operation], 1);
	await flush();
	truth(backend.receive(response(packets[0], new Uint8Array(0), dispatch, endpoint)));
	const result = await promise;
	equal(result.status, Status.Ok);
	equal(result.dispatch, dispatch);
	equal(result.endpointStatus, endpoint);
	equal(result.accepted, operation === 2 && endpoint === 1);
	equal(result.succeeded, operation === 2 && endpoint === 1);
	equal(client.recoveryRequired, false);
}
// So is the number of a file's answer, and an unknown one with data behind it is none.
for (const [resourceStatus, data, message] of [[ 9, 0, /refused/ ], [ 200, 0, /number 200/ ],
                                               [ 200, 1, /Malformed/ ]]) {
	const refusal = new Uint8Array(14);
	refusal[0] = resourceStatus;
	refusal[9] = data;
	++checks;
	await assert.rejects(
	    runtime.rpcExchange(() => refusal, 'Command', 7, new Uint8Array(0), {transactionId : 1}),
	    error => error instanceof runtime.RpcError && message.test(error.message) &&
	             (data !== 0 || error.resourceStatus === resourceStatus));
}
for (const [operation, fragmentBytes, expected] of [[ 2, 24, Status.Cancelled ],
                                                    [ 2, 48, Status.OutcomeUnknown ],
                                                    [ 4, 48, Status.Timeout ]]) {
	const clock = new FakeClock(), packets = [];
	const backend = new runtime.RpcBackend(packet => {
		packets.push(packet);
		return new Promise(() => {
		                   });
	}, {fragmentBytes, ackTimeoutMs : 100, pollIntervalMs : 0});
	const client = new DeviceClient({backend, clock, matchesHeader : () => true, timeoutMs : 10});
	equal(client.admit(header, 1), Status.Ok);
	const promise = invoke(client, bindings()[operation], 77);
	await flush();
	equal(packets.length, 1);
	if (operation === 4)
		clock.advance(10);
	else
		truth(promise.cancel());
	equal((await promise).status, expected);
	equal(client.recoveryRequired, fragmentBytes !== 24);
	equal(client.pendingCount, 0);
	equal(client.snapshotBytes, 0);
	await flush();
	if (client.recoveryRequired) {
		truth(client.confirmQuiescence({
			session : 1,
			txReleased : true,
			oldFramesExcluded : true,
			remoteSessionClosed : true
		}));
		equal(client.admit(header, 2), Status.Ok);
	} else {
		truth(client.ready);
		equal(client.session, 1);
		client.resetSession();
		truth(client.confirmQuiescence({
			session : 1,
			txReleased : true,
			oldFramesExcluded : true,
			remoteSessionClosed : true
		}));
		equal(client.admit(header, 2), Status.Ok);
	}
	// Only the explicit assertion that the old physical transport closed/drained
	// permits a fresh session while its obsolete Promise remains unresolved.
	const second = client.read(bindings()[4]);
	await flush();
	equal(packets.length, 2);
	second.cancel();
	await second;
	client.close();
}
{
	let calls = 0;
	const backend = new runtime.RpcBackend(() => {
		++calls;
		return new Uint8Array(0);
	}, {maxRequestBytes : 24});
	const client = new DeviceClient({backend, matchesHeader : () => true});
	equal(client.admit(header, 1), Status.Ok);
	equal((await client.command(bindings()[2], 33)).status, Status.BufferTooSmall);
	equal(calls, 0);
	equal(client.recoveryRequired, false);
	client.close();
}
{
	const {client, starts, operations} = controlled();
	equal(client.admit(header, 0xffffffff), Status.Ok);
	client.nextId = 0xffffffff;
	const last = client.command(operations[2], 1);
	await flush();
	equal(last.requestId, 0xffffffff);
	equal((await client.command(operations[2], 2)).status, Status.IdsExhausted);
	reply(starts[0]);
	await last;
	equal(client.admit(header, 0x100000000), Status.Busy);
}
{
	const {client, starts, operations} = controlled();
	equal(client.admit(header, 1), Status.Ok);
	let called = 0;
	const otherSchema = {
		...operations[2],
		fingerprint : 1n,
		encode : value => {
		    ++called;
		    return u32Bytes(value);
		}
	};
	equal((await client.command(otherSchema, 1)).status, Status.NotAdmitted);
	equal(called, 0);
	equal(starts.length, 0);
	client.nextId = 0xffffffff;
	let inner;
	const reentrant = {
		...operations[2],
		encode : value => {
		    inner = client.command(operations[2], 22);
		    return u32Bytes(value);
		}
	};
	equal((await client.command(reentrant, 11)).status, Status.IdsExhausted);
	await flush();
	equal(starts.length, 1);
	equal(inner.requestId, 0xffffffff);
	equal(u32Value(starts[0].request.payload), 22);
	reply(starts[0]);
	equal((await inner).status, Status.Ok);
}
{
	const {client, starts, operations} = controlled();
	equal(client.admit(header, 1), Status.Ok);
	const a = client.command(operations[2], 11), b = client.command(operations[2], 22);
	await flush();
	starts[0].context.signal.addEventListener('abort', () => client.process());
	let observed = false;
	a.then(() => {
		observed = true;
		equal(starts.length, 1);
	});
	truth(a.cancel());
	await flush();
	truth(observed);
	equal(starts.length, 2);
	reply(starts[1]);
	equal((await b).status, Status.Ok);
}
// One rule for a reply that cannot be read (A2, as the C++ clients): the
// operation's status says what the device did, valueStatus whether its reply
// could be read as the value.
{
	equal(runtime.BatchValueStatus, undefined);
	equal(Object.values(ValueStatus), [ 'Ok', 'NoValue', 'InvalidPayload', 'Stale' ]);
	const {client, starts, operations} = controlled();
	equal(client.admit(header, 1), Status.Ok);
	// A value read: Ok.
	let pending = client.read(operations[4]);
	await flush();
	reply(starts[0], u32Bytes(42));
	let result = await pending;
	equal([ result.status, result.valueStatus, result.value ], [ Status.Ok, ValueStatus.Ok, 42 ]);
	// A decoder that throws: the device answered, so status Ok; the value InvalidPayload.
	const unreadable = {
		...operations[4],
		decode : () => {
		    throw Error('not a value');
		}
	};
	pending = client.read(unreadable);
	await flush();
	reply(starts[1], u32Bytes(42));
	result = await pending;
	equal([ result.status, result.succeeded, result.valueStatus, result.value ],
	      [ Status.Ok, true, ValueStatus.InvalidPayload, undefined ]);
	equal(result.payload, u32Bytes(42));
	equal(client.recoveryRequired, false);
	// The same through a Service's response decoder.
	pending = client.service({...operations[3], decodeResponse : unreadable.decode}, 5);
	await flush();
	reply(starts[2], u32Bytes(9));
	result = await pending;
	equal([ result.status, result.valueStatus ], [ Status.Ok, ValueStatus.InvalidPayload ]);
	// No response value: a write, a Command, a Service answering Void.
	pending = client.write(operations[1], 3);
	await flush();
	reply(starts[3]);
	equal((await pending).valueStatus, ValueStatus.NoValue);
	pending = client.command(operations[2], 3);
	await flush();
	reply(starts[4]);
	equal((await pending).valueStatus, ValueStatus.NoValue);
	let decoded = 0;
	const answersVoid =
	    {...operations[3], responseBytes : 0, responseTypeId : 0, decodeResponse : () => ++decoded};
	pending = client.service(answersVoid, 3);
	await flush();
	reply(starts[5]);
	result = await pending;
	equal([ result.status, result.valueStatus, result.value, decoded ],
	      [ Status.Ok, ValueStatus.NoValue, undefined, 0 ]);
	// An operation the device refused carries no value to read.
	pending = client.read(unreadable);
	await flush();
	reply(starts[6], new Uint8Array(0), 2);
	result = await pending;
	equal([ result.succeeded, result.valueStatus ], [ false, ValueStatus.NoValue ]);
	// A refusal before anything is sent: NoValue.
	client.close();
	result = await client.read(operations[4]);
	equal([ result.status, result.valueStatus ], [ Status.Closed, ValueStatus.NoValue ]);
}
// One rule for admitting again (A5, G4): no admission without the evidence, the
// same wire session allowed after it, the client's own generation rising.
{
	const {client, starts, operations} = controlled();
	equal(client.admit(header, 5), Status.Ok);
	equal(client.generation, 1);
	client.resetSession();
	equal(client.admit(header, 6), Status.Busy);
	const proof =
	    {session : 5, txReleased : true, oldFramesExcluded : true, remoteSessionClosed : true};
	equal(client.confirmQuiescence({...proof, session : 4}), false);
	equal(client.confirmQuiescence({...proof, oldFramesExcluded : false}), false);
	equal(client.confirmQuiescence(undefined), false);
	truth(client.confirmQuiescence(proof));
	equal(client.admit(header, 0), Status.InvalidArgument);
	equal(client.admit(header, 0x100000000), Status.InvalidArgument);
	equal(client.admit(header, 5), Status.Ok);
	equal([ client.session, client.generation ], [ 5, 2 ]);
	const pending = client.read(operations[4]);
	await flush();
	equal(starts[0].request.session, 5);
	reply(starts[0], u32Bytes(9));
	equal((await pending).value, 9);
	client.close();
}
// A header that is not bytes is InvalidArgument, never read as an empty header (NotAdmitted).
{
	const {client} = controlled();
	for (const notBytes of [{}, 'x'.repeat(64), new Array(64).fill(0), 5, undefined, null])
		equal(client.admit(notBytes, 1), Status.InvalidArgument);
	equal(client.admit(header, 1), Status.Ok);
	client.close();
}
// A send the carrier refuses before anything leaves is not an unknown outcome and needs no recovery.
{
	const backend = new EncodedBackend(() => {
		throw new Error('WebSocket transport buffer limit');
	});
	const client = new DeviceClient({backend, matchesHeader : () => true, timeoutMs : 1000});
	equal(client.admit(header, 1), Status.Ok);
	const big = {
		fingerprint : 0n,
		operation : 'FieldWrite',
		id : 1,
		requestBytes : 70000,
		responseBytes : 0,
		encode : () => new Uint8Array(70000)
	};
	const result = await client.write(big, 0);
	equal(result.status, Status.TransportError);
	equal(client.recoveryRequired, false);
	// The session is still usable.
	equal(client.pendingCount, 0);
	client.close();
}
// A Service the device keeps Pending for more polls than any packet budget waits for the
// caller's timeout (as the native client does): no hidden budget ends the session.
// With a zero poll interval and a Pending that never ends, the macrotask queue must still run
// between polls (a timer, cancellation, rendering): the caller's deadline is the only limit.
for (const pendingPolls of [10, 300, 1200, Infinity]) {
	const cursor = (tid, offset) => (BigInt(tid) << 32n) | BigInt(offset);
	let request = new Uint8Array(0), polls = 0, ticked = false, starved = false, firstPoll;
	setTimeout(() => ticked = true, 5);
	const exchange = packet => {
		const v = new DataView(packet.buffer, packet.byteOffset, packet.byteLength);
		if (packet[0] === 4) {
			const c = v.getBigUint64(5, true), len = v.getUint16(14, true), fin = packet[13];
			const offset = c === 0n ? 0 : Number(c & 0xffffffffn);
			const merged = new Uint8Array(offset + len);
			merged.set(request.subarray(0, offset));
			merged.set(packet.subarray(16), offset);
			request = merged;
			const tid = new DataView(request.buffer).getUint32(8, true);
			const ack = new Uint8Array(14), r = new DataView(ack.buffer);
			r.setBigUint64(1, cursor(tid, offset + len), true);
			r.setUint32(9, len, true);
			ack[13] = fin;
			return ack;
		}
		const rq = new DataView(request.buffer), tid = rq.getUint32(8, true);
		// 30 ms of back-to-back polls with a 5 ms timer that never ran: the loop starves the event loop.
		firstPoll ??= performance.now();
		if (++polls && !ticked && performance.now() - firstPoll > 30)
			starved = true;
		const ready = polls > pendingPolls || starved;
		const body = new Uint8Array(32 + (ready ? 4 : 0)), h = new DataView(body.buffer);
		h.setUint32(0, 0x53505254, true);
		h.setUint16(4, 1, true);
		h.setUint32(8, tid, true);
		h.setUint32(12, rq.getUint32(12, true), true);
		h.setUint32(16, ready ? 4 : 0, true);
		body[20] = request[20];
		body[21] = ready ? 4 : 2;
		h.setUint32(24, request.length, true);
		h.setUint32(28, request.length, true);
		if (ready)
			h.setUint32(32, 1234, true);
		const out = new Uint8Array(12 + body.length), r = new DataView(out.buffer);
		r.setBigUint64(1, ready ? cursor(tid, body.length) : 0n, true);
		out[9] = 1;
		r.setUint16(10, body.length, true);
		out.set(body, 12);
		return out;
	};
	const client = new DeviceClient({
		backend : new runtime.RpcBackend(exchange, {pollIntervalMs : 0}),
		matchesHeader : () => true,
		timeoutMs : pendingPolls === Infinity ? 100 : 600000
	});
	equal(client.admit(header, 1), Status.Ok);
	const service = {
		fingerprint : 0n,
		operation : 'Service',
		id : 1,
		requestBytes : 0,
		responseBytes : 4,
		responseTypeId : 5,
		encode : () => new Uint8Array(0),
		decodeResponse : u32Value
	};
	const result = await client.service(service, undefined);
	equal(starved, false);
	if (pendingPolls === Infinity)
		equal(result.status, Status.OutcomeUnknown);
	else
		equal([ result.status, result.value, client.recoveryRequired ], [ Status.Ok, 1234, false ]);
	client.close();
}
console.log(`async web checks=${checks} failures=0`);
