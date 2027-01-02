// examples/web_watch in a headless Chrome, and its device on this computer. MIT.
//
//   node Browser.mjs <web_watch> <chrome> <an empty folder>
//
// Values come as a list, by ids and asked for, whatever the device offers; a page that is loaded
// again takes its list again; two pages at once; a device that starts anew. Then what goes wrong: one
// watch in the place of another at any moment, a path that is not there, a list that is refused, a device
// that falls silent, a page without its timers, requests that do not wait for an answer. No window is
// opened, and both programs are ended by their own handles.
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {existsSync, readFileSync} from 'node:fs';
import {join} from 'node:path';

const [program, chrome, folder] = process.argv.slice(2);
let checks = 0;
const check = (good, what) => {
	++checks;
	assert.ok(good, what);
};
const rest = milliseconds => new Promise(next => setTimeout(next, milliseconds));
const until = async (holds, what, milliseconds = 15000) => {
	for (const end = Date.now() + milliseconds; Date.now() < end; await rest(50)) {
		const value = await holds();
		if (value)
			return value;
	}
	throw new Error('not in time: ' + what);
};

// ---- The device ----
const startDevice = async (offers, port = 0) => {
	const process = spawn(program, [ '--port', String(port), '--offers', offers ]);
	let said = '';
	process.stdout.on('data', part => said += part);
	process.stderr.on('data', part => said += part);
	const url =
	    await until(() => /http:\/\/127\.0\.0\.1:(\d+)\//.exec(said), 'the device: ' + said);
	const ended = new Promise(resolve => process.once('exit', resolve));
	return {url : url[0], port : Number(url[1]), stop : () => (process.kill(), ended)};
};

// ---- The browser, spoken to as its own tools do ----
const browser = spawn(chrome, [
	'--headless=new', '--remote-debugging-port=0', '--user-data-dir=' + folder, '--no-first-run',
	'--no-default-browser-check', '--disable-gpu',
	...(process.platform === 'linux' ? [ '--no-sandbox' ] : []), 'about:blank'
]);
const errors = [];
const open = async (base, url, before = '') => {
	const {webSocketDebuggerUrl, id} =
	    await (await fetch(`${base}/json/new?about:blank`, {method : 'PUT'})).json();
	const socket = new WebSocket(webSocketDebuggerUrl), waiting = new Map();
	await new Promise(resolve => socket.addEventListener('open', resolve, {once : true}));
	socket.addEventListener('message', ({data}) => {
		const message = JSON.parse(data);
		if (message.id)
			waiting.get(message.id)(message.result);
		else if (message.method === 'Runtime.exceptionThrown')
			errors.push(message.params.exceptionDetails.exception?.description ?? 'an error');
	});
	let last = 0;
	const call = (method, params = {}) => new Promise(resolve => {
		waiting.set(++last, resolve);
		socket.send(JSON.stringify({id : last, method, params}));
	});
	await call('Runtime.enable');
	await call('Page.enable');
	await call('Page.addScriptToEvaluateOnNewDocument', {source : spy + before});
	await call('Page.navigate', {url});
	const evaluate = async expression => {
		const {result, exceptionDetails} =
		    await call('Runtime.evaluate', {expression, awaitPromise : true, returnByValue : true});
		if (exceptionDetails)
			throw new Error(exceptionDetails.exception?.description ?? exceptionDetails.text);
		return result.value;
	};
	return {
		evaluate,
		reload : () => call('Page.reload'),
		seen : async () => {
		    const {result} = await call('Runtime.evaluate', {
			    expression :
			        'JSON.stringify({...globalThis.seen, state: document.getElementById("state")?.textContent})',
			    returnByValue : true
		    });
		    return JSON.parse(result.value ?? '{}');
		},
		close : () => fetch(`${base}/json/close/${id}`)
	};
};
// In each page, before its own scripts: its WebSockets, whose messages can be kept from it and whose
// packets can be changed on their way.
const spy = `
globalThis.sockets = [];
globalThis.WebSocket = class extends WebSocket {
	constructor(...all) { super(...all); sockets.push(this); }
	addEventListener(type, listener, ...rest) {
		super.addEventListener(type, type !== 'message' ? listener :
			event => { if (!globalThis.silent) listener(event); }, ...rest);
	}
	send(packet) { super.send(globalThis.spoil ? spoil(packet) : packet); }
};
`;
const openSockets = 'sockets.filter(one => one.readyState === 1).length';
// So many sets more, and how the page is then.
const more = (page, sets, what) =>
    page.seen().then(before => until(async () => {
	                               const now = await page.seen();
	                               return now.sets >= (before.sets ?? 0) + sets && now;
                               }, what).catch(async error => {
	    throw new Error(
	        `${error.message}: ${JSON.stringify(await page.seen())} ${errors[0] ?? ''}`);
    }));

try {
	const active = join(folder, 'DevToolsActivePort');
	await until(() => existsSync(active) && readFileSync(active, 'utf8').includes('\n'),
	            'the browser');
	const base = 'http://127.0.0.1:' + readFileSync(active, 'utf8').split('\n')[0];

	let device = await startDevice('list');
	const page = await open(base, device.url);
	let seen = await more(page, 10, 'a list');
	check(seen.how === 'a list' && seen.wrong === 0, JSON.stringify(seen));
	check(seen.values[3] === 1500 && Number.isInteger(seen.values[4]) && seen.values[5] === 1023 &&
	          Math.abs(seen.values[0]) <= 325,
	      'members and an element: ' + JSON.stringify(seen.values));
	check(/^6 values, a list, /.test(seen.state), seen.state);

	check(
	    await page.evaluate(
	        "performance.getEntriesByType('resource').every(one => !/Client\\.js/.test(one.name))"),
	    'a page whose values come by themselves needs no client');
	// Without one timer, as a page that is hidden has hardly any: its lease of ten seconds holds.
	const hidden = await open(base, device.url, 'globalThis.setInterval = () => 0;');
	await more(hidden, 5, 'a page without timers');
	const hiddenSince = Date.now();

	// Three hundred elements beside them: the list in two writes, and a page each.
	const many = await open(base, device.url + '?paths=&elements=300&every=20');
	seen = await more(many, 50, 'three hundred elements');
	check(seen.how === 'a list' && seen.wrong === 0 && seen.often > 20, JSON.stringify(seen));
	await more(page, 5, 'the first page goes on beside it');

	await page.reload();
	await until(async () => (await page.seen()).connections === 1, 'the page again');
	seen = await more(page, 10, 'a page that was loaded again');
	check(seen.how === 'a list' && seen.connections === 1 && seen.wrong === 0,
	      JSON.stringify(seen));
	await more(many, 20, 'and the other one never stopped');
	check((await many.seen()).connections === 1, 'on its first connection');

	await rest(Math.max(0, hiddenSince + 12000 - Date.now()));
	seen = await more(hidden, 20, 'the page without timers after its lease');
	check(seen.connections === 1 && seen.missed === 0 && seen.sets > 100, JSON.stringify(seen));

	// The device is gone, and comes back at the same place.
	await device.stop();
	await until(async () => !/a second/.test((await page.seen()).state), 'the page notices');
	device = await startDevice('list', device.port);
	for (const [one, name] of [[ page, 'the page' ], [ many, 'the large one' ]]) {
		await until(async () => (await one.seen()).connections === 2, name + ' connects again');
		seen = await more(one, 10, name + ' after the restart');
		check(seen.how === 'a list' && seen.wrong === 0, name + JSON.stringify(seen));
	}
	await many.close();
	await hidden.close();

	// One watch in the place of another, whatever of the first is on its way. Old: never a value.
	const changes = await page.evaluate(`(async () => {
		const {connect} = await import(location.origin + '/device.js');
		const rest = milliseconds => new Promise(next => setTimeout(next, milliseconds));
		const device = await connect('ws://' + location.host + '/'), times = [], kept = [];
		for (const many of [100, 300])
			for (let wait = 0; wait < 6; ++wait) {
				const paths = Array.from({length : many}, (_, i) => 'scope/Samples[' + i + ']');
				const first = device.watch(paths, 50, () => {});
				if (wait > 0)
					await rest(4 * wait);
				first.stop();
				const begun = performance.now();
				let second;
				const values = await Promise.race([
					new Promise(come => second = device.watch(paths.reverse(), 50, come)), rest(4000)
				]);
				times.push(values?.every((value, i) => value === many - 1 - i)
				               ? performance.now() - begun : -1);
				second.stop();
			}
		const both = device.watch(['grid/Ua'], 20, values => kept.push(values));
		while (kept.length < 2)
			await rest(20);
		const third = device.watch(['grid/Ub'], 20, () => {}), over = await both.over;
		device.close();
		return {times, own : kept[0] !== kept[1], over, last : await third.over};
	})()`);
	check(changes.times.length === 12 && changes.times.every(time => time >= 0 && time < 2000),
	      'a watch after a watch: ' + changes.times.map(Math.round));
	check(changes.own && changes.over === '' && changes.last === 'The connection ended',
	      JSON.stringify(changes));

	// Requests that do not wait for an answer: each has one.
	const answers = await page.evaluate(`(async () => {
		const socket = new WebSocket('ws://' + location.host + '/');
		let answers = 0;
		socket.addEventListener('message', () => ++answers);
		await new Promise(open => socket.addEventListener('open', open));
		for (let i = 0; i < 12; ++i)
			socket.send(new Uint8Array([1, 0, 0, 0, 0, 0, 0, 0, 0]));
		for (let i = 0; i < 40 && answers < 12; ++i)
			await new Promise(next => setTimeout(next, 50));
		socket.close();
		return answers;
	})()`);
	check(answers === 12, answers + ' answers to twelve requests');

	// A path that is not there: it is said, and no connection stays behind.
	const wrong = await open(base, device.url + '?paths=grid/Uz');
	await until(() => wrong.evaluate('sockets.length >= 3'), 'three openings');
	check(await wrong.evaluate(openSockets) <= 1, 'connections left open');
	check(/No endpoint at path "grid\/Uz"/.test((await wrong.seen()).state),
	      'and the page says it');
	await wrong.close();

	// A list that the device refuses, for a Field that it has not: each value is asked for.
	const no = await open(base, device.url, `globalThis.spoil = packet => {
		if (packet[0] === 4 && packet.length > 40 && packet[16] === 0x54 && packet[19] === 0x32)
			packet[39] = 0xff;
		return packet;
	};`);
	seen = await more(no, 5, 'after a refusal');
	check(seen.how === 'asked for' && seen.why === 'the device refused the list' &&
	          seen.values[3] === 1500,
	      JSON.stringify(seen));
	await no.close();

	// A device that falls silent, as one without power does: the page says so, and looks for it.
	await page.evaluate('void (silent = true)');
	await until(async () => /silent/.test((await page.seen()).state), 'the silence');
	await page.evaluate('void (silent = false)');
	await until(async () => (await page.seen()).connections === 3, 'the next connection');
	await more(page, 5, 'after the silence');
	check(await page.evaluate(openSockets) === 1, 'and the silent one is closed');
	await device.stop();

	// What a device built before offers, and nothing at all. The page is the same.
	device = await startDevice('ids', device.port);
	const whole = await open(base, device.url + '?paths=grid/Ua,grid/Ub');
	seen = await more(whole, 10, 'by ids');
	check(seen.how === 'by ids' && seen.values.every(value => Math.abs(value) <= 325),
	      JSON.stringify(seen));
	const parts = await open(base, device.url);
	seen = await more(parts, 5, 'members of a device built before');
	check(seen.how === 'asked for' && /before SDK 1\.8\.0/.test(seen.why) &&
	          seen.values[3] === 1500,
	      JSON.stringify(seen));
	await device.stop();
	device = await startDevice('nothing', device.port);
	const asked = await open(base, device.url);
	seen = await more(asked, 5, 'asked for');
	check(seen.how === 'asked for' && seen.values[3] === 1500 && seen.values[5] === 1023,
	      JSON.stringify(seen));
	await device.stop();
	check(errors.length === 0, errors.join('\n'));
	console.log(`Web watch in a browser: ${checks} checks, 0 failures`);
} finally {
	const ended = new Promise(resolve => browser.once('exit', resolve));
	browser.kill();
	await ended;
}
process.exit(0);
