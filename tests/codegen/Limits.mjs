/* The generated device.limits module against the SDK's own descriptor reader.
 * Usage: node Limits.mjs DEVICE_LIMITS_JS DEVICE_JS DESCRIPTOR_BIN MANIFEST_JSON
 * Every value the reader finds declared must be in the module with the same
 * bits, under the names device.js uses, and the module must hold nothing else.
 * Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 */
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const [limitsPath, devicePath, descriptorPath, manifestPath] = process.argv.slice(2);
const load = file => import(pathToFileURL(path.resolve(file)));
const limits = await load(limitsPath);
const device = await load(devicePath);
const {parseDescriptor, TypeKind} =
    await load(path.join(path.dirname(fileURLToPath(import.meta.url)), '../../web/telemetry.js'));
const model = parseDescriptor(new Uint8Array(fs.readFileSync(descriptorPath)));
const symbols =
    JSON.parse(fs.readFileSync(manifestPath, 'utf8')).generated_symbol_mapping.endpoints;
const parts = [ 'range', 'unit', 'step', 'decimals', 'defaultValue' ];
let checks = 0, declared = 0;

// deepStrictEqual compares by Object.is: NaN equals itself and -0 is not 0.
const equal = (actual, expected, message) => {
	assert.deepStrictEqual(actual, expected, message);
	++checks;
};
// The reader freezes plain objects too; copies drop prototypes that could differ.
const plain = value =>
    Array.isArray(value) ? value.map(plain)
    : value !== null && typeof value === 'object'
        ? Object.fromEntries(Object.keys(value).map(key => [key, plain(value[key])]))
        : value;

function frozen(value, where)
{
	if (value === null || typeof value !== 'object')
		return;
	assert.ok(Object.isFrozen(value), where + ' is frozen');
	for (const key of Object.keys(value))
		frozen(value[key], where + '.' + key);
}

function inner(typeId)
{
	while (model.types[typeId].kind === TypeKind.Array)
		typeId = model.types[typeId].elementTypeId;
	return model.types[typeId];
}

function holds(typeId)
{
	const type = inner(typeId);
	return type.kind === TypeKind.Struct &&
	       type.members.some(member => parts.some(part => part in member) || holds(member.typeId));
}

// One value: what its owner - a Field or a member - declares, then the struct inside it.
function value(node, owner, typeId, where)
{
	const own = parts.filter(part => owner[part] !== undefined);
	if (own.length === 0 && !holds(typeId)) {
		equal(node, undefined, where + ' declares nothing');
		return;
	}
	assert.ok(node, where + ' is missing');
	equal(Object.keys(node).sort(), [...own, ...(holds(typeId) ? [ 'members' ] : []) ].sort(),
	      where);
	for (const part of own) {
		equal(plain(node[part]), plain(owner[part]), where + ' ' + part);
		++declared;
	}
	if (holds(typeId))
		struct(node.members, inner(typeId), where + '.members');
}

function struct(node, type, where)
{
	for (const member of type.members)
		value(Object.hasOwn(node, member.name) ? node[member.name] : undefined, member,
		      member.typeId, where + '.' + member.name);
	for (const name of Object.keys(node))
		assert.ok(type.members.some(member => member.name === name),
		          where + '.' + name + ' is no member');
}

const found = new Set();
for (const row of symbols) {
	const names = [...row.group.split('::'), row.tree_symbol ?? row.symbol ];
	const node = names.reduce((at, name) => at === undefined ? undefined : at[name], limits);
	const endpoint = names.reduce((at, name) => at[name], device);
	const where = names.join('.');
	equal(endpoint.id, row.id, where + ' is the endpoint of device.js');
	const from = [ model.fields, model.commands, model.services ][row.category - 1].find(
	    item => item.id === row.id);
	if (node !== undefined)
		found.add(node);
	if (row.category === 1 && model.types[from.typeId].kind === TypeKind.Struct) {
		if (holds(from.typeId))
			struct(node, model.types[from.typeId], where);
		else
			equal(node, undefined, where + ' declares nothing');
	} else if (row.category === 1) {
		value(node, from, from.typeId, where);
	} else {
		const sides =
		    [ [ 'request', from.requestTypeId ], [ 'response', from.responseTypeId ] ].filter(
		        ([, typeId ]) => typeId && holds(typeId));
		const asks = from.ask !== undefined;
		equal(Object.keys(node ?? {}), [...(asks ? [ 'ask' ] : []), ...sides.map(([ side ]) => side) ],
		      where);
		if (asks) {
			equal(node.ask, from.ask, where + ' ask');
			++declared;
		}
		for (const [side, typeId] of sides)
			struct(node[side], model.types[typeId], where + '.' + side);
	}
}

// The groups hold the endpoints just seen, other groups, and nothing else; none is empty.
function group(node, where)
{
	frozen(node, where);
	const names = Object.keys(node);
	assert.ok(names.length > 0, where + ' is an empty group');
	for (const name of names)
		if (!found.has(node[name]))
			group(node[name], where + '.' + name);
}

for (const name of Object.keys(limits))
	group(limits[name], name);
assert.ok(declared > 0, 'the descriptor declares something');
console.log(`generated web limits: ${declared} declared: ${checks} checks passed`);
