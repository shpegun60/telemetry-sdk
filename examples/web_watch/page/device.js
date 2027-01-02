// A page's connection to a device over one WebSocket: each message is one whole frame, as a
// DeviceServer takes it with receiveFrame(). Authors: Ruslan Kovtun (shpegun60), codexAi. MIT.
import {EncodedBackend, Status} from '/lib/client/web/Client.js';
import {DynamicClient} from '/web/DynamicClient.js';
import {
	PushStatus,
	PushSubscriber,
	SubscriptionMode,
	decodeSubscribeCapability,
	isPush,
	subscribePath,
	watchItems
} from '/web/push.js';
import {decodeValue, parseDescriptor} from '/web/telemetry.js';

const now = () => performance.now() >>> 0;

// {model, watch(paths, options, show), closed: a Promise, close()}
export async function connect(url)
{
	const socket = new WebSocket(url);
	socket.binaryType = 'arraybuffer';
	const closed = new Promise(resolve => socket.addEventListener('close', resolve));
	await new Promise((resolve, reject) => {
		socket.addEventListener('open', resolve);
		closed.then(() => reject(new Error('The device does not answer')));
	});

	// ---- What comes: a push, the reply to a value's request, or the reply to a file's ----
	const waiting = [];
	let pushed = () => {
	};
	const backend = new EncodedBackend(packet => socket.send(packet));
	socket.addEventListener('message', ({data}) => {
		const frame = new Uint8Array(data);
		if (isPush(frame))
			pushed(frame);
		else if (frame[0] === 0x54)
			backend.receive(frame);
		else
			waiting.shift()?.resolve(frame);
	});
	closed.then(() => {
		for (const {reject} of waiting.splice(0))
			reject(new Error('The connection ended'));
	});

	// ---- Files: one request after the other ----
	const ask = packet => new Promise((resolve, reject) => {
		if (socket.readyState !== WebSocket.OPEN)
			return reject(new Error('The connection ended'));
		waiting.push({resolve, reject});
		socket.send(packet);
	});
	// A LIST (1) from a place, or a READ (3) of a file from a cursor, to its end.
	const whole = async (operation, file) => {
		const parts = [];
		for (let cursor = 0n, ended = false; !ended;) {
			const packet = new DataView(new ArrayBuffer(operation === 1 ? 9 : 13));
			packet.setUint8(0, operation);
			if (operation === 3)
				packet.setUint32(1, file, true);
			packet.setBigUint64(operation === 1 ? 1 : 5, cursor, true);
			const reply = await ask(packet.buffer);
			if (reply[0] !== 0 || reply.length < 12)
				throw new Error(`The device refused a file: ${reply[0]}`);
			cursor = new DataView(reply.buffer).getBigUint64(1, true);
			ended = reply[9] === 1;
			parts.push(reply.subarray(12));
		}
		return new Uint8Array(await new Blob(parts).arrayBuffer());
	};
	const write = async (file, bytes) => {
		const packet = new Uint8Array(16 + bytes.length), view = new DataView(packet.buffer);
		packet[0] = 4;
		view.setUint32(1, file, true);
		packet[13] = 1;
		view.setUint16(14, bytes.length, true);
		packet.set(bytes, 16);
		return (await ask(packet))[0] === 0;
	};

	// ---- The opening: the list of files, the description, a session ----
	const names = [], list = await whole(1);
	for (let at = 0; at < list.length;) {
		const end = at + 2 + list[at] + 256 * list[at + 1];
		names.push(new TextDecoder().decode(list.subarray(at + 2, end)));
		at = end;
	}
	const fileOf = name => names.indexOf(name);
	const descriptor = await whole(3, fileOf('/telemetry/descriptor.bin'));
	const model = parseDescriptor(descriptor);
	const session = crypto.getRandomValues(new Uint32Array(1))[0] || 1;
	if (!await write(fileOf('/telemetry/session.bin'),
	                 new Uint8Array(new Uint32Array([ session ]).buffer)))
		throw new Error('The device took no session');
	const client = new DynamicClient({backend});
	if (client.admit(model, descriptor.slice(0, 64), session) !== Status.Ok)
		throw new Error('The description is not admitted');
	const file = fileOf(subscribePath);
	const offered = file < 0 ? undefined : decodeSubscribeCapability(await whole(3, file));

	// ---- The values at these paths, every so many milliseconds ----
	// show(values, {missed, deviceMs}) gets them in the order of the paths, undefined where the
	// device could not read one. The device sends them by itself where it can, as a list or by ids,
	// and else each is asked for. One at a time: stop() the one before. Gives {how, why, stop()}.
	const watch = (paths, periodMs, show) => {
		const items = watchItems(model, paths), values = new Array(paths.length);
		const subscriber = new PushSubscriber();
		const pushes = offered !== undefined && subscriber.start({
			mode : SubscriptionMode.Every,
			periodMs : Math.max(periodMs, offered.minPeriodMs),
			leaseMs : 10000,
			items
		},
		                                                         session, file, offered);
		if (!pushes) {
			const handles = paths.map(path => client.endpoint(path));
			let going = true;
			(async () => {
				while (going && socket.readyState === WebSocket.OPEN) {
					const begun = now();
					for (const [i, handle] of handles.entries()) {
						const result = await handle.read();
						values[i] = result.valueStatus === 'Ok' ? result.value : undefined;
					}
					if (going)
						show(values, {missed : 0});
					await new Promise(
					    next => setTimeout(next, Math.max(0, periodMs - (now() - begun))));
				}
			})();
			return {
				how : 'asked for',
				why : subscriber.problem,
				stop() {
				    going = false;
				}
			};
		}
		pushed = frame => {
			const event = subscriber.onPush(frame);
			if (event.status !== PushStatus.Ok)
				return;
			for (const {index, status, payload} of event.items)
				values[index] =
				    status === 0 ? decodeValue(model, items[index].typeId, payload) : undefined;
			show(values, event);
		};
		// What is due goes out in its order: the list piece by piece, its lease, its end.
		let writing = false;
		const turn = async () => {
			if (writing)
				return;
			writing = true;
			try {
				for (let packet = subscriber.due(now()); packet; packet = subscriber.due(now())) {
					subscriber.sent(now());
					if ((await ask(packet))[0] !== 0)
						subscriber.refused();
				}
			} catch {
				clearInterval(timer); // the connection ended, and with it the watch
			}
			writing = false;
		};
		const timer = setInterval(turn, 250);
		turn();
		return {
			how : offered.lists ? 'a list' : 'by ids',
			why : '',
			stop() {
			    subscriber.stop();
			    pushed = () => {
			    };
			    turn().then(() => clearInterval(timer));
			}
		};
	};
	return {model, watch, closed, close : () => socket.close()};
}
