import type { ByteInput } from '../lib/client/web/Client.js';
export declare const TypeKind: Readonly<{
    readonly Void: 0;
    readonly Scalar: 1;
    readonly Enum: 2;
    readonly Struct: 3;
    readonly Array: 4;
}>;
/** The message of the one refusal of a descriptor v3.0 (header minor 0). */
export declare const versionRefusal: string;
export interface Limits {
    readonly descriptorBytes: number;
    readonly typeCount: number;
    readonly structMembers: number;
    readonly arrayElements: number;
    readonly stringBytes: number;
    readonly enumEntries: number;
    readonly catalogCount: number;
    readonly endpointCount: number;
    readonly valueWireBytes: number;
    readonly typeDepth: number;
    readonly expandedValueNodes: number;
    /** Group-tree ceilings; hosts default to 255 levels and 4096-byte names and paths. */
    readonly groupDepth: number;
    readonly nameBytes: number;
    readonly pathBytes: number;
}
export declare const defaultLimits: Limits;
export declare class TelemetryFormatError extends Error {
    problem?: IdentityProblem;
    constructor(reason: string);
}
interface TypeBase {
    readonly id: number;
    readonly wireBytes: number;
    readonly depth: number;
    readonly nodes: number;
    readonly offset: number;
}
export interface RuntimeEnumEntry {
    readonly code: number | bigint;
    readonly name: string;
}
/** A value's declared range, both bounds included; BigInt for 64-bit integers. */
export interface ValueRange {
    readonly low: number | bigint;
    readonly high: number | bigint;
}
/** What a device declares for a value: range, unit, default and more; each absent when not declared. */
export interface ValueLimits {
    readonly range?: ValueRange;
    /** UTF-8, at most 32 bytes. */
    readonly unit?: string;
    /** The increment an editor moves the value by; above zero (VL-2). */
    readonly step?: number | bigint;
    /** How many digits behind the point to show of a float, 0 to 9. The value is whole. May still change. */
    readonly decimals?: number;
    /** Decoded as decodeValue decodes the value's type. */
    readonly defaultValue?: unknown;
}
export interface RuntimeStructMember extends ValueLimits {
    readonly typeId: number;
    readonly name: string;
}
export type RuntimeType = TypeBase & ({
    readonly kind: 0;
} | {
    readonly kind: 1;
    readonly scalarCode: 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11;
} | {
    readonly kind: 2;
    /** Unique type name; absent when the enum is unnamed. */
    readonly name?: string;
    readonly underlyingTypeId: number;
    readonly entries: readonly RuntimeEnumEntry[];
} | {
    readonly kind: 3;
    /** Unique type name; absent when the struct is unnamed. */
    readonly name?: string;
    readonly members: readonly RuntimeStructMember[];
} | {
    readonly kind: 4;
    readonly elementTypeId: number;
    readonly elementCount: number;
});
export interface Catalog {
    readonly group: number;
    readonly first: number;
    readonly count: number;
    readonly name: string;
    readonly offset: number;
}
interface EndpointBase {
    readonly id: number;
    readonly name: string;
    readonly offset: number;
}
export interface RuntimeField extends EndpointBase, ValueLimits {
    readonly typeId: number;
    readonly capabilities: 1 | 3;
}
/** What a person is to be asked before a Command or a Service is called. May still change. */
export interface AskBefore {
    /** The device's own sentence; empty where it has none, and the person is asked all the same. */
    readonly text: string;
}
export interface RuntimeCommand extends EndpointBase {
    readonly requestTypeId: number;
    /**
     * It is no lock: nothing here asks, and the device carries out a call that comes. Present where the person is to
     * be asked first, so `if (command.ask)` is the question whether, also where the device has no sentence for it. It
     * guards against a slip of the hand. May still change.
     */
    readonly ask?: AskBefore;
}
export interface RuntimeService extends RuntimeCommand {
    readonly responseTypeId: number;
}
/** One group of a GroupTree descriptor, in pre-order. */
export interface RuntimeGroup {
    readonly index: number;
    readonly name: string;
    readonly depth: number;
    /** The parent group's index; undefined at a root. */
    readonly parent: number | undefined;
    /** group/.../group */
    readonly path: string;
    readonly fieldCount: number;
    readonly commandCount: number;
    readonly serviceCount: number;
    readonly firstField: number;
    readonly firstCommand: number;
    readonly firstService: number;
    readonly offset: number;
}
declare const validatedModel: unique symbol;
export interface RuntimeSchema {
    readonly [validatedModel]: true;
    readonly fingerprint: bigint;
    readonly byteLength: number;
    /** The descriptor minor: always 1 (v3.1); a v3.0 descriptor is refused. */
    readonly minor: 1;
    /** GroupTree mode: one shared tree of groups replaces the family catalogs. */
    readonly groupTree: boolean;
    /** The tree's groups in pre-order; undefined for a flat descriptor. */
    readonly groups: readonly RuntimeGroup[] | undefined;
    readonly types: readonly RuntimeType[];
    readonly fieldCatalogs: readonly Catalog[];
    readonly commandCatalogs: readonly Catalog[];
    readonly serviceCatalogs: readonly Catalog[];
    readonly fields: readonly RuntimeField[];
    readonly commands: readonly RuntimeCommand[];
    readonly services: readonly RuntimeService[];
}
export interface EndpointMatch {
    /** 0 Field, 1 Command, 2 Service. */
    readonly category: 0 | 1 | 2;
    readonly endpoint: RuntimeField | RuntimeCommand | RuntimeService;
    /** The .member and [i] suffix after the endpoint, '' for the endpoint itself. */
    readonly member: string;
}
export type IdentityProblem = 'Empty' | 'Truncated' | 'Magic' | 'Version' | 'Flags' | 'Size' | 'Texts' | 'Id' | 'Text';
export declare function descriptorFingerprint(input: ByteInput): bigint;
/** A flat name as one path segment: / . [ ] and backslash escaped with a backslash. */
export declare function escapePathSegment(name: string): string;
export declare function parseDescriptor(input: ByteInput, overrides?: Partial<Limits>): RuntimeSchema;
/**
 * How many bytes the value of each of these Fields has; undefined when no description parsed
 * here has them all, or two that do say otherwise. May still change.
 */
export declare function fieldBytes(ids: readonly number[], model?: RuntimeSchema): readonly number[] | undefined;
/** The Enum/Struct with this unique type name, or undefined. */
export declare function findType(model: RuntimeSchema, name: string): RuntimeType | undefined;
/** The group of a GroupTree descriptor at group/.../group, or undefined. */
export declare function findGroup(model: RuntimeSchema, path: string): RuntimeGroup | undefined;
/** The endpoint at group/.../endpoint[.member][[i]], or undefined (unknown or ambiguous). */
export declare function findEndpoint(model: RuntimeSchema, path: string): EndpointMatch | undefined;
/**
 * The range, unit and default declared for the value at a path - a Field, or a member or an
 * element of one; undefined for a path that names nothing. An element has its array's range
 * and unit and its part of the default.
 */
export declare function valueLimits(model: RuntimeSchema, path: string): ValueLimits | undefined;
/**
 * The same for a value no path names, from its type: a member or an element, 'voltage' or
 * 'phase[1].rms' - a Service's reply is typeLimits(model, service.responseTypeId, 'voltage').
 */
export declare function typeLimits(model: RuntimeSchema, typeId: number, member?: string): ValueLimits | undefined;
/** group/.../endpoint in a tree, escaped group/endpoint in a flat descriptor. */
export declare function endpointPath(model: RuntimeSchema, category: 0 | 1 | 2, endpoint: RuntimeField | RuntimeCommand | RuntimeService): string;
export declare function matchesDescriptorHeader(model: RuntimeSchema, input: ByteInput): boolean;
export declare function encodeValue(model: RuntimeSchema, typeId: number, value: unknown): Uint8Array;
/** Preserve original IEEE NaN wire bits when the corresponding edited leaf remains NaN. */
export declare function encodeValuePreserving(model: RuntimeSchema, typeId: number, value: unknown, originalPayload: ByteInput): Uint8Array;
export declare function decodeValue(model: RuntimeSchema, typeId: number, input: ByteInput): unknown;
export declare const encodeFieldWrite: (model: RuntimeSchema, id: number, value: unknown) => Uint8Array;
export declare const decodeFieldValue: (model: RuntimeSchema, id: number, input: ByteInput) => unknown;
export declare const encodeCommandRequest: (model: RuntimeSchema, id: number, value?: unknown) => Uint8Array;
export declare const encodeServiceRequest: (model: RuntimeSchema, id: number, value?: unknown) => Uint8Array;
export declare const decodeServiceResponse: (model: RuntimeSchema, id: number, input: ByteInput) => unknown;
export declare function decodeValues(model: RuntimeSchema, input: ByteInput): {
    readonly id: number;
    readonly status: 0 | 1;
    readonly value: unknown;
}[];
export declare const identityPath: "/telemetry/identity.bin";
export declare const identityMaxText: 64;
export declare const identityMaxBytes: 512;
export declare function decodeIdentity(input: ByteInput): {
    readonly id: string;
    readonly name: string;
    readonly model: string;
    readonly firmware: string;
};
export declare class DescriptorCache {
    #private;
    constructor(capacity?: number);
    load(input: ByteInput, limits?: Partial<Limits>): RuntimeSchema;
    clear(): void;
    get size(): number;
    get capacity(): number;
}
export {};
