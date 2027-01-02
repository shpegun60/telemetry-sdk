// The page: what to watch stands in its address, ?paths=grid/Ua,scope/Samples[7]&every=100, and
// ?elements=300 takes so many of the array. Authors: Ruslan Kovtun (shpegun60), codexAi. MIT.
import {connect} from './device.js';

const wanted = new URLSearchParams(location.search);
const paths = (wanted.get('paths') ??
               'grid/Ua,grid/Ub,grid/Uc,drive/Motor.Speed,drive/Motor.Turns,scope/Samples[1023]')
                  .split(',')
                  .filter(path => path !== '');
for (let i = 0; i < Number(wanted.get('elements') ?? 0); ++i)
	paths.push(`scope/Samples[${i}]`);
const every = Number(wanted.get('every') ?? 100);

const state = document.getElementById('state'), table = document.getElementById('values');
const cells = paths.slice(0, 20).map(path => {
	const row = table.insertRow();
	row.insertCell().textContent = path;
	return row.insertCell();
});
// Also for who looks from outside: tests/push_web/Browser.mjs.
const seen = globalThis.seen = {
	connections : 0,
	sets : 0,
	missed : 0,
	wrong : 0,
	how : '',
	why : '',
	values : []
};
const often = [];

for (;;) {
	try {
		const device = await connect(`ws://${location.host}/`);
		++seen.connections;
		const watch = device.watch(paths, every, (values, {missed}) => {
			++seen.sets;
			seen.missed += missed;
			seen.values = values.slice(0, 20);
			// An element of this array is its own place.
			seen.wrong += values
			                  .filter((value, i) => {
				                  const place = /^scope\/Samples\[(\d+)\]$/.exec(paths[i]);
				                  return place && value !== Number(place[1]);
			                  })
			                  .length;
			cells.forEach((cell, i) => cell.textContent = values[i] === undefined ? '-'
			                                              : typeof values[i] === 'number'
			                                                  ? String(Number(values[i].toFixed(2)))
			                                                  : String(values[i]));
			often.push(performance.now());
			while (often[0] < performance.now() - 2000)
				often.shift();
			seen.often = often.length / 2;
			state.textContent =
			    `${paths.length} values, ${watch.how}, ${seen.often} times a second`;
		});
		Object.assign(seen, {how : watch.how, why : watch.why});
		await device.closed;
		state.textContent = 'The device is gone, and is looked for';
	} catch (error) {
		seen.why = error.message;
		state.textContent = error.message;
	}
	await new Promise(next => setTimeout(next, 500));
}
