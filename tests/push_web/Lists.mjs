// push.js on a device that offers lists: the bytes of Lists.cpp, and bytes for it. MIT.
import assert from 'node:assert/strict';
import {readFileSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {pathToFileURL} from 'node:url';

const load = name => import(pathToFileURL(process.argv[name]).href);
const push = await load(2), {decodeValue, parseDescriptor} = await load(3);
const folder = process.argv[4];
const file = name => new Uint8Array(readFileSync(join(folder, name)));
const hex = bytes => Array.from(bytes, b => b.toString(16).padStart(2, '0')).join('');
const {PushStatus, PushSubscriber, SubscriptionMode, watchItems} = push;
let checks = 0;
const equal = (actual, expected, what) => {
	++checks;
	assert.deepEqual(actual, expected, what);
};
const session = 0x51, index = 4;

const capability = push.decodeSubscribeCapability(file('lists-capability.bin'));
equal(capability, {
	maxItems : 40,
	minPeriodMs : 10,
	minLeaseMs : 500,
	maxLeaseMs : 60000,
	pushBytes : 400,
	modes : 3,
	lists : 1,
	pieceBytes : 112,
	partBytes : 2048
},
      'what the device offers');
for (const at of [0, 4, 5, 20, 22]) {
	const bad = file('lists-capability.bin');
	bad[at] = bad[at + 1] = at === 5 ? 2 : 0;
	++checks;
	assert.throws(() => push.decodeSubscribeCapability(bad), /Subscribe capability/, `byte ${at}`);
}

// Of a device made later: a mode and bytes that nobody knows here are passed over, and not kept.
const later = new Uint8Array([...file('lists-capability.bin'), 1, 2, 3, 4 ]);
later[5] |= 0xfc;
equal(push.decodeSubscribeCapability(later), capability, 'what is not known in an offer');

// What C++ took of each push.
const expected = Object.fromEntries(
    readFileSync(join(folder, 'lists.txt'), 'utf8').trim().split('\n').map(line => {
	    const [name, sequence, deviceMs, ...items] = line.trim().split(' ');
	    return [
		    name, {
			    sequence : Number(sequence),
			    deviceMs : Number(deviceMs),
			    items : items.map(item => {
		            const [index, status, payload] = item.split(':');
		            return {index : Number(index), status : Number(status), payload};
			    })
		    }
	    ];
    }));
const took = (subscriber, name, missed) => {
	const event = subscriber.onPush(file(name)), wanted = expected[name];
	equal([ event.status, event.sequence, event.deviceMs, event.missed, event.heartbeat ],
	      [ PushStatus.Ok, wanted.sequence, wanted.deviceMs, missed, false ], name);
	equal(event.items.map(({index, status, payload}) => ({index, status, payload : hex(payload)})),
	      wanted.items, name + ' items');
	return event;
};
// Everything that is due, held against the files of C++ byte for byte; returned as written.
const writes = (subscriber, name, count, now) => {
	const made = [];
	for (let packet = subscriber.due(now); packet; packet = subscriber.due(now)) {
		equal(hex(packet), hex(file(`${name}-${made.length}.bin`)),
			  `${name}, write ${made.length}`);
		made.push(packet);
		subscriber.sent(now);
	}
	equal(made.length, count, `${name} in ${count}`);
	return made;
};

// ---- Before the description is parsed nobody knows how wide a Field is ----
const every = {
	mode : SubscriptionMode.Every,
	periodMs : 100,
	leaseMs : 2000
};
const byIds = new PushSubscriber();
equal(byIds.start({...every, ids : [ 0, 4 ]}, session, index, capability), false, 'no widths yet');
equal(/how wide/.test(byIds.problem) && byIds.due(0) === null, true, 'and it says so');

const model = parseDescriptor(file('lists-descriptor.bin'));
const paths = [ 'm/Speed', 'm/Frame.Volt', 'm/Frame.Raw[3]', 'm/Many[299]', 'm/Mode', 'm/Sensor' ];
const mixed = watchItems(model, paths);
const subscriber = new PushSubscriber();
equal(subscriber.start({...every, items : mixed}, session, index, capability), true,
      subscriber.problem);
writes(subscriber, 'mixed', 1, 1000);
const first = took(subscriber, 'mixed-push-1.bin', 0);
equal(first.items.map(item => decodeValue(model, mixed[item.index].typeId, item.payload)),
      [ 1.5, 230.5, 4, 0, 1, 77 ], 'decoded by the items\' types');
took(subscriber, 'mixed-push-2.bin', 0);
took(subscriber, 'mixed-push-5.bin', 2);
equal(subscriber.onPush(file('mixed-push-2.bin')).status, PushStatus.Stale, 'one of before');
const [lease] = writes(subscriber, 'lease', 1, 2000);

// One byte changed anywhere, and nothing of it is shown; three in a row, and the list goes again.
const damaged = at => {
	const frame = file('mixed-push-5.bin');
	frame[at] ^= 1;
	return frame;
};
const shown = Array
                  .from({length : file('mixed-push-5.bin').length},
                        (_, at) => {
	                        const one = new PushSubscriber();
	                        one.start({...every, items : mixed}, session, index, capability);
	                        one.sent(0);
	                        return one.onPush(damaged(at)).status;
                        })
                  .filter(status => status === PushStatus.Ok);
equal(shown.length, 0, 'a damaged push');
// The old one before it was the first of three that do not fit.
equal([ subscriber.onPush(damaged(45)).status, subscriber.due(2001) ],
      [ PushStatus.Malformed, null ], 'dropped');
subscriber.onPush(damaged(47));
equal(hex(subscriber.due(2001)), hex(file('mixed-0.bin')), 'after three the whole list');
subscriber.sent(2001);
// The device knows the list no more and refuses its lease: the list again, and the watch goes on.
subscriber.due(3100);
subscriber.sent(3100);
subscriber.refused();
equal([ subscriber.running, hex(subscriber.due(3100)) ], [ true, hex(file('mixed-0.bin')) ],
      'a lease refused');
subscriber.sent(3100);
subscriber.refused();
equal([ subscriber.running, subscriber.due(9000), subscriber.problem ],
      [ false, null, 'the device refused the list' ], 'a list refused ends it');
subscriber.start({...every, items : mixed}, session, index, capability);
subscriber.sent(0);
subscriber.stop();
const [stop] = writes(subscriber, 'stop', 1, 1);

// ---- Only what changed, in pieces ----
const row = watchItems(model, Array.from({length : 40}, (_, i) => `m/Many[${i}]`));
const changed = {
	mode : SubscriptionMode.Changed,
	periodMs : 50,
	heartbeatMs : 1000,
	leaseMs : 5000
};
equal(subscriber.start({...changed, items : row}, session, index, capability), true,
      subscriber.problem);
const pieces = writes(subscriber, 'row', 5, 3000);
took(subscriber, 'row-push-1.bin', 0);
equal(took(subscriber, 'row-push-2.bin', 0).items.map(item => item.index), [ 3, 39 ],
      'two of forty');
equal(took(subscriber, 'row-push-3.bin', 0).items.length, 40, 'a heartbeat has all of them');
subscriber.sent(3000 + 2500);
const renewal = subscriber.due(20000);

// The parts of one Field go together and come as they were asked for.
const apart = watchItems(model, [ 'm/Frame.Volt', 'm/Speed', 'm/Frame.Raw[3]' ]);
equal(subscriber.start({...every, items : apart}, session, index, capability), true,
      subscriber.problem);
const asked = new DataView(subscriber.due(0).buffer, 36);
equal([ 0, 1, 2 ].map(i => [asked.getUint32(12 * i, true), asked.getUint32(12 * i + 4, true)]),
      [ 0, 2, 1 ].map(i => [apart[i].id, apart[i].first]), 'the two of m/Frame side by side');

// ---- The page of before, by ids, unchanged: what comes has ids, statuses and bytes ----
const [speed, sensor] = [ 'm/Speed', 'm/Sensor' ].map(path => watchItems(model, [ path ])[0].id);
const before = new PushSubscriber();
equal(before.start({...every, ids : [ speed, sensor ]}, session, index, capability), true,
      before.problem);
equal(hex(before.due(0).subarray(36)),
      hex(new Uint8Array(new Uint32Array([ speed, 0, 4, sensor, 0, 4 ]).buffer)),
      'whole Fields, by the widths of the description');

// ---- Refused, in words, and nothing is sent ----
const refused = (what, subscription, words, offer = capability) => {
	const one = new PushSubscriber();
	equal([ one.start(subscription, session, index, offer), one.due(0) ], [ false, null ], what);
	equal(words.test(one.problem), true, `${what}: ${one.problem}`);
};
refused('more than it takes', {...every, items : [...row, ...mixed ]}, /does not offer/);
refused('a short period', {...every, periodMs : 9, items : row}, /does not offer/);
refused('no heartbeat', {...changed, heartbeatMs : 0, items : row}, /not a watch/);
refused('a large push', {...every, items : row}, /take a push of 211 bytes/,
        {...capability, pushBytes : 210});
refused('a large Field', {...every, items : row}, /up to 1000 bytes/,
        {...capability, partBytes : 1000});
const old = push.decodeSubscribeCapability(file('capability.bin'));
refused('members on a device of before', {...every, items : mixed}, /before SDK 1\.8\.0/, old);
equal(new PushSubscriber().start({...every, items : watchItems(model, [ 'm/Speed' ])}, session, 0,
                                 old),
      true, 'whole Fields go there');
const thrown = (items, words) => {
	++checks;
	assert.throws(items, words);
};
// As 1.7.0 let a page start: without what the device offers. It refuses the ids, and the words say what to do.
const blind = new PushSubscriber();
equal(blind.start({...every, ids : [ speed ]}, session, index), true, 'ids for any device');
blind.sent(0);
blind.refused();
equal(/^the device refused the ids: .*give start\(\) what/.test(blind.problem), true,
      blind.problem);
thrown(() => watchItems(model, [ 'm/Speet' ]), /^Error: No endpoint at path "m\/Speet"$/);
thrown(() => watchItems(model, [ 'm/Many[300]' ]), /^Error: No member at path "m\/Many\[300\]"$/);
for (const path of ['m/Speed[x]', 'm/Speed.', 'm/Speed[]', 'm/Many[3]junk', 'm/Many[3]]'])
	thrown(() => watchItems(model, [ path ]), /^Error: No (member|endpoint) at path/);
thrown(() => watchItems(model, [ 'm/Frame' ]), /"m\/Frame" is not pushed/);
thrown(() => watchItems(model, [ 'm/Start' ]), /"m\/Start" is a Command/);
thrown(() => watchItems(model, [ 'm/Many[1]', 'm/Many[1]' ]), /is in the watch already/);
// A Field of generated code, whole.
const generated = {
	id : speed,
	path : 'm/Speed',
	valueTypeId : 10,
	read : {responseBytes : 4, readManyScalar : 10}
};
equal(watchItems([ generated ]), [ {id : speed, first : 0, bytes : 4, of : 4, typeId : 10} ],
      'generated');
thrown(() => watchItems([ {...generated, read : {responseBytes : 24}} ]),
       /"m\/Speed" is not pushed/);

// ---- And back: this side's writes, and a push that it makes with a CRC-32 of its own ----
const crc32 = (crc, bytes) => bytes.reduce((sum, byte) => {
	sum ^= byte;
	for (let bit = 0; bit < 8; ++bit)
		sum = (sum >>> 1) ^ (sum & 1 ? 0xedb88320 : 0);
	return sum >>> 0;
}, crc >>> 0);
const made = new Uint8Array(32 + 9 + 1 + 1 + 6), view = new DataView(made.buffer);
made.set([ 0x54, 0x45, 0x51, 0x31, 1, 2, 8 ]);
view.setUint32(8, session, true);
view.setUint32(12, 9, true);
view.setUint32(20, made.length - 32, true);
view.setUint32(36, 123456, true);
made.set([ 3, 0b100100, 0b0100, 0xcd, 0xab ],
         40); // presence and states; places 2 and 5, 5 unavailable
const list = crc32(crc32(0xffffffff, [ session, 0, 0, 0, 0 ]), file('mixed-0.bin').subarray(36));
view.setUint32(32, ~crc32(crc32(list, made.subarray(0, 32)), made.subarray(36)) >>> 0, true);
pieces.forEach((piece, i) => writeFileSync(join(folder, `js-row-${i}.bin`), piece));
writeFileSync(join(folder, 'js-lease.bin'), renewal);
writeFileSync(join(folder, 'js-stop.bin'), stop);
writeFileSync(join(folder, 'js-push.bin'), made);
equal(lease.length, 28, 'a lease is twelve bytes');
// A device that began anew counts from 1: once it has the list again, its first push is believed.
const sealed = (sequence, body, form = 0) => {
	const frame = new Uint8Array(41 + body.length), at = new DataView(frame.buffer);
	frame.set(made.subarray(0, 32));
	at.setUint32(12, sequence, true);
	at.setUint32(20, frame.length - 32, true);
	frame[40] = form;
	frame.set(body, 41);
	const items = crc32(crc32(0xffffffff, [ session, 0, 0, 0, 0 ]),
	                    new Uint8Array(new Uint32Array([ speed, 0, 4 ]).buffer));
	at.setUint32(32, ~crc32(crc32(items, frame.subarray(0, 32)), frame.subarray(36)) >>> 0, true);
	return frame;
};
const again = new PushSubscriber();
again.start({...every, items : watchItems(model, [ 'm/Speed' ])}, session, index, capability);
again.sent(0);
const statuses = (...sequences) =>
    sequences.map(n => again.onPush(sealed(n, [ 1, 2, 3, 4 ])).status);
equal(statuses(300, 1), [ PushStatus.Ok, PushStatus.Stale ], 'no push of before');
const sent = now => {
	const length = again.due(now).length;
	again.sent(now);
	return length;
};
equal(sent(1000), 16 + 12, 'its lease');
again.refused(); // the device that began anew does not know it
equal(sent(1000), 16 + 32, 'and gets the list');
equal(statuses(1, 2, 2), [ PushStatus.Ok, PushStatus.Ok, PushStatus.Stale ], 'after a restart');
// One of before out of its order: the next are old beside it, and after three the list goes again.
equal(statuses(900, 3, 4, 5), [ PushStatus.Ok, ...Array(3).fill(PushStatus.Stale) ],
      'out of order');
equal(sent(1001), 16 + 32, 'the whole list');
equal(statuses(6, 7), [ PushStatus.Ok, PushStatus.Ok ], 'and the device is believed');
// The same three while a lease waits for its answer, and that is a refusal: the watch goes on.
equal([ sent(2001), ...statuses(5, 5, 5) ], [ 16 + 12, ...Array(3).fill(PushStatus.Stale) ],
      'old ones beside a lease');
again.refused();
equal([ again.running, sent(2001) ], [ true, 16 + 32 ], 'the list goes again');
again.refused();
equal([ again.running, again.due(9000) ], [ false, null ], 'and refused, it ends');

// A flag without a name may have moved the values: nothing of such a push is taken, and as it is of
// this list, the list does not go again for it. A state without one is of its value alone.
again.start({...every, items : watchItems(model, [ 'm/Speed' ])}, session, index, capability);
sent(0);
equal([ 4, 8, 4, 12, 4 ].map((form, i) => again.onPush(sealed(i + 1, [ 1, 2, 3, 4 ], form)).status),
      Array(5).fill(PushStatus.Malformed), 'flags without a name');
equal([ again.due(1), again.onPush(sealed(6, [ 1, 2, 3, 4 ])).status ], [ null, PushStatus.Ok ],
      'and the next that is known');
const odd = new Uint8Array(made);
odd[42] = 0b1100; // of the two that are there the second
new DataView(odd.buffer)
    .setUint32(32, ~crc32(crc32(list, odd.subarray(0, 32)), odd.subarray(36)) >>> 0, true);
again.start({...every, items : mixed}, session, index, capability);
equal(again.onPush(odd).items.map(({index, status, payload}) => [index, status, payload.length]),
      [ [ 2, 0, 2 ], [ 5, 4, 0 ] ], 'a state without a name');

const reader = new PushSubscriber();
reader.start({...every, items : mixed}, session, index, capability);
reader.sent(0);
equal(reader.onPush(made).items.map(({index, status}) => [index, status]), [ [ 2, 0 ], [ 5, 3 ] ],
      'push.js takes it, too');
console.log(`Lists web: ${checks} checks, 0 failures`);
