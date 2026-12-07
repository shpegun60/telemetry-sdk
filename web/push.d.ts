/* Device-pushed values in the web runtime: subscribe.bin and push frames (doc/DevicePushedValues.md). MIT. */
export const subscribePath: '/telemetry/subscribe.bin';
export const SubscriptionMode: Readonly<{Off: 0; Every: 1; Changed: 2}>;
export type SubscriptionModeValue = 0|1|2;
export const PushStatus: Readonly<{Ok: 'ok'; NotOurs: 'notOurs'; Malformed: 'malformed'; Stale: 'stale'}>;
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

export function decodeSubscribeCapability(input: PushBytesInput): SubscribeCapability;
export function encodeSubscription(subscription: Subscription): Uint8Array;
/** Whether a frame is a push (TEQ1 flags 2): route it apart from replies. */
export function isPush(input: PushBytesInput): boolean;
export function decodePush(input: PushBytesInput): PushFrame;
export function decodePushItems(input: PushBytesInput, ids: readonly number[], mode: SubscriptionModeValue): PushItems;

/** The host's half of one subscription; one u32 millisecond clock. */
export class PushSubscriber {
	start(subscription: Subscription, session: number, fileIndex: number): boolean;
	stop(): void;
	refused(): void;
	readonly running: boolean;
	readonly subscription: Subscription|null;
	/** The subscribe.bin Resource WRITE to send now, or null. */
	due(now: number): Uint8Array|null;
	sent(now: number): void;
	onPush(frame: PushBytesInput): PushEvent;
}
