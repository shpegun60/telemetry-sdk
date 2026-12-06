// The web client reads the identity file as the C++ reader does, on the C++ writer's own bytes. MIT.
import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import {pathToFileURL} from 'node:url';

const runtime = await import(pathToFileURL(process.argv[2]).href);
const {decodeIdentity, identityPath, identityMaxText, identityMaxBytes, TelemetryFormatError} =
    runtime;
const header = await readFile(process.argv[3], 'utf8');
const found =
    /identity-golden-hex-begin[\s\S]*?"([0-9A-F]+)"[\s\S]*?identity-golden-hex-end/.exec(header);
assert(found, 'IdentityGolden.hpp holds no hex between its markers');
const golden = Uint8Array.from(found[1].match(/../g), pair => parseInt(pair, 16));
let checks = 0;
const equal = (actual, expected) => {
	++checks;
	assert.deepEqual(actual, expected);
};
const refused = (bytes, problem, words) => {
	++checks;
	assert.throws(() => decodeIdentity(bytes),
	              error => error instanceof TelemetryFormatError && error.problem === problem &&
	                       (words === undefined || error.message === words));
};

equal([ identityPath, identityMaxText, identityMaxBytes ], [ '/telemetry/identity.bin', 64, 512 ]);
// The C++ writer's bytes, read to the same texts; Cyrillic is UTF-8 like any name.
equal(decodeIdentity(golden),
      {id : '0028003A3132510D33373935', name : 'Стенд 2', model : 'PA-3', firmware : '1.4.2'});
equal(Object.isFrozen(decodeIdentity(golden)), true);
// An ArrayBuffer and a view at an offset read alike.
equal(decodeIdentity(golden.buffer.slice(0)).name, 'Стенд 2');
const padded = new Uint8Array(golden.length + 3);
padded.set(golden, 3);
equal(decodeIdentity(padded.subarray(3)).id, '0028003A3132510D33373935');
// A later version's fifth text is skipped, as the C++ reader skips it.
const longer = new Uint8Array([...golden, 3, 0, 0x6e, 0x65, 0x77 ]);
longer[10] = 5;
longer[8] = longer.length;
equal(decodeIdentity(longer).name, 'Стенд 2');

// The reader's refusals, in the C++ reader's words (identity::describe).
const changed = (at, value) => {
	const copy = golden.slice();
	copy[at] = value;
	return copy;
};
refused(new Uint8Array(0), 'Empty', 'the file is empty');
refused(golden.subarray(0, 5), 'Truncated', 'the file ends early');
refused(changed(0, 0x58), 'Magic', 'not an identity file');
refused(changed(4, 2), 'Version', 'an identity version this program does not read');
refused(changed(6, 1), 'Flags', 'identity flags this program does not read');
refused(changed(8, golden.length + 1), 'Size', 'its size does not match its header');
refused(changed(10, 3), 'Texts', 'fewer texts than an identity has');
refused(changed(14, 0x2d), 'Id');
refused(changed(14 + 24 + 2, 0x09), 'Text',
        'its name, model or firmware is too long or not readable text');
// A text that runs past the file, and one that is not UTF-8.
refused(changed(12, 200), 'Truncated');
refused(changed(14 + 24 + 2, 0xc0), 'Text');
// A size past what a reader accepts.
const big = new Uint8Array(identityMaxBytes + 1);
big.set(golden.subarray(0, 12));
big[8] = big.length & 0xff;
big[9] = big.length >> 8;
refused(big, 'Size');
// Not bytes at all.
++checks;
assert.throws(() => decodeIdentity('TID1'), TelemetryFormatError);
console.log(`Identity web reader: ${checks} checks, 0 failures`);
