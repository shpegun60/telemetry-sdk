// Device-pushed values in the web runtime: subscribe.bin and push frames (doc/DevicePushedValues.md). MIT.
//
// For a browser or Node host: read the capability, write what to push (and renew it at half
// the lease), route a frame with isPush() before the request client and take its values. A push
// must never reach a client waiting for a reply. A device since SDK 1.8.0 agrees on a list once
// and sends values without names (lib/wire/ListWire.hpp, ListSubscriber.hpp); one built before
// takes ids and sends each with its value (SubscribeWire.hpp, Subscriber.hpp). PushSubscriber
// does what the device offers.
import { fieldBytes, findEndpoint, TelemetryFormatError } from './telemetry.js';
export const subscribePath = '/telemetry/subscribe.bin';
export const SubscriptionMode = Object.freeze({ Off: 0, Every: 1, Changed: 2 });
export const PushStatus = Object.freeze({ Ok: 'ok', NotOurs: 'notOurs', Malformed: 'malformed', Stale: 'stale' });
const magic = 0x31425354; // TSB1
const encodedMagic = 0x31514554; // TEQ1
const version = 1;
const capabilityBytes = 24;
const subscriptionHeaderBytes = 24;
const headerBytes = 32;
// The wire's bounds; a device states its own, within them, in its capability.
const wireMaxItems = 16377; // the ids one Resource WRITE of 65535 bytes carries
const wireMaxPushBytes = 65535; // a push the capability's u16 can name
const pushFlags = 2;
const pushOperation = 8;
const resourceWrite = 4;
// A list: lib/wire/ListWire.hpp.
const listMagic = 0x32425354; // TSB2
const listCapabilityBytes = 28;
const listHeaderBytes = 20, itemBytes = 12, renewalBytes = 12;
const listPushBytes = headerBytes + 9; // stamp, milliseconds, form
const withStates = 1, withPresence = 2, renew = 4;
const mostMisfits = 3;
const require = (condition, reason) => {
    if (!condition)
        throw new TelemetryFormatError(reason);
};
const bytesOf = (input) => {
    if (input instanceof Uint8Array)
        return input;
    if (input instanceof ArrayBuffer)
        return new Uint8Array(input);
    if (ArrayBuffer.isView(input))
        return new Uint8Array(input.buffer, input.byteOffset, input.byteLength);
    throw new TelemetryFormatError('Expected bytes');
};
const viewOf = (bytes) => new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
const u32 = (value) => typeof value === 'number' && Number.isInteger(value) && value >= 0 && value <= 0xffffffff;
// What a device's subscribe.bin offers: {maxItems, minPeriodMs, minLeaseMs,
// maxLeaseMs, pushBytes, modes} (modes: bit 0 Every, bit 1 Changed), and of a
// device that offers lists {lists, pieceBytes, partBytes} too. Of a list's offer a mode without a
// name here and what is behind its 28 bytes are passed over: a device made later has them.
export function decodeSubscribeCapability(input) {
    const bytes = bytesOf(input);
    const view = viewOf(bytes);
    if (bytes.length >= listCapabilityBytes && view.getUint32(0, true) === listMagic) {
        const offer = Object.freeze({
            maxItems: view.getUint16(6, true),
            minPeriodMs: view.getUint32(8, true),
            minLeaseMs: view.getUint32(12, true),
            maxLeaseMs: view.getUint32(16, true),
            pushBytes: view.getUint16(20, true),
            modes: bytes[5] & 3,
            lists: bytes[4],
            pieceBytes: view.getUint16(22, true),
            partBytes: view.getUint32(24, true)
        });
        require(offer.lists >= 1 && offer.lists <= 16 && (offer.modes & 1) === 1 &&
            offer.maxItems >= 1 && offer.minPeriodMs >= 1 && offer.minLeaseMs >= 1 &&
            offer.minLeaseMs <= offer.maxLeaseMs && offer.pushBytes > listPushBytes &&
            offer.pieceBytes >= listHeaderBytes, 'Subscribe capability field');
        return offer;
    }
    require(bytes.length === capabilityBytes, 'Subscribe capability length');
    require(view.getUint32(0, true) === magic, 'Not a subscribe capability');
    require(view.getUint16(4, true) === version, 'A subscribe version this program does not read');
    const capability = Object.freeze({
        maxItems: view.getUint16(6, true),
        minPeriodMs: view.getUint32(8, true),
        minLeaseMs: view.getUint32(12, true),
        maxLeaseMs: view.getUint32(16, true),
        pushBytes: view.getUint16(20, true),
        modes: view.getUint8(22)
    });
    require(bytes[23] === 0 && capability.maxItems >= 1 && capability.maxItems <= wireMaxItems &&
        capability.minPeriodMs >= 1 && capability.minLeaseMs >= 1 &&
        capability.minLeaseMs <= capability.maxLeaseMs &&
        capability.pushBytes >= headerBytes + 2 && capability.modes !== 0 &&
        (capability.modes & ~3) === 0, 'Subscribe capability field');
    return capability;
}
// What the device checks itself, before a host writes it: a write longer than
// the device takes would end the connection.
const offered = (capability, value) => value.ids.length <= capability.maxItems &&
    (capability.modes & (value.mode === SubscriptionMode.Every ? 1 : 2)) !== 0 &&
    value.periodMs >= capability.minPeriodMs && value.leaseMs >= capability.minLeaseMs &&
    value.leaseMs <= capability.maxLeaseMs;
// What a period, a heartbeat and a lease have to be for a mode.
function timed({ mode, periodMs, heartbeatMs, leaseMs }) {
    if ((mode !== SubscriptionMode.Every && mode !== SubscriptionMode.Changed) || !u32(periodMs) ||
        periodMs === 0 || !u32(leaseMs) || leaseMs === 0 || !u32(heartbeatMs))
        return false;
    return mode === SubscriptionMode.Every ? heartbeatMs === 0 : heartbeatMs >= periodMs;
}
function wellFormed(subscription) {
    const { mode, ids } = subscription;
    if (!Array.isArray(ids) || ids.length > wireMaxItems || !ids.every(u32) ||
        new Set(ids).size !== ids.length)
        return false;
    return mode === SubscriptionMode.Off || ids.length === 0 || timed(subscription);
}
// A subscription's bytes, to write to subscribe.bin: {mode, periodMs,
// heartbeatMs (Changed only, at least the period), leaseMs, ids}.
export function encodeSubscription(subscription) {
    const value = { heartbeatMs: 0, ...subscription };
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
    ids.forEach((id, i) => view.setUint32(subscriptionHeaderBytes + 4 * i, id, true));
    return bytes;
}
/** Whether a frame is a push (TEQ1 flags 2): route it apart from replies. */
export function isPush(input) {
    const bytes = bytesOf(input);
    return bytes.length >= headerBytes && viewOf(bytes).getUint32(0, true) === encodedMagic &&
        bytes[5] === pushFlags;
}
// One push frame: {session, sequence, body}.
export function decodePush(input) {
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
        bodyBytes <= wireMaxPushBytes - headerBytes, 'Push frame field');
    require(bytes.length - headerBytes === bodyBytes, 'Push frame length');
    return Object.freeze({ session, sequence, body: bytes.subarray(headerBytes) });
}
// A push body's Fields, ReadMany records whose ids are the subscription's in
// its order: {items: [{id, status, payload}], heartbeat}.
export function decodePushItems(input, ids, mode) {
    const body = bytesOf(input);
    require(body.length >= 2, 'Push body cut short');
    const view = viewOf(body);
    const count = view.getUint16(0, true);
    require(count <= ids.length && (mode !== SubscriptionMode.Every || count === ids.length), 'Push item count');
    const items = [];
    let cursor = 2, next = 0;
    for (let i = 0; i < count; ++i) {
        require(body.length - cursor >= 8, 'Push item cut short');
        const id = view.getUint32(cursor, true), status = body[cursor + 4], length = view.getUint16(cursor + 6, true);
        while (next < ids.length && ids[next] !== id)
            ++next;
        require(next < ids.length && status <= 4 && body[cursor + 5] === 0 &&
            (status === 0 ? [1, 2, 4, 8].includes(length) : length === 0), 'Push item field');
        ++next;
        cursor += 8;
        require(length <= body.length - cursor, 'Push item cut short');
        items.push(Object.freeze({ id, status, payload: body.subarray(cursor, cursor + length), index: next - 1 }));
        cursor += length;
    }
    require(cursor === body.length, 'Push body length');
    return Object.freeze({ items: Object.freeze(items), heartbeat: count === 0 });
}
export function watchItems(source, paths) {
    const refuse = (path, why) => {
        throw new Error(`"${path}" ${why}`);
    };
    const single = 'is not pushed: a watch takes a number, a bool or an enum, a Field of its own or within one';
    const seen = new Set();
    const once = (path, item) => {
        const key = item.id + ' ' + item.first;
        if (seen.has(key))
            refuse(path, 'is in the watch already');
        seen.add(key);
        return Object.freeze(item);
    };
    if (Array.isArray(source))
        return Object.freeze(source.map(({ id, path, valueTypeId, read }) => {
            if (read.readManyScalar === undefined)
                refuse(path, single);
            const bytes = read.responseBytes;
            return once(path, { id, first: 0, bytes, of: bytes, typeId: valueTypeId });
        }));
    const model = source;
    return Object.freeze(paths.map(path => {
        const found = findEndpoint(model, path);
        if (found === undefined)
            throw new Error(`No endpoint at path "${path}"`);
        if (found.category !== 0)
            refuse(path, `is a ${found.category === 1 ? 'Command' : 'Service'}: a watch takes a Field`);
        const field = found.endpoint;
        let typeId = field.typeId, first = 0;
        const steps = found.member.match(/\.[^.[\]]+|\[\d+\]/g) ?? [];
        if (steps.join('') !== found.member)
            throw new Error(`No member at path "${path}"`);
        for (const step of steps) {
            const type = model.types[typeId];
            const at = step.startsWith('.') && type.kind === 3
                ? type.members.findIndex(member => member.name === step.slice(1))
                : step.startsWith('[') && type.kind === 4 ? Number(step.slice(1, -1)) : -1;
            if (type.kind === 3 && at >= 0) {
                for (const member of type.members.slice(0, at))
                    first += model.types[member.typeId].wireBytes;
                typeId = type.members[at].typeId;
            }
            else if (type.kind === 4 && at >= 0 && at < type.elementCount) {
                typeId = type.elementTypeId;
                first += at * model.types[typeId].wireBytes;
            }
            else {
                throw new Error(`No member at path "${path}"`);
            }
        }
        const type = model.types[typeId];
        if (type.kind !== 1 && type.kind !== 2)
            refuse(path, single);
        return once(path, {
            id: field.id,
            first,
            bytes: type.wireBytes,
            of: model.types[field.typeId].wireBytes,
            typeId
        });
    }));
}
const crcTable = Array.from({ length: 16 }, (_, i) => {
    for (let bit = 0; bit < 4; ++bit)
        i = (i >>> 1) ^ (i & 1 ? 0xedb88320 : 0);
    return i >>> 0;
});
const crc32 = (crc, bytes) => {
    for (const byte of bytes) {
        crc ^= byte;
        crc = (crc >>> 4) ^ crcTable[crc & 15];
        crc = (crc >>> 4) ^ crcTable[crc & 15];
    }
    return crc;
};
const bitsAt = (bytes, at, bit, mask) => (bytes[at + (bit >> 3)] >> (bit & 7)) & mask;
function holdList(value, given, session, pieceBytes) {
    // The parts of one Field together: the device then reads it once for all of them.
    const first = new Map();
    given.forEach(({ id }, i) => first.has(id) || first.set(id, i));
    const order = given.map((_, i) => i).sort((a, b) => first.get(given[a].id) - first.get(given[b].id) || a - b);
    const items = order.map(i => given[i]);
    const image = new Uint8Array(listHeaderBytes + itemBytes * items.length);
    const view = viewOf(image);
    view.setUint32(0, listMagic, true);
    image[5] = value.mode;
    view.setUint16(6, items.length, true);
    view.setUint32(8, value.periodMs, true);
    view.setUint32(12, value.heartbeatMs, true);
    view.setUint32(16, value.leaseMs, true);
    items.forEach((item, i) => [item.id, item.first, item.bytes].forEach((part, k) => view.setUint32(listHeaderBytes + itemBytes * i + 4 * k, part, true)));
    const begin = new Uint8Array(5);
    viewOf(begin).setUint32(0, session, true);
    return {
        items,
        order,
        image,
        crc: crc32(crc32(-1, begin), image.subarray(listHeaderBytes)),
        valueBytes: items.reduce((sum, item) => sum + item.bytes, 0),
        pieceBytes
    };
}
// Whether a push proves by its stamp that it is of this list, and as the device made it.
const isOf = (list, frame) => frame.length >= listPushBytes &&
    viewOf(frame).getUint32(headerBytes, true) ===
        ~crc32(crc32(list.crc, frame.subarray(0, headerBytes)), frame.subarray(36)) >>> 0;
// The values of a push of this list. A flag without a name here may have moved them: none then.
function readListPush(frame, list) {
    const form = frame[40];
    require((form & ~3) === 0, 'Push form');
    const count = list.items.length;
    // The bits that say which items are there; a single one is there, or there is no push.
    const presence = (form & withPresence) !== 0 && count > 1;
    const states = listPushBytes + (presence ? Math.ceil(count / 8) : 0);
    const there = list.items.map((_, i) => i).filter(i => !presence || bitsAt(frame, listPushBytes, i, 1));
    let cursor = states + ((form & withStates) !== 0 ? Math.ceil(there.length / 4) : 0);
    require(frame.length === there.reduce((end, i) => end + list.items[i].bytes, cursor), 'Push body length');
    return Object.freeze(there.map((place, n) => {
        const { id, bytes } = list.items[place];
        const state = (form & withStates) !== 0 ? bitsAt(frame, states, 2 * n, 3) : 0;
        const payload = frame.subarray(cursor, state === 0 ? cursor + bytes : cursor);
        cursor += bytes;
        // ReadMany's words for it: 3 unavailable, 4 not read, and so is one without a name here.
        return Object.freeze({ id, status: state === 0 ? 0 : state === 1 ? 3 : 4, payload, index: list.order[place] });
    }).sort((a, b) => a.index - b.index));
}
// The host's half of one watch: start(), due(now) -> the subscribe.bin Resource WRITE to send
// now, sent(now), refused(), stop(), onPush(frame). One u32 millisecond clock. With the
// capability of a device that offers lists it agrees on a list, and else on ids; the calls and
// what comes are the same.
/**
 * The host's half of one watch; one u32 millisecond clock. Send what due() gives in its order: a
 * long list is several writes, one each time it is asked.
 */
export class PushSubscriber {
    #wanted = null;
    #list = null;
    #session = 0;
    #file = 0;
    #running = false;
    #writeDue = false;
    #lastWrite = 0;
    #lastSequence = 0;
    #haveSequence = false;
    #problem = '';
    #refusal = '';
    // Of a list: how much of it went, whether what due() gave last was its lease, and how many
    // pushes in a row did not prove to be of it.
    #written = 0;
    #renewing = false;
    #misfits = 0;
    // It was written since the last push: a device that began anew counts from 1 again.
    #anew = false;
    start(subscription, session, fileIndex, capability) {
        const given = 'items' in subscription ? subscription.items : undefined;
        const { model, ...settings } = { heartbeatMs: 0, model: undefined, ...subscription };
        const ids = given ? given.map(item => item.id) : subscription.ids;
        const value = { ...settings, ids };
        const no = (why) => {
            this.#problem = why;
            return false;
        };
        if (!u32(session) || session === 0 || !u32(fileIndex) || !Array.isArray(ids) ||
            ids.length === 0 || value.mode === SubscriptionMode.Off ||
            !(given ? timed(value) : wellFormed(value)))
            return no('not a watch: it takes a session, a mode, a period, a lease and each value once');
        if (capability !== undefined && !offered(capability, value))
            return no('the device does not offer that: so many values, this mode, period or lease');
        let list = null;
        if (capability?.lists === undefined) {
            if (given?.some(item => item.bytes !== item.of))
                return no('this device pushes whole Fields only: it was built before SDK 1.8.0');
        }
        else {
            const widths = given ? [] : fieldBytes(ids, model);
            if (widths === undefined)
                return no('how wide these Fields are is not known: parse the description first, or give ' +
                    'the right one as model where this page has parsed two that differ');
            const items = given ?? ids.map((id, i) => ({ id, first: 0, bytes: widths[i], of: widths[i], typeId: 0 }));
            list = holdList(value, items, session, capability.pieceBytes);
            const most = listPushBytes + list.valueBytes + Math.ceil(items.length / 4) +
                (value.mode === SubscriptionMode.Changed && items.length > 1
                    ? Math.ceil(items.length / 8) : 0);
            if (most > capability.pushBytes)
                return no(`these values take a push of ${most} bytes: the device's largest has ` +
                    `${capability.pushBytes} (DeviceServerOptions::pushBytes)`);
            if (items.some(item => item.bytes !== item.of && item.of > capability.partBytes))
                return no('the device pushes parts only of Fields up to ' +
                    `${capability.partBytes} bytes (DeviceServerOptions::partBytes)`);
        }
        this.#problem = '';
        this.#refusal = list ? 'the device refused the list'
            : 'the device refused the ids' +
                (capability ? ''
                    : ': one built since SDK 1.8.0 takes a list, so give start() what its ' +
                        'subscribe.bin offers');
        this.#wanted = Object.freeze({ ...value, ids: Object.freeze([...ids]) });
        this.#list = list;
        this.#session = session;
        this.#file = fileIndex;
        this.#running = true;
        this.#haveSequence = this.#anew = false;
        this.#writeAll();
        return true;
    }
    // The whole of it is due, from the beginning.
    #writeAll() {
        this.#written = 0;
        this.#misfits = 0;
        this.#writeDue = true;
    }
    stop() {
        if (!this.#running)
            return;
        this.#running = false;
        this.#writeDue = true;
    }
    /**
     * The device's answer to the last write was not Ok: the watch is over, and problem says so.
     * The lease of a list that it knows no more: the list is due once again, and the watch goes on.
     * Not for the answer to a write of before the last start(), which is not about this watch.
     */
    refused() {
        if (this.#running && this.#list && this.#renewing) {
            this.#writeAll();
            return;
        }
        if (this.#running)
            this.#problem = this.#refusal;
        this.#running = false;
        this.#writeDue = false;
    }
    get running() {
        return this.#running;
    }
    get subscription() {
        return this.#wanted;
    }
    /** Why start() gave false, or the device refused, in words; '' of a watch that goes on. May still change. */
    get problem() {
        return this.#problem;
    }
    /** The subscribe.bin Resource WRITE to send now, or null. */
    // The first write, a further piece of a list, a renewal at half the lease, or the stop.
    due(now) {
        const list = this.#list;
        if (!this.#writeDue && this.#running &&
            ((now - this.#lastWrite) >>> 0) >= Math.floor(this.#wanted.leaseMs / 2))
            this.#writeDue = true;
        if (!this.#writeDue)
            return null;
        if (list === null)
            return this.#packet(encodeSubscription(this.#running ? this.#wanted :
                // An Off subscription carries no period or lease.
                { mode: SubscriptionMode.Off, ids: [] }));
        const end = this.#pieceEnd(list);
        this.#renewing = this.#running && end === this.#written;
        if (this.#running && !this.#renewing)
            return this.#packet(list.image.subarray(this.#written, end), this.#written, end === list.image.length);
        // Its lease, by the CRC-32 of the list alone; or a list without items, which ends it.
        const short = new Uint8Array(this.#running ? renewalBytes : listHeaderBytes);
        const view = viewOf(short);
        view.setUint32(0, listMagic, true);
        if (this.#running) {
            short[5] = renew;
            view.setUint32(8, ~list.crc, true);
        }
        return this.#packet(short);
    }
    // Several in a row, and the list is written again; not so while it is on its way.
    #misfit() {
        if (this.#list !== null && !this.#writeDue && ++this.#misfits >= mostMisfits)
            this.#writeAll();
    }
    // A piece is of whole items, and the first has the head before them.
    #pieceEnd({ image, pieceBytes }) {
        const from = this.#written || listHeaderBytes;
        const room = pieceBytes - (from - this.#written);
        return Math.min(image.length, from + Math.floor(room / itemBytes) * itemBytes);
    }
    #packet(payload, cursor = 0, final = true) {
        const packet = new Uint8Array(16 + payload.length);
        const view = viewOf(packet);
        packet[0] = resourceWrite;
        view.setUint32(1, this.#file, true);
        view.setBigUint64(5, BigInt(cursor), true);
        packet[13] = final ? 1 : 0;
        view.setUint16(14, payload.length, true);
        packet.set(payload, 16);
        return packet;
    }
    sent(now) {
        const list = this.#list;
        this.#writeDue = false;
        this.#lastWrite = now >>> 0;
        if (list === null || !this.#running)
            return;
        this.#written = this.#pieceEnd(list);
        this.#writeDue = this.#written < list.image.length;
        this.#anew ||= !this.#renewing && !this.#writeDue;
    }
    // One push: {status, items, sequence, missed, heartbeat, deviceMs}; its values borrow the frame.
    onPush(frame) {
        const list = this.#list;
        let push;
        try {
            push = decodePush(frame);
        }
        catch {
            return Object.freeze({ status: PushStatus.Malformed });
        }
        // The session has the one list, number 0.
        if (!this.#running || push.session !== this.#session ||
            (list !== null && push.body.length > 8 && push.body[8] >> 4 !== 0))
            return Object.freeze({ status: PushStatus.NotOurs });
        const ahead = (push.sequence - this.#lastSequence) | 0;
        const late = this.#haveSequence && ahead <= 0 && !this.#anew;
        let decoded, deviceMs;
        try {
            if (list === null) {
                if (late)
                    return Object.freeze({ status: PushStatus.Stale });
                decoded = decodePushItems(push.body, this.#wanted.ids, this.#wanted.mode);
            }
            else {
                const bytes = bytesOf(frame);
                if (!isOf(list, bytes)) {
                    // Damaged, or the device holds another list than this side believes.
                    this.#misfit();
                    return Object.freeze({ status: PushStatus.Malformed });
                }
                decoded = { items: readListPush(bytes, list), heartbeat: false };
                deviceMs = viewOf(bytes).getUint32(36, true);
            }
        }
        catch {
            return Object.freeze({ status: PushStatus.Malformed });
        }
        if (late) {
            // Old ones and nothing else: the device counts from another place than this side believes.
            this.#misfit();
            return Object.freeze({ status: PushStatus.Stale });
        }
        this.#misfits = 0;
        const missed = this.#haveSequence && ahead > 0 ? ahead - 1 : 0;
        this.#anew = false;
        this.#lastSequence = push.sequence;
        this.#haveSequence = true;
        return Object.freeze({
            status: PushStatus.Ok,
            items: decoded.items,
            sequence: push.sequence,
            missed,
            heartbeat: decoded.heartbeat,
            ...(deviceMs === undefined ? {} : { deviceMs })
        });
    }
}
