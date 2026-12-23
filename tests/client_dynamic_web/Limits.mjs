// What a DeviceServer announces is what its buffers take, read by the JS/TS client. The
// peer serves buffers of 128/256 and 512/2048 bytes: a request and a reply of exactly
// that are carried out, one byte more is refused by the client and never sent, a watch
// and a Batch longer than the buffers go whole in several requests, each item once, and
// the connection stays open. Every failure is printed. MIT.
import {spawn} from 'node:child_process';
import {createInterface} from 'node:readline';
import {pathToFileURL} from 'node:url';

const [dynamicPath, runtimePath, executable] = process.argv.slice(2);
const {DynamicClient} = await import(pathToFileURL(dynamicPath).href);
const {parseDescriptor} = await import(new URL('./telemetry.js', pathToFileURL(dynamicPath)));
const {EncodedBackend, Status, inspectReadManyCapability} =
    await import(pathToFileURL(runtimePath).href);
const headerBytes = 32, session = 7;
let checks = 0, failures = 0, buffers = '';
const check = (ok, what) => {
	++checks;
	if (!ok) {
		++failures;
		console.log(`Limits ${buffers}: FAILED: ${what}`);
	}
};
const range = (count, make) => Array.from({length : count}, (_, i) => make(i));

const words = count => range(count, i => i), flags = count => range(count, i => 0x10000 + i);
const half = 0x20000, whole = 0x30000, ten = 0x30001, eleven = 0x30002, block = 0x30003,
      large = 0x40002, six = 0x40003, seven = 0x40004;
const fieldIds = [...words(32), ...flags(24), half, half + 1, half + 2, whole, ten, eleven, block ];
const commandIds = [ large, six, seven ];
const larges = (count, first = 0) =>
    range(count, i => ({id : large, value : {number : BigInt(first + i)}}));
const lastSix = {
	id : six,
	value : {number : 0, half : 0}
};
const lastSeven = {
	id : seven,
	value : {number : 0, half : 0, byte : 0}
};

// The peer process: one line out for one line in.
class Peer {
	constructor(name)
	{
		this.child = spawn(executable, [ name ], {stdio : [ 'pipe', 'pipe', 'inherit' ]});
		this.waiting = undefined;
		createInterface({input : this.child.stdout}).on('line', line => {
			const {resolve} = this.waiting;
			this.waiting = undefined;
			resolve(line);
		});
		this.exited = new Promise((resolve, reject) => {
			this.child.once('error', reject);
			this.child.once('exit', code => {
				this.waiting?.reject(Error(`Peer ended: ${code}`));
				resolve(code);
			});
		});
	}

	line(text)
	{
		return new Promise((resolve, reject) => {
			this.waiting = {resolve, reject};
			this.child.stdin.write(text + '\n');
		});
	}

	async exchange(bytes)
	{
		const reply = await this.line(Buffer.from(bytes).toString('hex'));
		if (reply === 'closed')
			throw Error('The device closed the connection');
		return Uint8Array.from(Buffer.from(reply, 'hex'));
	}

	async state()
	{
		return JSON.parse(await this.line('state'));
	}

	async file(index)
	{
		const parts = [];
		for (let offset = 0n, eof = false; !eof;) {
			const request = new DataView(new ArrayBuffer(13));
			request.setUint8(0, 3);
			request.setUint32(1, index, true);
			request.setBigUint64(5, offset, true);
			const reply = await this.exchange(new Uint8Array(request.buffer));
			if (reply[0] !== 0)
				throw Error(`READ of file ${index}: status ${reply[0]}`);
			offset = new DataView(reply.buffer).getBigUint64(1, true);
			eof = reply[9] === 1;
			parts.push(reply.subarray(12));
		}
		return Uint8Array.from(Buffer.concat(parts));
	}
}

// One connection: the descriptor, session.bin, then both capabilities.
async function open(peer)
{
	await peer.line('accept');
	const descriptor = await peer.file(0);
	const write = new DataView(new ArrayBuffer(20));
	write.setUint8(0, 4);
	write.setUint32(1, 1, true);
	write.setUint8(13, 1);
	write.setUint16(14, 4, true);
	write.setUint32(16, session, true);
	const written = await peer.exchange(new Uint8Array(write.buffer));
	if (written[0] !== 0)
		throw Error(`WRITE of session.bin: status ${written[0]}`);
	const trm = await peer.file(2), tbm = await peer.file(3);
	const backend =
	    EncodedBackend.fromExchange(bytes => peer.exchange(bytes), {readMany : true, batch : true});
	const client = new DynamicClient({backend, timeoutMs : 5000});
	const admitted = client.admit(parseDescriptor(descriptor), descriptor.subarray(0, 64), session);
	if (admitted !== Status.Ok)
		throw Error(`Admission: status ${admitted}`);
	const start = await peer.state();
	const endpoints = new Map();
	for (const [operation, ids] of [[ 'FieldRead', fieldIds ], [ 'Command', commandIds ]])
		for (const id of ids) {
			const bound = client.bind(operation, id);
			if (bound.status !== Status.Ok)
				throw Error(`${operation} ${id}: status ${bound.status}`);
			endpoints.set(id, bound.endpoint);
		}
	const readMany = async ids => {
		const bound = client.bindReadMany(trm, ids.map(id => endpoints.get(id)));
		if (bound.status !== Status.Ok)
			return {status : bound.status};
		const {operation, items} = await client.readMany(bound.binding);
		return {status : operation.status, ok : operation.succeeded, count : items?.length};
	};
	const batch = async requests => {
		const {operation, items} = await client.batch(
		    tbm, requests.map(({id, value}) => ({endpoint : endpoints.get(id), value})));
		return {
			status : operation.status,
			ok : operation.succeeded && items.every(item => item.succeeded),
			count : items?.length
		};
	};
	return {
		many : inspectReadManyCapability(trm),
		mixed : {
			itemLimit : tbm[5],
			requestLimit : new DataView(tbm.buffer).getUint16(8, true),
			replyLimit : new DataView(tbm.buffer).getUint16(10, true)
		},
		start,
		readMany,
		batch,
		// Carried out whole, on the connection it began on.
		async passes(answer, count, what) {
		    const now = await peer.state();
		    check(answer.status === Status.Ok && answer.ok && answer.count === count &&
		              !now.closed && now.accepted === start.accepted,
		          what);
		    return now;
		},
		// Refused by the client: nothing reached the device, and the connection stays.
		async refused(submit, what) {
		    const before = await peer.state(), answer = await submit(), now = await peer.state();
		    check(answer.status === Status.BufferTooSmall && now.requests === before.requests &&
		              now.steps.length === before.steps.length && !now.closed,
		          what);
		},
		close() {
		    client.close();
		}
	};
}

// bulk: the 16-byte Commands and the 112-byte reads that make up a Batch of exactly the
// buffers; fields: the most Fields a ReadMany request of these buffers names.
async function limits(rx, tx, bulk, fields)
{
	buffers = `${rx}/${tx}`;
	const peer = new Peer(buffers);
	const connection = async work => {
		const opened = await open(peer);
		try {
			await work(opened);
		} finally {
			opened.close();
		}
	};
	await connection(async device => {
		check(device.many.itemLimit === 32 &&
		          device.many.requestLimit === Math.min(rx - headerBytes, 130) &&
		          device.many.replyLimit === Math.min(tx - headerBytes, 514),
		      'read-many.bin announces the buffers less the header');
		check(device.mixed.itemLimit === 32 && device.mixed.requestLimit === rx - headerBytes &&
		          device.mixed.replyLimit === tx - headerBytes,
		      'batch.bin announces the buffers less the header');
		const now = await device.passes(await device.batch([...larges(bulk.commands), lastSix ]),
		                                bulk.commands + 1,
		                                'a Batch request of exactly rxBytes is carried out');
		check(now.largestRequest === rx && now.steps.length === bulk.commands + 1,
		      'it filled the receive buffer, and each Command ran once');
		await device.refused(() => device.batch([...larges(bulk.commands), lastSeven ]),
		                     'a Batch request of one byte more is not sent');
	});
	await connection(async device => {
		const most = [...range(bulk.blocks, () => ({id : block})), ...range(10, () => ({id : 0})) ];
		const now =
		    await device.passes(await device.batch([...most, {id : ten} ]), bulk.blocks + 11,
		                        'a Batch reply of exactly txBytes is given');
		check(now.largestReply === tx, 'it filled the reply buffer');
		await device.refused(() => device.batch([...most, {id : eleven} ]),
		                     'a Batch whose reply takes one byte more is not sent');
	});
	if (fields) {
		await connection(async device => {
			await device.passes(await device.readMany(flags(fields)), fields,
			                    'a ReadMany the receive buffer holds is read');
			await device.refused(() => device.readMany([...flags(fields), half ]),
			                     'a ReadMany of one Field more is not sent');
		});
		await connection(async device => {
			const now = await device.passes(
			    await device.readMany([...words(12), half, half + 1, half + 2 ]), 15,
			    'a ReadMany reply of exactly txBytes is given');
			check(now.largestReply === tx, 'it filled the reply buffer');
			await device.refused(() => device.readMany([...words(12), whole, half, 0x10000 ]),
			                     'a ReadMany whose reply takes one byte more is not sent');
		});
	}
	// Every Field in turn, as many in one request as the device says it takes.
	await connection(async device => {
		const rows = [
			...words(32).map(id => ({id, bytes : 8})), ...flags(24).map(id => ({id, bytes : 1})),
			...range(3, i => ({id : half + i, bytes : 2})), {id : whole, bytes : 4}
		];
		let at = 0, ok = true, portions = 0;
		while (at < rows.length && ok) {
			let count = 0, reply = 2;
			while (at + count < rows.length && count < device.many.itemLimit &&
			       2 + 4 * (count + 1) <= device.many.requestLimit &&
			       reply + 8 + rows[at + count].bytes <= device.many.replyLimit)
				reply += 8 + rows[at + count++].bytes;
			const answer = await device.readMany(rows.slice(at, at + count).map(row => row.id));
			ok = count > 0 && answer.ok === true && answer.count === count;
			at += count;
			++portions;
		}
		const now = await peer.state();
		check(ok && [...now.words, ...now.flags, ...now.halves, now.whole ].every(n => n === 1),
		      'a watch of 60 Fields is read whole, each Field once');
		check(!now.closed && now.accepted === device.start.accepted && portions > 1 &&
		          now.requests === device.start.requests + portions,
		      'in several requests, on one connection');
	});
	// 100 numbered Commands in as many Batches as the announced bytes ask for.
	await connection(async device => {
		const list = larges(100, 1);
		let at = 0, ok = true, portions = 0;
		while (at < list.length && ok) {
			const count = Math.min(list.length - at, device.mixed.itemLimit,
			                       Math.floor((device.mixed.requestLimit - 2) / 16),
			                       Math.floor((device.mixed.replyLimit - 2) / 12));
			const answer = await device.batch(list.slice(at, at + count));
			ok = count > 0 && answer.ok === true && answer.count === count;
			at += count;
			++portions;
		}
		const now = await peer.state();
		check(ok && now.steps.length === 100 && now.steps.every((number, i) => number === i + 1),
		      'a Batch of 100 Commands runs whole, each Command once and in order');
		check(!now.closed && now.accepted === device.start.accepted && portions > 1 &&
		          now.requests === device.start.requests + portions,
		      'in several requests, on one connection');
	});
	peer.child.stdin.end();
	check(await peer.exited === 0, 'the peer ends');
}

await limits(128, 256, {commands : 5, blocks : 0}, 23);
await limits(512, 2048, {commands : 29, blocks : 16}, 0);
console.log(`Limits checks=${checks} failures=${failures}`);
process.exitCode = failures ? 1 : 0;
