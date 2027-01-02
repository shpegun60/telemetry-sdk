/*
 * Validate structural telemetry descriptor v3.1 and encode its exact payload types.
 *
 * One checked model supplies immutable shapes and private endpoint indexes to all
 * payload operations. Descriptor input is copied; decoded values own their data,
 * U64/S64 stay BigInt, and callers own framing, status envelopes and session policy.
 * Type names appear as type.name on Enum/Struct; attribute areas are validated
 * and skipped, so they never change the model. A v3.0 descriptor (minor 0) is
 * refused with versionRefusal.
 *
 * Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 */
export const TypeKind = Object.freeze({ Void: 0, Scalar: 1, Enum: 2, Struct: 3, Array: 4 });
// The one refusal of a descriptor v3.0 (header minor 0), worded as the C++
// (ParseError::Version) and Python decoders word it.
/** The message of the one refusal of a descriptor v3.0 (header minor 0). */
export const versionRefusal = 'Descriptor v3.0 is not supported: this SDK reads descriptor v3.1 only';
export const defaultLimits = Object.freeze({
    descriptorBytes: 4194304,
    typeCount: 4096,
    structMembers: 256,
    arrayElements: 65536,
    stringBytes: 4096,
    enumEntries: 65536,
    catalogCount: 65536,
    endpointCount: 65536,
    valueWireBytes: 1048576,
    typeDepth: 32,
    expandedValueNodes: 262144,
    // Group-tree ceilings: hosts are lenient (a producer's defaults are 8/64/256).
    groupDepth: 255,
    nameBytes: 4096,
    pathBytes: 4096,
});
// Public format refusal for malformed bytes or an unrepresentable caller value.
// Public methods:
// - constructor(): Explain format refusal.
export class TelemetryFormatError extends Error {
    constructor(reason) {
        super(reason);
        this.name = 'TelemetryFormatError';
    }
}
const require = (condition, reason) => {
    if (!condition)
        throw new TelemetryFormatError(reason);
};
const utf8 = new TextDecoder('utf-8', { fatal: true, ignoreBOM: true });
const schemas = new WeakMap();
const scalarWidths = [0, 1, 1, 1, 2, 2, 4, 4, 8, 8, 4, 8];
const signedCodes = new Set([3, 5, 7, 9]);
const u32Max = 0xffffffff;
const typeNamed = 1; // Type prefix typeFlags bit 0
const recordAttributes = 1; // record header flags bit 0
const attributeHeaderBytes = 5; // attribute: u8 tag, u32 length
const rangeTag = 0x01; // SDK advisory tags with a contract (WireV3, value limits and ask)
const unitTag = 0x02;
const defaultTag = 0x03;
const stepTag = 0x04;
const askTag = 0x05;
const decimalsTag = 0x06;
const maxUnitBytes = 32;
const maxAskBytes = 120;
const maxDecimals = 9;
const headerGroupTree = 1; // descriptor header flags bit 0
const groupCategory = 0; // group record category
const pathCharacters = /[/.[\]\\]/;
const utf8Length = (text) => new TextEncoder().encode(text).length;
// Preserve a view's byte offset/length. The result borrows input unless the
// public operation explicitly snapshots it before retaining descriptor data.
function bytesOf(input) {
    if (input instanceof ArrayBuffer)
        return new Uint8Array(input);
    if (ArrayBuffer.isView(input))
        return new Uint8Array(input.buffer, input.byteOffset, input.byteLength);
    throw new TelemetryFormatError('Expected an ArrayBuffer or byte view');
}
function limitsFor(overrides) {
    const limits = { ...defaultLimits };
    for (const [key, value] of Object.entries(overrides)) {
        require(Object.hasOwn(defaultLimits, key), 'Unknown resource ceiling');
        require(Number.isSafeInteger(value) && value >= 0 &&
            value <= defaultLimits[key], 'Resource ceilings may only tighten the default profile');
        limits[key] = value;
    }
    return limits;
}
function freezeShape(value) {
    if (value && typeof value === 'object') {
        for (const item of Object.values(value))
            freezeShape(item);
        Object.freeze(value);
    }
    return value;
}
// Hash once when loading a descriptor. The stored fingerprint bytes are zero
// during hashing, exactly as in the producer. No value/packet hash is invented.
export function descriptorFingerprint(input) {
    const bytes = bytesOf(input);
    let hash = 0xcbf29ce484222325n;
    for (let i = 0; i < bytes.length; ++i) {
        const byte = i >= 16 && i < 24 ? 0 : bytes[i];
        hash = BigInt.asUintN(64, (hash ^ BigInt(byte)) * 0x100000001b3n);
    }
    return hash;
}
// A reader owns one bounded cursor into borrowed bytes. Child record readers
// cannot consume neighboring records; take() refuses before advancing on failure.
// Public methods:
// - constructor(): Borrow bounded bytes.
// - take(): Advance checked cursor.
// - u8(): Read byte value.
// - u16(): Read LE integer.
// - u32(): Read LE integer.
// - u64(): Read LE BigInt.
// - zeros(): Check reserved bytes.
// - text(): Decode bounded UTF8.
// - record(): Borrow bounded record.
// - done(): Check exact consumption or skip a validated attribute area.
class Reader {
    bytes;
    view;
    pos;
    end;
    // The Limits at first; after done() the record's attribute items {tag, start, length}.
    limits;
    attributes;
    constructor(bytes, begin, end, limits) {
        this.bytes = bytes;
        this.view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
        this.pos = begin;
        this.end = end;
        this.limits = limits;
        this.attributes = false;
    }
    take(count) {
        require(count <= this.end - this.pos, 'Truncated record');
        const start = this.pos;
        this.pos += count;
        return start;
    }
    u8() {
        return this.view.getUint8(this.take(1));
    }
    u16() {
        return this.view.getUint16(this.take(2), true);
    }
    u32() {
        return this.view.getUint32(this.take(4), true);
    }
    u64() {
        return this.view.getBigUint64(this.take(8), true);
    }
    zeros(count) {
        const start = this.take(count);
        for (let i = 0; i < count; ++i)
            require(this.bytes[start + i] === 0, 'Nonzero reserved bytes');
    }
    text() {
        const count = this.u32();
        require(count > 0 && count <= this.limits.stringBytes, 'String budget');
        const start = this.take(count);
        const raw = this.bytes.subarray(start, start + count);
        require(!raw.includes(0), 'Embedded NUL');
        try {
            return utf8.decode(raw);
        }
        catch {
            throw new TelemetryFormatError('Invalid UTF-8');
        }
    }
    record(kind) {
        const offset = this.pos;
        require(this.u8() === kind, 'Record kind/order');
        require(this.u8() === 1, 'Record version');
        // The record flags define bit 0 (attribute area) only.
        const flags = this.u16();
        require(flags === 0 || flags === recordAttributes, 'Nonzero reserved bytes');
        const count = this.u32();
        const start = this.take(count);
        const row = new Reader(this.bytes, start, start + count, this.limits);
        row.offset = offset;
        row.attributes = flags === recordAttributes;
        return row;
    }
    // Without an attribute area the payload ends exactly here. With one, it runs
    // to the record end as {u8 tag, u32 length, value} with tags strictly
    // ascending; each value describes the whole record and is skipped by its
    // length. Advisory/application tags are validated and skipped.
    done() {
        if (!this.attributes) {
            require(this.pos === this.end, 'Extra or missing payload bytes');
            return;
        }
        require(this.pos < this.end, 'Attribute flag without attribute');
        let previous = -1;
        // The SDK's tags are kept for the record's own checks.
        this.limits = [];
        while (this.pos < this.end) {
            require(this.end - this.pos >= attributeHeaderBytes, 'Attribute header cut short');
            const tag = this.u8();
            const length = this.u32();
            require(length <= this.end - this.pos, 'Attribute value past the record');
            if (tag >= rangeTag && tag <= decimalsTag)
                this.limits.push({ tag, start: this.pos, length });
            this.pos += length;
            require(tag > previous, 'Attribute tag out of order or repeated');
            previous = tag;
            const category = attributeTagClass(tag);
            require(category !== 'reserved', 'Reserved attribute tag');
            // No critical tag is defined yet, so every critical tag is unknown here.
            require(category !== 'critical', 'Unknown critical attribute tag');
        }
    }
}
// Range and Unit apply to a number (a scalar other than bool) or an array
// of numbers; the number's scalar code, or 0.
function numberCode(types, typeId) {
    let type = types[typeId];
    if (type?.kind === TypeKind.Array)
        type = types[type.elementTypeId];
    return type?.kind === TypeKind.Scalar && type.scalarCode !== 1 ? type.scalarCode : 0;
}
// A default's bytes must be a valid value: bool 0/1 and enum codes of the
// dictionary, through arrays and structs.
function validLimitValue(types, type, view, offset) {
    switch (type.kind) {
        case TypeKind.Scalar:
            if (type.scalarCode === 1)
                require(view.getUint8(offset) <= 1, 'Value limits: default not a value of its type');
            return;
        case TypeKind.Enum: {
            const code = readScalar(view, offset, types[type.underlyingTypeId].scalarCode);
            require(type.entries.some((entry) => entry.code === code), 'Value limits: default not a value of its type');
            return;
        }
        case TypeKind.Array: {
            const child = types[type.elementTypeId];
            for (let i = 0; i < type.elementCount; ++i)
                validLimitValue(types, child, view, offset + i * child.wireBytes);
            return;
        }
        case TypeKind.Struct:
            for (const member of type.members) {
                const child = types[member.typeId];
                validLimitValue(types, child, view, offset);
                offset += child.wireBytes;
            }
    }
}
// UTF-8 without a control character; what: the words of the refusal before "with" or "that is".
function plainText(raw, what) {
    require(!raw.some(c => c < 0x20 || c === 0x7f), what + ' with a control character');
    try {
        return utf8.decode(raw);
    }
    catch {
        throw new TelemetryFormatError(what + ' that is not UTF-8');
    }
}
// One item of one tag for a value of typeId, read at offset: its size and
// what it holds. Refuses an item that does not fit the type.
function limitItem(types, tag, typeId, view, offset, end) {
    const type = types[typeId];
    if (tag === rangeTag) {
        const code = numberCode(types, typeId);
        require(code !== 0, 'Value limits: a range on a value that is not a number');
        const width = scalarWidths[code];
        require(offset + 2 * width <= end, 'Value limits: item past its attribute');
        const low = readScalar(view, offset, code), high = readScalar(view, offset + width, code);
        require(typeof low !== 'number' || (Number.isFinite(low) && Number.isFinite(high)), 'Value limits: a bound that is not finite');
        require(low <= high, 'Value limits: low above high');
        return { size: 2 * width, range: { low, high }, code };
    }
    if (tag === stepTag) {
        const code = numberCode(types, typeId);
        require(code !== 0, 'Value limits: a step on a value that is not a number');
        const width = scalarWidths[code];
        require(offset + width <= end, 'Value limits: item past its attribute');
        const step = readScalar(view, offset, code);
        require(typeof step !== 'number' || Number.isFinite(step), 'Value limits: a step that is not finite');
        require(step > 0, 'Value limits: a step that is not above zero');
        return { size: width, step };
    }
    if (tag === unitTag) {
        require(numberCode(types, typeId) !== 0, 'Value limits: a unit on a value that is not a number');
        require(offset + 4 <= end, 'Value limits: item past its attribute');
        const length = view.getUint32(offset, true);
        require(length >= 1 && length <= maxUnitBytes && offset + 4 + length <= end, 'Value limits: a unit of 1 to 32 bytes');
        const raw = new Uint8Array(view.buffer, view.byteOffset + offset + 4, length);
        return { size: 4 + length, unit: plainText(raw, 'Value limits: a unit') };
    }
    if (tag === decimalsTag) {
        require([10, 11].includes(numberCode(types, typeId)), 'Value limits: decimals of a value that is not a float');
        require(offset + 1 <= end, 'Value limits: item past its attribute');
        const decimals = view.getUint8(offset);
        require(decimals <= maxDecimals, 'Value limits: 0 to 9 decimals');
        return { size: 1, decimals };
    }
    require(offset + type.wireBytes <= end, 'Value limits: item past its attribute');
    validLimitValue(types, type, view, offset);
    return { size: type.wireBytes, defaultValue: decodeAt({ types }, type, view, offset) };
}
// Every number of a default inside the range.
function defaultInside(value, range) {
    const values = Array.isArray(value) ? value : [value];
    return values.every(v => v >= range.low && v <= range.high);
}
// What one item holds, beside what its Field or its member has already.
function keepItem(owner, item) {
    for (const part of ['range', 'unit', 'step', 'decimals', 'defaultValue'])
        if (part in item)
            owner[part] = item[part];
}
// The sentence a Command's or a Service's record asks before it is called; no value's tag is there.
function askOf(row) {
    require(row.limits.every((item) => item.tag === askTag), 'Value limits on a Command or Service');
    if (row.limits.length === 0)
        return undefined;
    const { start, length } = row.limits[0];
    require(length <= maxAskBytes, 'Ask: a sentence of at most 120 bytes');
    return { text: plainText(row.bytes.subarray(start, start + length), 'Ask: a sentence') };
}
// Ask has no place on a Type or a Field.
function notAsked(row) {
    require(row.limits.every((item) => item.tag !== askTag), 'Ask: on a Type or a Field');
}
// A Field record's limits: each value is one item of the Field's type.
function fieldLimits(types, endpoint, row) {
    for (const { tag, start, length } of row.limits) {
        require(tag !== defaultTag || types[endpoint.typeId].kind !== TypeKind.Struct, 'Value limits: a default on a struct Field');
        const item = limitItem(types, tag, endpoint.typeId, row.view, start, start + length);
        require(item.size === length, 'Value limits: attribute length');
        keepItem(endpoint, item);
    }
    if (endpoint.range && 'defaultValue' in endpoint)
        require(defaultInside(endpoint.defaultValue, endpoint.range), 'Value limits: default outside its range');
}
// A Struct Type record's limits: a member bitmap, then one item per member set.
function structLimits(types, type, row) {
    const count = type.members.length;
    const bitmapBytes = Math.ceil(count / 8);
    for (const { tag, start, length } of row.limits) {
        require(bitmapBytes > 0 && length >= bitmapBytes, 'Value limits: member bitmap');
        const bitmap = row.bytes.subarray(start, start + bitmapBytes);
        require(bitmap.some(b => b !== 0), 'Value limits: an empty member bitmap');
        require(count % 8 === 0 || (bitmap[bitmapBytes - 1] >> (count % 8)) === 0, 'Value limits: a bit past the last member');
        let at = start + bitmapBytes;
        type.members.forEach((member, index) => {
            if (!((bitmap[index >> 3] >> (index & 7)) & 1))
                return;
            const item = limitItem(types, tag, member.typeId, row.view, at, start + length);
            at += item.size;
            keepItem(member, item);
        });
        require(at === start + length, 'Value limits: attribute length');
    }
    for (const member of type.members)
        if (member.range && 'defaultValue' in member)
            require(defaultInside(member.defaultValue, member.range), 'Value limits: default outside its range');
}
// Type names are [scope "::"] name: at most one "::", each part nonempty
// and without ':' or the path characters / . [ ] \\.
function typeNameShapeValid(name) {
    const separator = name.indexOf('::');
    const parts = separator < 0 ? [name] : [name.slice(0, separator), name.slice(separator + 2)];
    return parts.every(part => part.length > 0 && !/[:/.[\]\\]/.test(part));
}
// A group or endpoint name of a tree is a path segment: no / . [ ] or backslash.
const treeNameValid = (name) => !pathCharacters.test(name);
// A flat descriptor's name in a path: a backslash before / . [ ] and backslash.
/** A flat name as one path segment: / . [ ] and backslash escaped with a backslash. */
export function escapePathSegment(name) {
    return name.replace(/[/.[\]\\]/g, c => '\\' + c);
}
// group/.../endpoint then .member and [i]: the segments up to the first
// unescaped '.' or '[', and the member suffix. undefined if malformed.
function splitPath(path) {
    if (typeof path !== 'string')
        return undefined;
    const segments = [];
    let current = '', i = 0;
    for (; i < path.length; ++i) {
        const c = path[i];
        if (c === '\\') {
            if (i + 1 === path.length)
                return undefined;
            current += path[++i];
        }
        else if (c === '/') {
            if (current === '')
                return undefined;
            segments.push(current);
            current = '';
        }
        else if (c === '.' || c === '[') {
            break;
        }
        else if (c === ']') {
            return undefined;
        }
        else {
            current += c;
        }
    }
    if (current === '')
        return undefined;
    segments.push(current);
    return { segments, member: path.slice(i) };
}
// u8 attribute tag ranges: SDK advisory, application, critical; 0x00, 0x80
// and 0xC0..0xFF are reserved.
function attributeTagClass(tag) {
    if (tag >= 0x01 && tag <= 0x3f)
        return 'advisory';
    if (tag >= 0x40 && tag <= 0x7f)
        return 'application';
    if (tag >= 0x81 && tag <= 0xbf)
        return 'critical';
    return 'reserved';
}
// Only this parser creates a model accepted by the codecs. Arrays and rows
// are frozen; the lookup Maps are private, so callers cannot alter references
// or resource bounds after validation. Input byte storage is not retained.
export function parseDescriptor(input, overrides = {}) {
    const limits = limitsFor(overrides);
    const source = bytesOf(input);
    require(source.length >= 64 && source.length <= limits.descriptorBytes, 'Descriptor budget');
    const bytes = source.slice();
    const header = new Reader(bytes, 0, 64, limits);
    require(header.u32() === 0x33534454, 'Descriptor magic'); // TDS3, LE
    require(header.u16() === 3, 'Descriptor version');
    // Descriptor v3.0 (minor 0) has a refusal of its own; any other minor but
    // v3.1's is an unknown version.
    const minor = header.u16();
    require(minor !== 0, versionRefusal);
    require(minor === 1, 'Descriptor version');
    require(header.u16() === 64, 'Header size/flags');
    // The header flags define bit 0, GroupTree, only.
    const headerFlags = header.u16();
    require(headerFlags === 0 || headerFlags === headerGroupTree, 'Header size/flags');
    const tree = headerFlags === headerGroupTree;
    const total = header.u32();
    const fingerprint = header.u64();
    const typeCount = header.u32();
    const catalogsCount = [], endpointsCount = [];
    for (let i = 0; i < 3; ++i) {
        catalogsCount.push(header.u32());
        endpointsCount.push(header.u32());
    }
    const typesOffset = header.u32();
    const catalogsOffset = header.u32();
    const endpointsOffset = header.u32();
    const sum = (values) => values.reduce((a, b) => a + b, 0);
    require(total === bytes.length, 'Total length');
    require(typeCount >= 12 && typeCount <= limits.typeCount, 'Type budget');
    // In a tree every family's catalog count is the group count G.
    require(!tree ||
        (catalogsCount[0] === catalogsCount[1] && catalogsCount[1] === catalogsCount[2]), 'Group tree catalog counts differ');
    const records = tree ? catalogsCount[0] : sum(catalogsCount);
    require(records <= limits.catalogCount, 'Catalog budget');
    require(sum(endpointsCount) <= limits.endpointCount, 'Endpoint budget');
    require(catalogsCount.every(count => count <= 65536), 'Group index capacity');
    require(typesOffset === 64 && typesOffset <= catalogsOffset &&
        catalogsOffset <= endpointsOffset && endpointsOffset <= total, 'Section offsets');
    require(typeCount * 20 <= catalogsOffset - typesOffset, 'Type count/bytes');
    require(records * 29 <= endpointsOffset - catalogsOffset, 'Catalog count/bytes');
    require(sum(endpointsCount) * 21 <= total - endpointsOffset, 'Endpoint count/bytes');
    require(fingerprint === descriptorFingerprint(bytes), 'Descriptor fingerprint');
    const types = [];
    const typeNames = new Set();
    let enumCount = 0;
    const reference = (id, current) => {
        require(id > 0 && id < current, 'Backward non-Void type reference');
        return types[id];
    };
    let reader = new Reader(bytes, typesOffset, catalogsOffset, limits);
    for (let i = 0; i < typeCount; ++i) {
        const row = reader.record(1);
        require(row.u32() === i, 'Positional type ID');
        const kind = row.u8();
        const typeFlags = row.u8();
        require(typeFlags === 0 || typeFlags === typeNamed, 'Nonzero reserved bytes');
        row.zeros(2);
        const wireBytes = row.u32();
        require(wireBytes <= limits.valueWireBytes, 'Value wire budget');
        require((i === 0 && kind === 0) || (i > 0 && i < 12 && kind === 1) ||
            (i >= 12 && kind >= 2 && kind <= 4), 'Type kind/builtin position');
        require(!row.attributes || kind >= 2, 'Attributes on Void/Scalar type record');
        const type = { id: i, kind, wireBytes, depth: 0, nodes: 0, offset: row.offset };
        if (typeFlags === typeNamed) {
            require(kind === TypeKind.Enum || kind === TypeKind.Struct, 'Type name on a type other than Enum/Struct');
            type.name = row.text();
            require(typeNameShapeValid(type.name), 'Type name shape');
            require(type.name.split('::').every((part) => utf8Length(part) <= limits.nameBytes) &&
                utf8Length(type.name) <= limits.pathBytes, 'Name budget');
            require(!typeNames.has(type.name), 'Duplicate type name');
            typeNames.add(type.name);
        }
        let expectedBytes = 0;
        if (kind === TypeKind.Scalar) {
            type.scalarCode = row.u8();
            row.zeros(3);
            require(type.scalarCode === i, 'Builtin scalar code');
            expectedBytes = scalarWidths[i];
            type.nodes = 1;
        }
        else if (kind === TypeKind.Enum) {
            type.underlyingTypeId = row.u32();
            const base = reference(type.underlyingTypeId, i);
            require(base.kind === 1 && base.scalarCode >= 2 && base.scalarCode <= 9, 'Enum underlying integer');
            const count = row.u32();
            enumCount += count;
            require(enumCount <= limits.enumEntries, 'Enum budget');
            expectedBytes = base.wireBytes;
            require(count * (expectedBytes + 5) <= row.end - row.pos, 'Enum count/bytes');
            type.entries = [];
            for (let j = 0; j < count; ++j) {
                const code = readScalar(row.view, row.take(expectedBytes), base.scalarCode);
                require(j === 0 || type.entries[j - 1].code < code, 'Enum code order/duplicate');
                type.entries.push({ code, name: row.text() });
            }
            type.nodes = 1;
        }
        else if (kind === TypeKind.Struct) {
            const count = row.u32();
            require(count <= limits.structMembers, 'Struct member budget');
            require(count * 9 <= row.end - row.pos, 'Member count/bytes');
            type.members = [];
            type.depth = type.nodes = 1;
            const names = new Set();
            for (let j = 0; j < count; ++j) {
                const typeId = row.u32();
                const child = reference(typeId, i);
                const name = row.text();
                require(!tree || utf8Length(name) <= limits.nameBytes, 'Name budget');
                require(!names.has(name), 'Duplicate member name');
                names.add(name);
                type.members.push({ typeId, name });
                expectedBytes += child.wireBytes;
                type.nodes += child.nodes;
                type.depth = Math.max(type.depth, child.depth + 1);
            }
        }
        else if (kind === TypeKind.Array) {
            type.elementTypeId = row.u32();
            const child = reference(type.elementTypeId, i);
            type.elementCount = row.u32();
            require(type.elementCount <= limits.arrayElements, 'Array element budget');
            expectedBytes = child.wireBytes * type.elementCount;
            type.depth = child.depth + 1;
            type.nodes = 1 + child.nodes * type.elementCount;
        }
        require(wireBytes === expectedBytes, 'Wire size mismatch');
        require(type.depth <= limits.typeDepth, 'Type depth budget');
        require(type.nodes <= limits.expandedValueNodes, 'Expanded value node budget');
        row.done();
        types.push(type);
        if (row.attributes && row.limits.length) {
            notAsked(row);
            require(kind === TypeKind.Struct, 'Value limits on a type other than Struct');
            structLimits(types, type, row);
        }
    }
    reader.done();
    const catalogs = [[], [], []];
    reader = new Reader(bytes, catalogsOffset, endpointsOffset, limits);
    const groups = [];
    const firsts = [0, 0, 0];
    for (let index = 0; tree && index < catalogsCount[0]; ++index) {
        // One group of the shared tree, in pre-order.
        const row = reader.record(2);
        require(row.u8() === groupCategory, 'Catalog category/order');
        row.zeros(1);
        const depth = row.u16();
        const counts = [row.u32(), row.u32(), row.u32()];
        const name = row.text();
        require(depth < limits.groupDepth, 'Group depth budget');
        require(depth <= (index === 0 ? 0 : groups[index - 1].depth + 1), 'Group depth outline');
        require(treeNameValid(name), 'Tree name character');
        let parent;
        if (depth > 0) {
            parent = index - 1;
            while (groups[parent].depth >= depth)
                parent = groups[parent].parent;
        }
        const path = parent === undefined ? name : groups[parent].path + '/' + name;
        require(utf8Length(name) <= limits.nameBytes && utf8Length(path) <= limits.pathBytes, 'Name budget');
        groups.push({
            index,
            name,
            depth,
            parent,
            path,
            fieldCount: counts[0],
            commandCount: counts[1],
            serviceCount: counts[2],
            firstField: firsts[0],
            firstCommand: firsts[1],
            firstService: firsts[2],
            offset: row.offset
        });
        for (let category = 0; category < 3; ++category) {
            require(counts[category] <= 65536 &&
                counts[category] <= endpointsCount[category] - firsts[category], 'Catalog entry count');
            catalogs[category].push({
                group: index,
                first: firsts[category],
                count: counts[category],
                name,
                offset: row.offset
            });
            firsts[category] += counts[category];
        }
        row.done();
    }
    if (tree)
        require(firsts.every((first, category) => first === endpointsCount[category]), 'Catalog total entries');
    for (let category = 0; !tree && category < 3; ++category) {
        let first = 0;
        const names = new Set();
        for (let group = 0; group < catalogsCount[category]; ++group) {
            const row = reader.record(2);
            require(row.u8() === category + 1, 'Catalog category/order');
            row.zeros(3);
            require(row.u32() === group && row.u32() === first, 'Catalog positional range');
            const count = row.u32();
            require(count <= 65536 && count <= endpointsCount[category] - first, 'Catalog entry count');
            const name = row.text();
            require(!names.has(name), 'Duplicate catalog name');
            names.add(name);
            catalogs[category].push({ group, first, count, name, offset: row.offset });
            first += count;
            row.done();
        }
        require(first === endpointsCount[category], 'Catalog total entries');
    }
    reader.done();
    const endpoints = [[], [], []];
    reader = new Reader(bytes, endpointsOffset, total, limits);
    for (let category = 0; category < 3; ++category) {
        for (const catalog of catalogs[category]) {
            const names = new Set();
            for (let local = 0; local < catalog.count; ++local) {
                const row = reader.record(category + 3);
                const id = row.u32();
                require(id === catalog.group * 65536 + local, 'Endpoint positional ID');
                const typeId = row.u32();
                require(typeId < types.length, 'Endpoint type reference');
                const endpoint = { id, offset: row.offset };
                if (category === 0) {
                    endpoint.typeId = typeId;
                    require(typeId !== 0, 'Void Field');
                    endpoint.capabilities = row.u8();
                    require([1, 3].includes(endpoint.capabilities), 'Field capabilities');
                    row.zeros(3);
                }
                else {
                    endpoint.requestTypeId = typeId;
                    require([0, 3].includes(types[typeId].kind), 'Request must be Void/Struct');
                    if (category === 2) {
                        endpoint.responseTypeId = row.u32();
                        require(endpoint.responseTypeId < types.length &&
                            [0, 3].includes(types[endpoint.responseTypeId].kind), 'Response must be Void/Struct');
                    }
                }
                endpoint.name = row.text();
                require(!names.has(endpoint.name), 'Duplicate endpoint name');
                if (tree) {
                    require(treeNameValid(endpoint.name), 'Tree name character');
                    const path = groups[catalog.group].path + '/' + endpoint.name;
                    require(utf8Length(endpoint.name) <= limits.nameBytes &&
                        utf8Length(path) <= limits.pathBytes, 'Name budget');
                }
                names.add(endpoint.name);
                row.done(); // Only a flagged, skippable attribute area may follow the name.
                if (row.attributes && category === 0) {
                    notAsked(row);
                    fieldLimits(types, endpoint, row);
                }
                else if (row.attributes) {
                    const ask = askOf(row);
                    if (ask !== undefined)
                        endpoint.ask = ask;
                }
                endpoints[category].push(endpoint);
            }
        }
    }
    reader.done();
    if (tree) {
        // Names are unique among everything one group holds, like a folder:
        // its subgroups and the endpoints of all three families.
        const held = new Map();
        const hold = (key, name) => {
            const names = held.get(key) ?? new Set();
            require(!names.has(name), 'Duplicate sibling name');
            names.add(name);
            held.set(key, names);
        };
        for (const group of groups)
            hold(group.parent ?? -1, group.name);
        for (const rows of endpoints)
            for (const endpoint of rows)
                hold(Math.floor(endpoint.id / 65536), endpoint.name);
    }
    const model = freezeShape({
        fingerprint,
        byteLength: total,
        minor,
        groupTree: tree,
        groups: tree ? groups : undefined,
        types,
        fieldCatalogs: catalogs[0],
        commandCatalogs: catalogs[1],
        serviceCatalogs: catalogs[2],
        fields: endpoints[0],
        commands: endpoints[1],
        services: endpoints[2],
    });
    schemas.set(model, {
        endpoints: endpoints.map(rows => new Map(rows.map(row => [row.id, row]))),
        header: bytes.slice(0, 64)
    });
    parsedModels.delete(fingerprint);
    parsedModels.set(fingerprint, model);
    if (parsedModels.size > 8)
        parsedModels.delete(parsedModels.keys().next().value);
    return model;
}
// The descriptions parsed on this page, each once and the newest last; no more than a few.
const parsedModels = new Map();
// A value's width is in the description and not in an id. Who has ids alone finds it here
// (push.js): by the model given, or by every one that this page has parsed.
/**
 * How many bytes the value of each of these Fields has; undefined when no description parsed
 * here has them all, or two that do say otherwise. May still change.
 */
export function fieldBytes(ids, model) {
    let known;
    for (const one of model ? [model] : parsedModels.values()) {
        const fields = schemas.get(one)?.endpoints[0];
        const bytes = ids.map(id => one.types[fields?.get(id)?.typeId ?? 0].wireBytes);
        if (bytes.includes(0))
            continue;
        if (known && bytes.some((width, i) => width !== known[i]))
            return undefined;
        known = bytes;
    }
    return known;
}
// Type names are unique in a descriptor, so a name is a key. An unnamed type
// (and every array, scalar and Void) has no name and is never found.
/** The Enum/Struct with this unique type name, or undefined. */
export function findType(model, name) {
    require(schemas.has(model), 'Expected a validated descriptor model');
    if (typeof name !== 'string' || name.length === 0)
        return undefined;
    return model.types.find(type => 'name' in type && type.name === name);
}
// A group of a GroupTree descriptor by its path, group/.../group, or
// undefined. A flat descriptor has no shared groups.
/** The group of a GroupTree descriptor at group/.../group, or undefined. */
export function findGroup(model, path) {
    require(schemas.has(model), 'Expected a validated descriptor model');
    const split = splitPath(path);
    if (!model.groupTree || split === undefined || split.member !== '')
        return undefined;
    let parent, found;
    for (const segment of split.segments) {
        found = model.groups.find(group => group.parent === parent && group.name === segment);
        if (found === undefined)
            return undefined;
        parent = found.index;
    }
    return found;
}
const familyRows = (model) => [model.fields, model.commands, model.services];
const familyCatalogs = (model) => [model.fieldCatalogs, model.commandCatalogs, model.serviceCatalogs];
// The endpoint at group/.../endpoint, then an optional .member and [i] suffix:
// {category (0 Field, 1 Command, 2 Service), endpoint, member}, or undefined.
// In a tree the path alone is unique. In a flat descriptor the group is one
// segment with / . [ ] and backslash escaped, and a path that names endpoints
// of two families is ambiguous (undefined).
/** The endpoint at group/.../endpoint[.member][[i]], or undefined (unknown or ambiguous). */
export function findEndpoint(model, path) {
    require(schemas.has(model), 'Expected a validated descriptor model');
    const split = splitPath(path);
    if (split === undefined || split.segments.length < 2)
        return undefined;
    const { segments, member } = split;
    const leaf = segments[segments.length - 1];
    const matches = [];
    if (model.groupTree) {
        const group = findGroup(model, segments.slice(0, -1).map(escapePathSegment).join('/'));
        if (group === undefined)
            return undefined;
        familyCatalogs(model).forEach((catalogs, category) => {
            const catalog = catalogs[group.index];
            for (const endpoint of familyRows(model)[category].slice(catalog.first, catalog.first + catalog.count))
                if (endpoint.name === leaf)
                    matches.push({ category: category, endpoint, member });
        });
    }
    else if (segments.length === 2) {
        familyCatalogs(model).forEach((catalogs, category) => {
            for (const catalog of catalogs) {
                if (catalog.name !== segments[0])
                    continue;
                for (const endpoint of familyRows(model)[category].slice(catalog.first, catalog.first + catalog.count))
                    if (endpoint.name === leaf)
                        matches.push({ category: category, endpoint, member });
            }
        });
    }
    return matches.length === 1 ? matches[0] : undefined;
}
// The range, unit and default a device declares for the value at a path - a
// Field, or a member or an element of one: {range: {low, high}, unit, step,
// decimals, defaultValue}, each absent when not declared (64-bit numbers are BigInt).
// All but the default apply to every element of an array; an element's
// default is its part of the whole. undefined for a path that names nothing.
/**
 * The range, unit and default declared for the value at a path - a Field, or a member or an
 * element of one; undefined for a path that names nothing. An element has its array's range
 * and unit and its part of the default.
 */
export function valueLimits(model, path) {
    const found = findEndpoint(model, path);
    if (found === undefined)
        return undefined;
    const field = found.category === 0;
    return limitsFrom(model, field ? found.endpoint.typeId
        : found.endpoint.requestTypeId, field ? found.endpoint : {}, found.member);
}
// The same for a value no path names, from its type: a member or an element,
// 'voltage' or 'phase[1].rms'. A path reads a Service's request; its reply is
// typeLimits(model, service.responseTypeId, 'voltage'). A type on its own
// declares nothing: an empty member gives empty limits.
/**
 * The same for a value no path names, from its type: a member or an element, 'voltage' or
 * 'phase[1].rms' - a Service's reply is typeLimits(model, service.responseTypeId, 'voltage').
 */
export function typeLimits(model, typeId, member = '') {
    typeOf(model, typeId);
    return limitsFrom(model, typeId, {}, /^[^.[]/.test(member) ? '.' + member : member);
}
function limitsFrom(model, typeId, owner, member) {
    let elements = [];
    const steps = member.match(/\.[^.[\]]+|\[\d+\]/g) ?? [];
    if (steps.join('') !== member)
        return undefined;
    for (const step of steps) {
        const type = model.types[typeId];
        if (step.startsWith('[')) {
            const index = Number(step.slice(1, -1));
            if (type.kind !== TypeKind.Array || index >= type.elementCount)
                return undefined;
            typeId = type.elementTypeId;
            elements.push(index);
        }
        else {
            const next = type.kind === TypeKind.Struct
                ? type.members.find((m) => m.name === step.slice(1))
                : undefined;
            if (next === undefined)
                return undefined;
            typeId = next.typeId;
            owner = next;
            elements = [];
        }
    }
    const result = {};
    if (owner.range)
        result.range = owner.range;
    if (owner.unit !== undefined)
        result.unit = owner.unit;
    if (owner.step !== undefined)
        result.step = owner.step;
    if (owner.decimals !== undefined)
        result.decimals = owner.decimals;
    if ('defaultValue' in owner)
        result.defaultValue = elements.reduce((value, index) => value[index], owner.defaultValue);
    return freezeShape(result);
}
// The path of one endpoint of a family (0 Field, 1 Command, 2 Service):
// group/.../endpoint in a tree, escaped group/endpoint in a flat descriptor.
/** group/.../endpoint in a tree, escaped group/endpoint in a flat descriptor. */
export function endpointPath(model, category, endpoint) {
    require(schemas.has(model), 'Expected a validated descriptor model');
    const group = Math.floor(endpoint.id / 65536);
    if (model.groupTree)
        return model.groups[group].path + '/' + endpoint.name;
    return escapePathSegment(familyCatalogs(model)[category][group].name) + '/' +
        escapePathSegment(endpoint.name);
}
// Compare the full admitted header with the parser-owned bytes. A fingerprint
// alone is not the runtime admission contract; arbitrary lookalike models fail.
export function matchesDescriptorHeader(model, input) {
    const schema = schemas.get(model);
    if (!schema)
        return false;
    try {
        const observed = bytesOf(input);
        return observed.length === 64 && schema.header.every((byte, i) => observed[i] === byte);
    }
    catch {
        return false;
    }
}
function typeOf(model, id) {
    require(schemas.has(model), 'Expected a validated descriptor model');
    require(Number.isInteger(id) && id >= 0 && id < model.types.length, 'Unknown type ID');
    return model.types[id];
}
function endpointOf(model, category, id) {
    require(schemas.has(model), 'Expected a validated descriptor model');
    require(Number.isInteger(id) && id >= 0 && id <= u32Max, 'Invalid packed u32 ID');
    const endpoint = schemas.get(model).endpoints[category].get(id);
    require(endpoint !== undefined, 'Unknown endpoint ID');
    return endpoint;
}
function readScalar(view, offset, code) {
    switch (code) {
        case 1: {
            const raw = view.getUint8(offset);
            require(raw <= 1, 'Invalid bool representation');
            return raw !== 0;
        }
        case 2:
            return view.getUint8(offset);
        case 3:
            return view.getInt8(offset);
        case 4:
            return view.getUint16(offset, true);
        case 5:
            return view.getInt16(offset, true);
        case 6:
            return view.getUint32(offset, true);
        case 7:
            return view.getInt32(offset, true);
        case 8:
            return view.getBigUint64(offset, true);
        case 9:
            return view.getBigInt64(offset, true);
        case 10:
            return view.getFloat32(offset, true);
        case 11:
            return view.getFloat64(offset, true);
        default:
            throw new TelemetryFormatError('Unknown scalar code');
    }
}
function writeScalar(view, offset, code, value, original) {
    // Fixed-size scalar representations are canonical except Bool. Validate the
    // old leaf using the same reader before copying any of its floating bits.
    const previous = original ? readScalar(original, offset, code) : undefined;
    if (code === 1) {
        require(typeof value === 'boolean', 'Bool requires a boolean');
        view.setUint8(offset, value ? 1 : 0);
    }
    else if (code === 8 || code === 9) {
        require(typeof value === 'bigint', 'U64/S64 requires BigInt');
        const signed = code === 9;
        const minimum = signed ? -(1n << 63n) : 0n;
        const maximum = signed ? (1n << 63n) - 1n : (1n << 64n) - 1n;
        require(value >= minimum && value <= maximum, 'Integer representation range');
        if (signed)
            view.setBigInt64(offset, value, true);
        else
            view.setBigUint64(offset, value, true);
    }
    else if (code === 10 || code === 11) {
        require(typeof value === 'number', 'Float requires a Number');
        require(code !== 10 || !Number.isFinite(value) || Number.isFinite(Math.fround(value)), 'F32 representation overflow');
        if (code === 10)
            view.setFloat32(offset, value, true);
        else
            view.setFloat64(offset, value, true);
    }
    else {
        const bits = scalarWidths[code] * 8;
        const signed = signedCodes.has(code);
        const minimum = signed ? -(2 ** (bits - 1)) : 0;
        const maximum = signed ? 2 ** (bits - 1) - 1 : 2 ** bits - 1;
        require(typeof value === 'number' && Number.isInteger(value) && value >= minimum &&
            value <= maximum, 'Integer representation range');
        const setters = {
            2: 'setUint8',
            3: 'setInt8',
            4: 'setUint16',
            5: 'setInt16',
            6: 'setUint32',
            7: 'setInt32'
        };
        view[setters[code]](offset, value, true);
    }
    if (original && (code === 10 || code === 11) && Number.isNaN(previous) && Number.isNaN(value))
        for (let i = 0; i < scalarWidths[code]; ++i)
            view.setUint8(offset + i, original.getUint8(offset + i));
}
// Recursion follows only validated backward type references, whose depth and
// expanded node counts were bounded before any native value is constructed.
function decodeAt(model, type, view, offset) {
    switch (type.kind) {
        case TypeKind.Void:
            return undefined;
        case TypeKind.Scalar:
            return readScalar(view, offset, type.scalarCode);
        case TypeKind.Enum:
            return readScalar(view, offset, model.types[type.underlyingTypeId].scalarCode);
        case TypeKind.Struct: {
            // Even names such as __proto__/constructor remain ordinary members.
            const value = Object.create(null);
            for (const member of type.members) {
                const child = model.types[member.typeId];
                value[member.name] = decodeAt(model, child, view, offset);
                offset += child.wireBytes;
            }
            return value;
        }
        case TypeKind.Array: {
            const child = model.types[type.elementTypeId];
            const value = new Array(type.elementCount);
            for (let i = 0; i < type.elementCount; ++i) {
                value[i] = decodeAt(model, child, view, offset);
                offset += child.wireBytes;
            }
            return value;
        }
    }
}
function encodeAt(model, type, view, offset, value, original) {
    switch (type.kind) {
        case TypeKind.Void:
            require(value === undefined, 'Void has no value');
            break;
        case TypeKind.Scalar:
            writeScalar(view, offset, type.scalarCode, value, original);
            break;
        case TypeKind.Enum:
            writeScalar(view, offset, model.types[type.underlyingTypeId].scalarCode, value, original);
            break;
        case TypeKind.Struct:
            require(value !== null && typeof value === 'object' && !Array.isArray(value), 'Struct requires an object');
            require(Object.keys(value).length === type.members.length, 'Exact struct member count');
            for (const member of type.members) {
                require(Object.hasOwn(value, member.name), 'Missing struct member');
                const child = model.types[member.typeId];
                encodeAt(model, child, view, offset, value[member.name], original);
                offset += child.wireBytes;
            }
            break;
        case TypeKind.Array: {
            require(Array.isArray(value) && value.length === type.elementCount, 'Exact array length');
            const child = model.types[type.elementTypeId];
            for (let i = 0; i < type.elementCount; ++i) {
                encodeAt(model, child, view, offset, value[i], original);
                offset += child.wireBytes;
            }
            break;
        }
    }
}
// Allocate and return a complete canonical payload. Exact members/array length
// and scalar representation are checked; application meaning remains external.
export function encodeValue(model, typeId, value) {
    const type = typeOf(model, typeId);
    const bytes = new Uint8Array(type.wireBytes);
    encodeAt(model, type, new DataView(bytes.buffer), 0, value);
    return bytes;
}
// Encode an edited DTO while retaining an existing NaN's exact wire bits when
// its new logical value is still NaN. The seed is snapshotted before DTO getters
// run, checked for exact length and canonical scalar representations, and never
// retained. Changing a NaN to a finite value uses the normal scalar writer.
/** Preserve original IEEE NaN wire bits when the corresponding edited leaf remains NaN. */
export function encodeValuePreserving(model, typeId, value, originalPayload) {
    const type = typeOf(model, typeId);
    const source = bytesOf(originalPayload);
    require(source.length === type.wireBytes, 'Exact original value payload length');
    const original = new Uint8Array(source);
    const bytes = new Uint8Array(type.wireBytes);
    encodeAt(model, type, new DataView(bytes.buffer), 0, value, new DataView(original.buffer));
    return bytes;
}
// Decode exactly one payload into independent JS values. U64/S64 remain BigInt,
// unknown representable enum codes remain codes, and Structs have no prototype.
export function decodeValue(model, typeId, input) {
    const type = typeOf(model, typeId);
    const bytes = bytesOf(input);
    require(bytes.length === type.wireBytes, 'Exact value payload length');
    return decodeAt(model, type, new DataView(bytes.buffer, bytes.byteOffset, bytes.length), 0);
}
// Check the declared writable capability before producing Field payload bytes.
export const encodeFieldWrite = (model, id, value) => {
    const field = endpointOf(model, 0, id);
    require(field.capabilities === 3, 'Read-only Field');
    return encodeValue(model, field.typeId, value);
};
// Convenience APIs resolve positional endpoint IDs through private validated maps.
// An omitted request is valid only for Void; payloads contain no envelope.
export const decodeFieldValue = (model, id, input) => decodeValue(model, endpointOf(model, 0, id).typeId, input);
export const encodeCommandRequest = (model, id, value = undefined) => encodeValue(model, endpointOf(model, 1, id).requestTypeId, value);
export const encodeServiceRequest = (model, id, value = undefined) => encodeValue(model, endpointOf(model, 2, id).requestTypeId, value);
export const decodeServiceResponse = (model, id, input) => decodeValue(model, endpointOf(model, 2, id).responseTypeId, input);
// Validate the complete values file against this descriptor identity and shape.
// Unavailable tokens must carry zero payload bytes and do not become fake values.
// Each decoded Field is independent; no cross-Field sample instant is inferred.
export function decodeValues(model, input) {
    typeOf(model, 0);
    const bytes = bytesOf(input);
    require(bytes.length >= 24, 'Short values header');
    const header = new Reader(bytes, 0, bytes.length, defaultLimits);
    require(header.u32() === 0x334c5654, 'Values magic'); // TVL3
    require(header.u16() === 3 && header.u16() === 0, 'Values version');
    require(header.u32() === model.fields.length, 'Values count');
    require(header.u32() === bytes.length, 'Values file length');
    require(header.u64() === model.fingerprint, 'Values descriptor fingerprint');
    const expected = 24 + model.fields.reduce((sum, field) => sum + 1 + model.types[field.typeId].wireBytes, 0);
    require(bytes.length === expected, 'Values token lengths');
    const result = [];
    for (const field of model.fields) {
        const status = header.u8();
        const width = model.types[field.typeId].wireBytes;
        require(status === 0 || status === 1, 'Unknown value status');
        let value;
        if (status === 1)
            header.zeros(width);
        else {
            const start = header.take(width);
            value = decodeValue(model, field.typeId, bytes.subarray(start, start + width));
        }
        result.push({ id: field.id, status: status, value });
    }
    header.done();
    return result;
}
// The device's identity file, /telemetry/identity.bin (wire/IdentityWire.hpp):
// which unit a device is (id) and what its user calls it (name), with an
// optional model and firmware. Read as the C++ reader reads it - the first four
// texts, a later version's extra texts skipped - so a web client names a device
// as the Qt client does. Returns {id, name, model, firmware}; bytes that are
// not an identity throw a TelemetryFormatError whose message is the C++
// reader's words (identity::describe) and whose problem is its Problem's name.
export const identityPath = '/telemetry/identity.bin';
export const identityMaxText = 64;
export const identityMaxBytes = 512;
const identityWords = Object.freeze({
    Empty: 'the file is empty',
    Truncated: 'the file ends early',
    Magic: 'not an identity file',
    Version: 'an identity version this program does not read',
    Flags: 'identity flags this program does not read',
    Size: 'its size does not match its header',
    Texts: 'fewer texts than an identity has',
    Id: 'its id is empty or has characters other than letters, digits, \'.\', \'_\' and \'-\'',
    Text: 'its name, model or firmware is too long or not readable text'
});
function identityProblem(problem) {
    const error = new TelemetryFormatError(identityWords[problem]);
    error.problem = problem;
    return error;
}
// 1..64 of [A-Za-z0-9._-], beginning with a letter or a digit.
function identityIdValid(bytes) {
    if (bytes.length === 0 || bytes.length > identityMaxText)
        return false;
    const alnum = (c) => (c >= 0x41 && c <= 0x5a) || (c >= 0x61 && c <= 0x7a) || (c >= 0x30 && c <= 0x39);
    if (!alnum(bytes[0]))
        return false;
    return bytes.every(c => alnum(c) || c === 0x2e || c === 0x5f || c === 0x2d);
}
// At most 64 bytes of well-formed UTF-8 with no control character, C1 included.
function identityTextValid(bytes) {
    if (bytes.length > identityMaxText)
        return false;
    for (let i = 0; i < bytes.length;) {
        const lead = bytes[i];
        if (lead < 0x80) {
            if (lead < 0x20 || lead === 0x7f)
                return false;
            ++i;
            continue;
        }
        let length = 0, point = 0;
        if (lead >= 0xc2 && lead <= 0xdf)
            [length, point] = [2, lead & 0x1f];
        else if (lead >= 0xe0 && lead <= 0xef)
            [length, point] = [3, lead & 0x0f];
        else if (lead >= 0xf0 && lead <= 0xf4)
            [length, point] = [4, lead & 0x07];
        else
            return false;
        if (i + length > bytes.length)
            return false;
        for (let k = 1; k < length; ++k) {
            const next = bytes[i + k];
            if ((next & 0xc0) !== 0x80)
                return false;
            point = (point << 6) | (next & 0x3f);
        }
        // Overlong forms, surrogates, beyond U+10FFFF, and C1 controls.
        if ((length === 3 && point < 0x800) || (length === 4 && point < 0x10000) ||
            (point >= 0xd800 && point <= 0xdfff) || point > 0x10ffff ||
            (point >= 0x80 && point < 0xa0))
            return false;
        i += length;
    }
    return true;
}
export function decodeIdentity(input) {
    const bytes = bytesOf(input);
    const u16 = (at) => bytes[at] | (bytes[at + 1] << 8);
    if (bytes.length === 0)
        throw identityProblem('Empty');
    if (bytes.length < 12)
        throw identityProblem('Truncated');
    if (bytes[0] !== 0x54 || bytes[1] !== 0x49 || bytes[2] !== 0x44 || bytes[3] !== 0x31) // TID1
        throw identityProblem('Magic');
    if (u16(4) !== 1)
        throw identityProblem('Version');
    if (u16(6) !== 0)
        throw identityProblem('Flags');
    if (u16(8) !== bytes.length || bytes.length > identityMaxBytes)
        throw identityProblem('Size');
    const count = u16(10);
    if (count < 4)
        throw identityProblem('Texts');
    const texts = [];
    let at = 12;
    for (let i = 0; i < count; ++i) {
        if (at + 2 > bytes.length)
            throw identityProblem('Truncated');
        const length = u16(at);
        at += 2;
        if (at + length > bytes.length)
            throw identityProblem('Truncated');
        if (i < 4)
            texts.push(bytes.subarray(at, at + length));
        at += length;
    }
    if (!identityIdValid(texts[0]))
        throw identityProblem('Id');
    if (!texts.slice(1).every(identityTextValid))
        throw identityProblem('Text');
    const decoder = new TextDecoder('utf-8', { fatal: true });
    const [id, name, model, firmware] = texts.map(text => decoder.decode(text));
    return Object.freeze({ id, name, model, firmware });
}
// A small client cache, not a telemetry session. Loading always validates new
// bytes; a rare equal-hash/different-byte pair is refused rather than aliased.
// Public methods:
// - constructor(): Set cache capacity.
// - load(): Validate cached descriptor.
// - clear(): Discard cached models.
// - size getter: Count cached models.
// - capacity getter: Report cache limit.
export class DescriptorCache {
    #entries = new Map();
    #capacity;
    constructor(capacity = 4) {
        require(Number.isInteger(capacity) && capacity > 0 && capacity <= 256, 'Cache capacity');
        this.#capacity = capacity;
    }
    // Retain a private descriptor byte copy and immutable model. A cache hit
    // is reused only after full validation and byte-for-byte identity checks.
    load(input, limits = {}) {
        const source = bytesOf(input);
        const maximum = limitsFor(limits).descriptorBytes;
        require(source.length >= 64 && source.length <= maximum, 'Descriptor budget');
        // One stable snapshot also covers a caller using shared byte storage.
        const bytes = source.slice();
        const model = parseDescriptor(bytes, limits);
        const previous = this.#entries.get(model.fingerprint);
        if (previous) {
            require(bytes.length === previous.bytes.length &&
                bytes.every((byte, i) => byte === previous.bytes[i]), 'Fingerprint collision');
            this.#entries.delete(model.fingerprint);
            this.#entries.set(model.fingerprint, previous);
            return previous.model;
        }
        if (this.#entries.size === this.capacity)
            this.#entries.delete(this.#entries.keys().next().value);
        this.#entries.set(model.fingerprint, { model, bytes });
        return model;
    }
    clear() {
        this.#entries.clear();
    }
    get size() {
        return this.#entries.size;
    }
    get capacity() {
        return this.#capacity;
    }
}
