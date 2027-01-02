// The web runtime's push module on a real device's bytes (Golden.cpp). MIT.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {join} from 'node:path';
import {pathToFileURL} from 'node:url';

const push = await import(pathToFileURL(process.argv[2]).href);
const {TelemetryFormatError} = await import(pathToFileURL(process.argv[3]).href);
const folder = process.argv[4];
const file = name => new Uint8Array(readFileSync(join(folder, name)));
const hex = bytes => Array.from(bytes, b => b.toString(16).padStart(2, '0')).join('');
let checks = 0;
const equal = (actual, expected, what) => {
	++checks;
	assert.deepEqual(actual, expected, what);
};

// The capability as the device serves it.
equal(push.decodeSubscribeCapability(file('capability.bin')), {
	maxItems : 32,
	minPeriodMs : 10,
	minLeaseMs : 500,
	maxLeaseMs : 60000,
	pushBytes : 546,
	modes : 3
},
      'the capability');
++checks;
assert.throws(() => push.decodeSubscribeCapability(file('capability.bin').subarray(0, 20)),
              TelemetryFormatError);

// The ids, from the device's own pushes.
const expect = Object.fromEntries(
    readFileSync(join(folder, 'expect.txt'), 'utf8').split('\n').filter(Boolean).map(line => {
	    const [name, session, sequence, count, ...items] = line.split(' ');
	    return [
		    name, {
			    session : Number(session),
			    sequence : Number(sequence),
			    count : Number(count),
			    items : items.map(
			        item => ({id : Number(item.split(':')[0]), payload : item.split(':')[1]}))
		    }
	    ];
    }));
const [voltage, count] = expect['every-1.bin'].items.map(item => item.id);
const flag = expect['changed-1.bin'].items[2].id;
const every = {
	mode : push.SubscriptionMode.Every,
	periodMs : 100,
	leaseMs : 2000,
	ids : [ voltage, count ]
};
const changed = {
	mode : push.SubscriptionMode.Changed,
	periodMs : 50,
	heartbeatMs : 200,
	leaseMs : 5000,
	ids : [ voltage, count, flag ]
};

// The writes, byte for byte as the C++ side makes them.
const subscriber = new push.PushSubscriber();
equal(subscriber.start(every, 0x51, 0), true, 'start');
equal(hex(subscriber.due(0)), hex(file('every-write.bin')), 'the Every write');
subscriber.sent(0);
equal(subscriber.due(500), null, 'nothing due before half the lease');
equal(hex(subscriber.due(1000)), hex(file('every-write.bin')), 'the renewal at half the lease');
subscriber.sent(1000);

// Every pushes: decoded as the C++ parser reads them, the skipped one counted.
for (const [name, missed] of [[ 'every-1.bin', 0 ], [ 'every-2.bin', 0 ], [ 'every-4.bin', 1 ]]) {
	const frame = file(name);
	equal(push.isPush(frame), true, name + ' is a push');
	const event = subscriber.onPush(frame);
	equal([ event.status, event.sequence, event.missed, event.heartbeat ],
	      [ push.PushStatus.Ok, expect[name].sequence, missed, false ], name);
	equal(event.items.map(item => ({id : item.id, payload : hex(item.payload)})),
	      expect[name].items, name + ' items');
}
equal(subscriber.onPush(file('every-2.bin')).status, push.PushStatus.Stale,
      'a replayed push is stale');
equal(subscriber.onPush(file('every-1.bin').subarray(0, 20)).status, push.PushStatus.Malformed,
      'a cut push');

// Changed: one item, then a heartbeat.
const watching = new push.PushSubscriber();
equal(watching.start(changed, 0x51, 0), true, 'start Changed');
equal(hex(watching.due(0)), hex(file('changed-write.bin')), 'the Changed write');
watching.sent(0);
for (const [name, heartbeat] of [[ 'changed-1.bin', false ], [ 'changed-2.bin', false ],
                                 [ 'changed-heartbeat.bin', true ]]) {
	const event = watching.onPush(file(name));
	equal([ event.status, event.heartbeat, event.items.length ],
	      [ push.PushStatus.Ok, heartbeat, expect[name].count ], name);
	equal(event.items.map(item => ({id : item.id, payload : hex(item.payload)})),
	      expect[name].items, name + ' items');
}
equal(push.decodePushItems(push.decodePush(file('changed-2.bin')).body, changed.ids,
                           push.SubscriptionMode.Changed)
          .items.map(item => item.id),
      [ flag ], 'the changed Field alone');
// A Field that is not there for a reason of a device made later: a status without a name.
equal(push.decodePushItems(
              new Uint8Array([
	              1, 0, flag & 255, (flag >> 8) & 255, (flag >> 16) & 255, flag >>> 24, 200, 0, 0, 0
              ]),
              changed.ids, push.SubscriptionMode.Changed)
          .items.map(item => [item.id, item.status, item.payload.length]),
      [ [ flag, 200, 0 ] ], 'a status without a name');
++checks;
assert.throws(() => push.decodePushItems(push.decodePush(file('changed-2.bin')).body, [ voltage ],
                                         push.SubscriptionMode.Changed),
              TelemetryFormatError, 'an item outside the subscription');

// The stop, and what is not ours.
watching.stop();
equal(hex(watching.due(100)), hex(file('stop-write.bin')), 'the stop write');
watching.sent(100);
equal(watching.onPush(file('changed-1.bin')).status, push.PushStatus.NotOurs,
      'after the stop, nothing is ours');
const other = new push.PushSubscriber();
other.start(every, 0x52, 0);
equal(other.onPush(file('every-1.bin')).status, push.PushStatus.NotOurs, 'another session');
equal(push.isPush(file('every-write.bin')), false, 'a Resource packet is no push');
++checks;
assert.throws(() => push.encodeSubscription({...every, ids : [ voltage, voltage ]}),
              TelemetryFormatError, 'an id twice');
equal(new push.PushSubscriber().start({...changed, heartbeatMs : 10}, 0x51, 0), false,
      'a heartbeat shorter than the period');

// A device that takes 40 Fields says so, and one push carries all 40.
equal(push.decodeSubscribeCapability(file('wide-capability.bin')).maxItems, 40,
      'the capability states the device\'s own 40');
equal(push.decodeSubscribeCapability(file('wide-capability.bin')).pushBytes, 434,
      'and a push of 40 two-byte Fields');
const wideIds = expect['wide-1.bin'].items.map(item => item.id);
equal(wideIds.length, 40, 'the golden push has 40');
const wide = new push.PushSubscriber();
equal(wide.start({...every, ids : wideIds}, 0x51, 0), true, 'start with 40');
equal(hex(wide.due(0)), hex(file('wide-write.bin')), 'the write of 40, byte for byte');
wide.sent(0);
const wideEvent = wide.onPush(file('wide-1.bin'));
equal(wideEvent.status, push.PushStatus.Ok, 'the push of 40 is ours');
equal(wideEvent.items.map(item => ({id : item.id, payload : hex(item.payload)})),
      expect['wide-1.bin'].items, 'all 40 Fields, in order, across the batch of 32');

// A device that offers lists, since SDK 1.8.0, is polled: this module says that it is no
// capability of its own.
equal(file('capability-lists.bin').length, 28, 'a device of SDK 1.8.0');
assert.throws(() => push.decodeSubscribeCapability(file('capability-lists.bin')),
              /Subscribe capability length/, 'offers lists, which this runtime does not take');
++checks;

// A device says what one request to it can name, and a subscriber given that
// refuses more before it is sent.
for (const [bytes, most] of [[ 512, 118 ], [ 128, 22 ]]) {
	const capability = push.decodeSubscribeCapability(file(`capability-${bytes}.bin`));
	equal(capability.maxItems, most, `${bytes} bytes take ${most} Fields`);
	const ids = Array.from({length : most + 1}, (_, i) => (Math.floor(i / 40) << 16) | (i % 40));
	const within = new push.PushSubscriber();
	equal(within.start({...every, ids : ids.slice(0, most)}, 0x51, 4, capability), true,
	      'exactly that many start');
	const packet = within.due(0);
	equal(packet.length <= bytes && packet.length + 4 > bytes, true,
	      'and fill the device\'s buffer');
	const refused = (what, subscription) => {
		const subscriber = new push.PushSubscriber();
		equal([ subscriber.start(subscription, 0x51, 4, capability), subscriber.due(0) ],
		      [ false, null ], `${what}: refused, nothing to send`);
	};
	refused('one Field more', {...every, ids});
	refused('a shorter period', {...every, periodMs : capability.minPeriodMs - 1});
	refused('a shorter lease', {...every, leaseMs : capability.minLeaseMs - 1});
	refused('a longer lease', {...every, leaseMs : capability.maxLeaseMs + 1});
	const everyOnly = {...capability, modes : 1};
	equal(new push.PushSubscriber().start(changed, 0x51, 4, everyOnly), false,
	      'a mode the device does not have');
	equal(new push.PushSubscriber().start({...every, ids}, 0x51, 4), true,
	      'without the capability the call takes what it always took');
}

console.log(`Push web: ${checks} checks, 0 failures`);
