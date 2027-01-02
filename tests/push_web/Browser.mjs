// examples/web_watch in a headless Chrome, and its device on this computer. MIT.
//
//   node Browser.mjs <web_watch> <chrome> <an empty folder>
//
// Values come as a list, by ids and asked for, whatever the device offers; a page that is loaded
// again takes its list again; two pages at once; a device that starts anew. No window is opened,
// and both programs are ended by their own handles.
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
const open = async (base, url) => {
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
	await call('Page.navigate', {url});
	return {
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
