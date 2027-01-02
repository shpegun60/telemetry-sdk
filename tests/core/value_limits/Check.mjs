// The web client reads the C++ producer's limits, decimals and questions as the C++ decoder does. MIT.
import assert from 'node:assert/strict';
import {readFileSync, readdirSync} from 'node:fs';
import {join} from 'node:path';
import {pathToFileURL} from 'node:url';

const t = await import(pathToFileURL(process.argv[2]).href);
const folder = process.argv[3];
const model = t.parseDescriptor(new Uint8Array(readFileSync(join(folder, 'limits.bin'))));
let checks = 0;
const bytes = text => Uint8Array.from(text.match(/../g) ?? [], pair => parseInt(pair, 16));
const scalar = (code, text) => {
	const view = new DataView(bytes(text).buffer);
	const read = {
		2 : () => view.getUint8(0),
		3 : () => view.getInt8(0),
		4 : () => view.getUint16(0, true),
		5 : () => view.getInt16(0, true),
		6 : () => view.getUint32(0, true),
		7 : () => view.getInt32(0, true),
		8 : () => view.getBigUint64(0, true),
		9 : () => view.getBigInt64(0, true),
		10 : () => view.getFloat32(0, true),
		11 : () => view.getFloat64(0, true)
	};
	return read[code]();
};

// The type of the value at a path, walked as valueLimits walks it.
function typeAt(path)
{
	const found = t.findEndpoint(model, path);
	return walk(found.category === 0 ? found.endpoint.typeId : found.endpoint.requestTypeId,
	            found.member);
}

function walk(typeId, member)
{
	for (const step of member.match(/\.[^.[\]]+|\[\d+\]/g) ?? []) {
		const type = model.types[typeId];
		typeId = step.startsWith('[') ? type.elementTypeId
		                              : type.members.find(m => m.name === step.slice(1)).typeId;
	}
	return typeId;
}

// A Service's reply has no path: its members are read by the reply's type.
const reply = t.findEndpoint(model, 'bench/Measure').endpoint.responseTypeId;
const readings = [];
const read = (name, limitsOf, typeOf) => {
	for (const line of readFileSync(join(folder, name), 'utf8').split('\n').filter(Boolean))
		readings.push({line, limitsOf, typeOf});
};
read('limits.txt', path => t.valueLimits(model, path), typeAt);
read('reply.txt', member => t.typeLimits(model, reply, member),
     member => walk(reply, '.' + member));
for (const {line, limitsOf, typeOf} of readings) {
	const [path, ...parts] = line.split(' ');
	const expected = Object.fromEntries(
	    parts.map(part => [part.slice(0, part.indexOf('=')), part.slice(part.indexOf('=') + 1)]));
	const limits = limitsOf(path);
	assert(limits !== undefined, path);
	if (expected.range === '-') {
		assert.equal(limits.range, undefined, path + ' range');
	} else {
		const [code, low, high] = expected.range.split(':');
		assert.deepEqual(limits.range,
		                 {low : scalar(Number(code), low), high : scalar(Number(code), high)},
		                 path + ' range');
	}
	assert.equal(limits.unit, expected.unit === '-' ? undefined : expected.unit, path + ' unit');
	if (expected.default === '-')
		assert(!('defaultValue' in limits), path + ' default');
	else
		assert.deepEqual(limits.defaultValue,
		                 t.decodeValue(model, typeOf(path), bytes(expected.default)),
		                 path + ' default');
	if (expected.step === '-') {
		assert.equal(limits.step, undefined, path + ' step');
	} else {
		const [code, value] = expected.step.split(':');
		assert.equal(limits.step, scalar(Number(code), value), path + ' step');
	}
	assert.equal(limits.decimals, expected.decimals === '-' ? undefined : Number(expected.decimals),
	             path + ' decimals');
	++checks;
}
// What is asked before a Command: nothing, or a sentence that may be empty.
for (const line of readFileSync(join(folder, 'asks.txt'), 'utf8').split('\n').filter(Boolean)) {
	const [path, asks, text] = line.split('\t');
	// The plain test says whether, also for a question without a sentence.
	const {ask} = t.findEndpoint(model, path).endpoint;
	assert.equal(Boolean(ask), asks === '1', path);
	assert.deepEqual(ask, asks === '1' ? {text} : undefined, path);
	++checks;
}
assert.equal(t.valueLimits(model, 'bench/Nothing'), undefined);
assert.equal(t.valueLimits(model, 'bench/Config.nope'), undefined);
assert.equal(t.typeLimits(model, reply, 'nope'), undefined);
assert.equal(t.typeLimits(model, reply, 'phase[2]'), undefined);
assert.equal(t.typeLimits(model, reply, 'voltage.x'), undefined);
assert.deepEqual(t.typeLimits(model, reply), {});
assert.throws(() => t.typeLimits(model, 60000, 'voltage'), t.TelemetryFormatError);
checks += 7;

// Damaged descriptors: each refused; the accepted variants keep the same limits.
for (const name of readdirSync(join(folder, 'cases')).sort()) {
	const data = new Uint8Array(readFileSync(join(folder, 'cases', name)));
	if (name.startsWith('accept-')) {
		const variant = t.parseDescriptor(data);
		assert.deepEqual(t.valueLimits(variant, 'bench/Gain'), t.valueLimits(model, 'bench/Gain'),
		                 name);
	} else {
		assert.throws(() => t.parseDescriptor(data), t.TelemetryFormatError, name);
	}
	++checks;
}
console.log(`Value limits web reader: ${checks} checks, 0 failures`);
