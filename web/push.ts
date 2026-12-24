// Device-pushed values in the web runtime: subscribe.bin and push frames (doc/DevicePushedValues.md). MIT.
//
// The bytes of lib/wire/SubscribeWire.hpp and the host half of
// lib/integration/encoded/Subscriber.hpp, for a browser or Node host: read
// the capability, write a subscription (and renew it at half the lease),
// route a frame with isPush() before the request client and decode its
// Fields. A push must never reach a client waiting for a reply.
import {TelemetryFormatError} from './telemetry.js';

export const subscribePath = '/telemetry/subscribe.bin' as const;
export const SubscriptionMode = Object.freeze({Off : 0, Every : 1, Changed : 2} as const);
export type SubscriptionModeValue = 0|1|2;
export const PushStatus = Object.freeze(
    {Ok : 'ok', NotOurs : 'notOurs', Malformed : 'malformed', Stale : 'stale'} as const);
export type PushStatusValue = 'ok'|'notOurs'|'malformed'|'stale';

type PushBytesInput = Uint8Array|ArrayBuffer|ArrayBufferView;

/**
 * What a device's subscribe.bin offers; modes: bit 0 Every, bit 1 Changed.
 * maxItems is the device's own limit of Fields a subscription (1..16377);
 * pushBytes its largest push frame.
 */
export interface SubscribeCapability {
	readonly maxItems: number;
	readonly minPeriodMs: number;
	readonly minLeaseMs: number;
	readonly maxLeaseMs: number;
	readonly pushBytes: number;
	readonly modes: number;
}
/** What a host writes: heartbeatMs only for Changed, at least the period. */
export interface Subscription {
	readonly mode: SubscriptionModeValue;
	readonly periodMs: number;
	readonly heartbeatMs?: number;
	readonly leaseMs: number;
	readonly ids: readonly number[];
}
export interface PushFrame {
	readonly session: number;
	readonly sequence: number;
	readonly body: Uint8Array;
}
/** One ReadMany record: status 0 Ok carries the value's bytes. */
export interface PushItem {
	readonly id: number;
	readonly status: number;
	readonly payload: Uint8Array;
}
export interface PushItems {
	readonly items: readonly PushItem[];
	readonly heartbeat: boolean;
}
export type PushEvent = {readonly status: 'notOurs'|'malformed'|'stale'}|{
	readonly status: 'ok';
	readonly items: readonly PushItem[];
	readonly sequence: number;
	/** Pushes lost or skipped since the last one taken. */
	readonly missed: number;
	readonly heartbeat: boolean;
};


const magic = 0x31425354;        // TSB1
const encodedMagic = 0x31514554; // TEQ1
const version = 1;
const capabilityBytes = 24;
const subscriptionHeaderBytes = 24;
const headerBytes = 32;
// The wire's bounds; a device states its own, within them, in its capability.
const wireMaxItems = 16377;     // the ids one Resource WRITE of 65535 bytes carries
const wireMaxPushBytes = 65535; // a push the capability's u16 can name
const pushFlags = 2;
const pushOperation = 8;
const resourceWrite = 4;

const require = (condition: unknown, reason: string): void => {
	if (!condition)
		throw new TelemetryFormatError(reason);
};
const bytesOf = (input: PushBytesInput): Uint8Array => {
	if (input instanceof Uint8Array)
		return input;
	if (input instanceof ArrayBuffer)
		return new Uint8Array(input);
	if (ArrayBuffer.isView(input))
		return new Uint8Array(input.buffer, input.byteOffset, input.byteLength);
	throw new TelemetryFormatError('Expected bytes');
};
const viewOf = (bytes: Uint8Array) => new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
const u32 = (value: unknown): value is number =>
    typeof value === 'number' && Number.isInteger(value) && value >= 0 && value <= 0xffffffff;

// What a device's subscribe.bin offers: {maxItems, minPeriodMs, minLeaseMs,
// maxLeaseMs, pushBytes, modes} (modes: bit 0 Every, bit 1 Changed).
export function decodeSubscribeCapability(input: PushBytesInput): SubscribeCapability
{
	const bytes = bytesOf(input);
	require(bytes.length === capabilityBytes, 'Subscribe capability length');
	const view = viewOf(bytes);
	require(view.getUint32(0, true) === magic, 'Not a subscribe capability');
	require(view.getUint16(4, true) === version, 'A subscribe version this program does not read');
	const capability = Object.freeze({
		maxItems : view.getUint16(6, true),
		minPeriodMs : view.getUint32(8, true),
		minLeaseMs : view.getUint32(12, true),
		maxLeaseMs : view.getUint32(16, true),
		pushBytes : view.getUint16(20, true),
		modes : view.getUint8(22)
	});
	require(bytes[23] === 0 && capability.maxItems >= 1 && capability.maxItems <= wireMaxItems &&
	            capability.minPeriodMs >= 1 && capability.minLeaseMs >= 1 &&
	            capability.minLeaseMs <= capability.maxLeaseMs &&
	            capability.pushBytes >= headerBytes + 2 && capability.modes !== 0 &&
	            (capability.modes & ~3) === 0,
	        'Subscribe capability field');
	return capability;
}

// What the device checks itself, before a host writes it: a write longer than
// the device takes would end the connection.
const offered = (capability: SubscribeCapability, value: Subscription): boolean =>
    value.ids.length <= capability.maxItems &&
    (capability.modes & (value.mode === SubscriptionMode.Every ? 1 : 2)) !== 0 &&
    value.periodMs >= capability.minPeriodMs && value.leaseMs >= capability.minLeaseMs &&
    value.leaseMs <= capability.maxLeaseMs;

function wellFormed(subscription: Partial<Subscription>): boolean
{
	const {mode, periodMs, heartbeatMs, leaseMs, ids} = subscription;
	if (!Array.isArray(ids) || ids.length > wireMaxItems || !ids.every(u32) ||
	    new Set(ids).size !== ids.length)
		return false;
	if (mode === SubscriptionMode.Off || ids.length === 0)
		return true;
	if ((mode !== SubscriptionMode.Every && mode !== SubscriptionMode.Changed) || !u32(periodMs) ||
	    periodMs === 0 || !u32(leaseMs) || leaseMs === 0 || !u32(heartbeatMs))
		return false;
	return mode === SubscriptionMode.Every ? heartbeatMs === 0 : heartbeatMs >= periodMs;
}

// A subscription's bytes, to write to subscribe.bin: {mode, periodMs,
// heartbeatMs (Changed only, at least the period), leaseMs, ids}.
export function encodeSubscription(subscription: Subscription): Uint8Array
{
	const value = {heartbeatMs : 0, ...subscription};
	require(wellFormed(value), 'Subscription field');
	const off = value.mode === SubscriptionMode.Off || value.ids.length === 0;
	const ids = off ? [] : value.ids;
	const bytes = new Uint8Array(subscriptionHeaderBytes + 4 * ids.length);
	const view = viewOf(bytes);
	view.setUint32(0, magic, true);
	view.setUint16(4, version, true);
	bytes[6] = off ? SubscriptionMode.Off : value.mode;
	if (!off) {
		view.setUint32(8, value.periodMs, true);
		view.setUint32(12, value.heartbeatMs, true);
		view.setUint32(16, value.leaseMs, true);
	}
	view.setUint16(20, ids.length, true);
	ids.forEach((id: number, i: number) => view.setUint32(subscriptionHeaderBytes + 4 * i, id, true));
	return bytes;
}

/** Whether a frame is a push (TEQ1 flags 2): route it apart from replies. */
export function isPush(input: PushBytesInput): boolean
{
	const bytes = bytesOf(input);
	return bytes.length >= headerBytes && viewOf(bytes).getUint32(0, true) === encodedMagic &&
	       bytes[5] === pushFlags;
}

// One push frame: {session, sequence, body}.
export function decodePush(input: PushBytesInput): PushFrame
{
	const bytes = bytesOf(input);
	require(bytes.length >= headerBytes, 'Push frame cut short');
	const view = viewOf(bytes);
	require(view.getUint32(0, true) === encodedMagic && bytes[4] === 1, 'Not a TEQ1 frame');
	const session = view.getUint32(8, true), sequence = view.getUint32(12, true);
	const bodyBytes = view.getUint32(20, true);
	require(bytes[5] === pushFlags && bytes[6] === pushOperation && bytes[7] === 0 &&
	            view.getUint32(16, true) === 0 && view.getUint32(24, true) === 0 &&
	            bytes[28] === 0 && bytes[29] === 0 && bytes[30] === 0 && bytes[31] === 0 &&
	            session !== 0 && sequence !== 0 && bodyBytes >= 2 &&
	            bodyBytes <= wireMaxPushBytes - headerBytes,
	        'Push frame field');
	require(bytes.length - headerBytes === bodyBytes, 'Push frame length');
	return Object.freeze({session, sequence, body : bytes.subarray(headerBytes)});
}

// A push body's Fields, ReadMany records whose ids are the subscription's in
// its order: {items: [{id, status, payload}], heartbeat}.
export function decodePushItems(input: PushBytesInput, ids: readonly number[],
                                mode: SubscriptionModeValue): PushItems
{
	const body = bytesOf(input);
	require(body.length >= 2, 'Push body cut short');
	const view = viewOf(body);
	const count = view.getUint16(0, true);
	require(count <= ids.length && (mode !== SubscriptionMode.Every || count === ids.length),
	        'Push item count');
	const items: PushItem[] = [];
	let cursor = 2, next = 0;
	for (let i = 0; i < count; ++i) {
		require(body.length - cursor >= 8, 'Push item cut short');
		const id = view.getUint32(cursor, true), status = body[cursor + 4],
		      length = view.getUint16(cursor + 6, true);
		while (next < ids.length && ids[next] !== id)
			++next;
		require(next < ids.length && status <= 4 && body[cursor + 5] === 0 &&
		            (status === 0 ? [ 1, 2, 4, 8 ].includes(length) : length === 0),
		        'Push item field');
		++next;
		cursor += 8;
		require(length <= body.length - cursor, 'Push item cut short');
		items.push(Object.freeze({id, status, payload : body.subarray(cursor, cursor + length)}));
		cursor += length;
	}
	require(cursor === body.length, 'Push body length');
	return Object.freeze({items : Object.freeze(items), heartbeat : count === 0});
}

// The host's half of one subscription, as lib/integration/encoded/Subscriber.hpp:
// start(), due(now) -> the subscribe.bin Resource WRITE to send now, sent(now),
// refused(), stop(), onPush(frame). One u32 millisecond clock.
/** The host's half of one subscription; one u32 millisecond clock. */
export class PushSubscriber {
	#wanted: Subscription|null = null;
	#session = 0;
	#file = 0;
	#running = false;
	#writeDue = false;
	#lastWrite = 0;
	#lastSequence = 0;
	#haveSequence = false;

	start(subscription: Subscription, session: number, fileIndex: number): boolean;
	/**
	 * The same held to what the device's subscribe.bin offers: false, and nothing
	 * due, for more Fields than its maxItems, a mode it does not have, a period
	 * shorter than its own or a lease outside its bounds.
	 */
	start(subscription: Subscription, session: number, fileIndex: number,
	      capability: SubscribeCapability): boolean;
	start(subscription: Subscription, session: number, fileIndex: number,
	      capability?: SubscribeCapability): boolean
	{
		const value = {heartbeatMs : 0, ...subscription};
		if (!u32(session) || session === 0 || !u32(fileIndex) ||
		    value.mode === SubscriptionMode.Off || !Array.isArray(value.ids) ||
		    value.ids.length === 0 || !wellFormed(value) ||
		    (capability !== undefined && !offered(capability, value)))
			return false;
		this.#wanted = Object.freeze({...value, ids : Object.freeze([...value.ids ])});
		this.#session = session;
		this.#file = fileIndex;
		this.#running = true;
		this.#writeDue = true;
		this.#haveSequence = false;
		return true;
	}

	stop(): void
	{
		if (!this.#running)
			return;
		this.#running = false;
		this.#writeDue = true;
	}

	refused(): void
	{
		this.#running = false;
		this.#writeDue = false;
	}

	get running(): boolean
	{
		return this.#running;
	}

	get subscription(): Subscription|null
	{
		return this.#wanted;
	}

	/** The subscribe.bin Resource WRITE to send now, or null. */
	// The first write, a renewal at half the lease, or the stop.
	due(now: number): Uint8Array|null
	{
		if (!this.#writeDue && this.#running &&
		    ((now - this.#lastWrite) >>> 0) >= Math.floor(this.#wanted!.leaseMs / 2))
			this.#writeDue = true;
		if (!this.#writeDue)
			return null;
		const payload = encodeSubscription(
		    this.#running ? this.#wanted! :
		                    // An Off subscription carries no period or lease.
		                    {mode : SubscriptionMode.Off, ids : []} as unknown as Subscription);
		const packet = new Uint8Array(16 + payload.length);
		const view = viewOf(packet);
		packet[0] = resourceWrite;
		view.setUint32(1, this.#file, true);
		view.setBigUint64(5, 0n, true);
		packet[13] = 1;
		view.setUint16(14, payload.length, true);
		packet.set(payload, 16);
		return packet;
	}

	sent(now: number): void
	{
		this.#writeDue = false;
		this.#lastWrite = now >>> 0;
	}

	// One push: {status, items, sequence, missed, heartbeat}; its Fields borrow the frame.
	onPush(frame: PushBytesInput): PushEvent
	{
		let push: PushFrame;
		try {
			push = decodePush(frame);
		} catch {
			return Object.freeze({status : PushStatus.Malformed});
		}
		if (!this.#running || push.session !== this.#session)
			return Object.freeze({status : PushStatus.NotOurs});
		if (this.#haveSequence && ((push.sequence - this.#lastSequence) | 0) <= 0)
			return Object.freeze({status : PushStatus.Stale});
		let decoded: PushItems;
		try {
			decoded = decodePushItems(push.body, this.#wanted!.ids, this.#wanted!.mode);
		} catch {
			return Object.freeze({status : PushStatus.Malformed});
		}
		const missed = this.#haveSequence ? ((push.sequence - this.#lastSequence - 1) >>> 0) : 0;
		this.#lastSequence = push.sequence;
		this.#haveSequence = true;
		return Object.freeze({
			status : PushStatus.Ok,
			items : decoded.items,
			sequence : push.sequence,
			missed,
			heartbeat : decoded.heartbeat
		});
	}
}
