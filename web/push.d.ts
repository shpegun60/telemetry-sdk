import { type RuntimeSchema } from './telemetry.js';
export declare const subscribePath: "/telemetry/subscribe.bin";
export declare const SubscriptionMode: Readonly<{
    readonly Off: 0;
    readonly Every: 1;
    readonly Changed: 2;
}>;
export type SubscriptionModeValue = 0 | 1 | 2;
export declare const PushStatus: Readonly<{
    readonly Ok: "ok";
    readonly NotOurs: "notOurs";
    readonly Malformed: "malformed";
    readonly Stale: "stale";
}>;
export type PushStatusValue = 'ok' | 'notOurs' | 'malformed' | 'stale';
type PushBytesInput = Uint8Array | ArrayBuffer | ArrayBufferView;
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
    /** How many lists at once, for a device since SDK 1.8.0; absent for one built before. */
    readonly lists?: number;
    /** The longest piece of a list in one write. */
    readonly pieceBytes?: number;
    /** The largest Field of which a member or an element may be pushed. */
    readonly partBytes?: number;
}
/**
 * What a host writes: heartbeatMs only for Changed, at least the period. All values come again each
 * heartbeat, so an old one stands no longer when a push was lost; a device built before SDK 1.8.0
 * sends an empty push instead.
 */
export interface Subscription {
    readonly mode: SubscriptionModeValue;
    readonly periodMs: number;
    readonly heartbeatMs?: number;
    readonly leaseMs: number;
    readonly ids: readonly number[];
    /**
     * The description that says how wide these Fields are, which a list has to know; needed only
     * where a page has parsed two that differ. May still change.
     */
    readonly model?: RuntimeSchema;
}
/**
 * One value to watch: some bytes of a Field's value. watchItems() makes them; decode a
 * payload with decodeValue(model, item.typeId, payload). May still change.
 */
export interface WatchItem {
    readonly id: number;
    readonly first: number;
    readonly bytes: number;
    /** The bytes of the whole Field. */
    readonly of: number;
    readonly typeId: number;
}
/** The same as Subscription by items, members and elements among them. May still change. */
export interface ListSubscription extends Omit<Subscription, 'ids' | 'model'> {
    readonly items: readonly WatchItem[];
}
/** A Field as the generator writes it: adc.channel1.Gain. */
export interface WatchedField {
    readonly id: number;
    readonly path: string;
    readonly valueTypeId: number;
    readonly read: {
        readonly responseBytes: number;
        readonly readManyScalar?: number;
    };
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
    /** Its place among the ids or items of the subscription. May still change. */
    readonly index: number;
}
export interface PushItems {
    readonly items: readonly PushItem[];
    readonly heartbeat: boolean;
}
export type PushEvent = {
    readonly status: 'notOurs' | 'malformed' | 'stale';
} | {
    readonly status: 'ok';
    readonly items: readonly PushItem[];
    readonly sequence: number;
    /** Pushes lost or skipped since the last one taken. */
    readonly missed: number;
    /** Nothing changed: of a device built before SDK 1.8.0. One since sends all values then. */
    readonly heartbeat: boolean;
    /** The device's own milliseconds as it read the values, since SDK 1.8.0. */
    readonly deviceMs?: number;
};
export declare function decodeSubscribeCapability(input: PushBytesInput): SubscribeCapability;
export declare function encodeSubscription(subscription: Subscription): Uint8Array;
/** Whether a frame is a push (TEQ1 flags 2): route it apart from replies. */
export declare function isPush(input: PushBytesInput): boolean;
export declare function decodePush(input: PushBytesInput): PushFrame;
export declare function decodePushItems(input: PushBytesInput, ids: readonly number[], mode: SubscriptionModeValue): PushItems;
/**
 * The values at these paths, for PushSubscriber.start({items, ...}): "adc/Ua",
 * "scope/Samples[3]", or Fields of generated code. Throws, naming the path. May still change.
 */
export declare function watchItems(model: RuntimeSchema, paths: readonly string[]): readonly WatchItem[];
export declare function watchItems(fields: readonly WatchedField[]): readonly WatchItem[];
/**
 * The host's half of one watch; one u32 millisecond clock. Send what due() gives in its order: a
 * long list is several writes, one each time it is asked.
 */
export declare class PushSubscriber {
    #private;
    start(subscription: Subscription, session: number, fileIndex: number): boolean;
    /**
     * The same held to what the device's subscribe.bin offers: false, and nothing
     * due, for more Fields than its maxItems, a mode it does not have, a period
     * shorter than its own or a lease outside its bounds.
     */
    start(subscription: Subscription, session: number, fileIndex: number, capability: SubscribeCapability): boolean;
    /** By items of watchItems(), members and elements too. May still change. */
    start(subscription: ListSubscription, session: number, fileIndex: number, capability: SubscribeCapability): boolean;
    stop(): void;
    /**
     * The device's answer to the last write was not Ok: the watch is over, and problem says so.
     * The lease of a list that it knows no more: the list is due once again, and the watch goes on.
     * Not for the answer to a write of before the last start(), which is not about this watch.
     */
    refused(): void;
    get running(): boolean;
    get subscription(): Subscription | null;
    /** Why start() gave false, or the device refused, in words; '' of a watch that goes on. May still change. */
    get problem(): string;
    /** The subscribe.bin Resource WRITE to send now, or null. */
    due(now: number): Uint8Array | null;
    sent(now: number): void;
    onPush(frame: PushBytesInput): PushEvent;
}
export {};
