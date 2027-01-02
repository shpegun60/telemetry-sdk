// A page's connection to a device over one WebSocket: each message is one whole frame, as a
// DeviceServer takes it with receiveFrame(). Authors: Ruslan Kovtun (shpegun60), codexAi. MIT.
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

// {model, watch(paths, periodMs, show), client(), closed: a Promise, close()}. An opening that
// fails leaves no connection behind, for the device keeps buffers for each.
export async function connect(url)
{
	const socket = new WebSocket(url);
	try {
		return await opened(socket);
	} catch (error) {
		socket.close();
		throw error;
	}
}

async function opened(socket)
{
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
	let backend;
	socket.addEventListener('message', ({data}) => {
		const frame = new Uint8Array(data);
		if (isPush(frame))
			pushed(frame);
		else if (frame[0] === 0x54)
			backend?.receive(frame);
		else
			waiting.shift()?.resolve(frame);
	});
	closed.then(() => {
		for (const {reject} of waiting.splice(0))
			reject(new Error('The connection ended'));
	});

	// ---- Files: one request after the other, for their answers have no number ----
	let last = Promise.resolve();
	const ask = packet => {
		const answer = last.then(() => new Promise((resolve, reject) => {
			                         if (socket.readyState !== WebSocket.OPEN)
				                         return reject(new Error('The connection ended'));
			                         waiting.push({resolve, reject});
			                         socket.send(packet);
		                         }));
		last = answer.catch(() => {
		                    });
		return answer;
	};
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
	const file = fileOf(subscribePath);
	let offered, unread = '';
	try {
		offered = file < 0 ? undefined : decodeSubscribeCapability(await whole(3, file));
	} catch (error) {
		unread = error.message; // a form that is not known here: its values are asked for
	}

	// ---- A client, for what is asked: a value, a value to be set, a Command ----
	// Its two files are loaded with the first use. A device whose page has all its values by
	// themselves, and asks nothing else, need not have them.
	let asking;
	const client = () => asking ??= (async () => {
		const [{EncodedBackend, Status}, {DynamicClient}] = await Promise.all(
		    [ import('/lib/client/web/Client.js'), import('/web/DynamicClient.js') ]);
		backend = new EncodedBackend(packet => socket.send(packet));
		const made = new DynamicClient({backend});
		if (made.admit(model, descriptor.slice(0, 64), session) !== Status.Ok)
			throw new Error('The description is not admitted');
		return made;
	})();

	// ---- What a watch has to write: its list piece by piece, its lease, its end ----
	// One subscriber for the connection: the device has one list, and start() puts the next in the
	// place of the one before. An answer to a write of before is not about the watch of now.
	const subscriber = new PushSubscriber();
	let current = 0, writing = false;
	let refused = () => {
	};
	let replaced = () => {
	};
	const turn = async () => {
		if (writing)
			return;
		writing = true;
		try {
			for (let packet = subscriber.due(now()); packet; packet = subscriber.due(now())) {
				const mine = current;
				subscriber.sent(now());
				if ((await ask(packet))[0] === 0 || mine !== current)
					continue;
				const ran = subscriber.running;
				subscriber.refused();
				if (ran && !subscriber.running)
					refused();
			}
		} catch {
			// The connection ended, and with it the watch.
		}
		writing = false;
	};

	// ---- The values at these paths, every so many milliseconds ----
	// show(values, {missed, deviceMs}) gets them in the order of the paths, in a new array each time,
	// undefined where the device could not read one. The device sends them by itself where it can, as a
	// list or by ids, and else each is asked for. One at a time: the next watch() is in the place of
	// the one before. Gives {how, why, over, stop()}: over is a Promise of why no more will come.
	const watch = (paths, periodMs, show) => {
		const items = watchItems(model, paths), mine = ++current;
		const values = new Array(paths.length);
		const give = event => show([...values ], event);
		let how = '', end, heard = now();
		const over = new Promise(resolve => end = resolve);
		closed.then(() => end('The connection ended'));
		replaced('');
		replaced = end;

		const askForEach = async () => {
			how = 'asked for';
			pushed = () => {
			};
			try {
				const through = await client();
				const handles = paths.map(path => through.endpoint(path));
				while (mine === current && socket.readyState === WebSocket.OPEN) {
					const begun = now();
					for (const [i, handle] of handles.entries()) {
						const {operation, valueStatus, value} = await handle.read();
						if (operation.status !== 0)
							return end('The device does not answer');
						values[i] = valueStatus === 'Ok' ? value : undefined;
					}
					if (mine === current)
						give({missed : 0});
					await new Promise(
					    next => setTimeout(next, Math.max(0, periodMs - (now() - begun))));
				}
			} catch (error) {
				end(error.message);
			}
		};

		const period = Math.max(periodMs, offered?.minPeriodMs ?? 0);
		const wanted = {
			mode : SubscriptionMode.Every,
			periodMs : period,
			leaseMs :
			    Math.min(Math.max(10000, offered?.minLeaseMs ?? 0), offered?.maxLeaseMs ?? 10000),
			items
		};
		if (offered === undefined || !subscriber.start(wanted, session, file, offered)) {
			subscriber.stop(); // the list of the watch before
			askForEach();
		} else {
			how = offered.lists ? 'a list' : 'by ids';
			refused = askForEach;
			pushed = frame => {
				const event = subscriber.onPush(frame);
				if (event.status !== PushStatus.Ok)
					return;
				heard = now();
				for (const {index, status, payload} of event.items)
					values[index] =
					    status === 0 ? decodeValue(model, items[index].typeId, payload) : undefined;
				give(event);
				turn(); // a page that is hidden has its timers once a minute, and its pushes as ever
			};
			// A device without power does not end its connection; it is only silent.
			const silent = setInterval(() => {
				if (how !== 'asked for' && now() - heard > Math.max(5000, 10 * period))
					end('The device is silent');
			}, 1000);
			over.then(() => clearInterval(silent));
		}
		turn();
		return {
			get how() {
			    return how;
			},
			get why() {
			    return how === 'asked for' ? subscriber.problem || unread : '';
			},
			over,
			stop() {
			    end('');
			    if (mine !== current)
				    return;
			    ++current;
			    subscriber.stop();
			    pushed = () => {
			    };
			    turn();
			}
		};
	};
	const timer = setInterval(turn, 250);
	closed.then(() => clearInterval(timer));
	return {model, watch, client, closed, close : () => socket.close()};
}
