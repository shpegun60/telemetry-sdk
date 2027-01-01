/*
 * @file TypeNames.mjs
 * @brief What a declaration says a type's name is, the module gives: by what it writes on the wire.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * node TypeNames.mjs <typescript.js> <device.js> <wire.json>
 *
 * device.d.ts stands beside device.js. The structs of names.py word_device() have the same members
 * in another order each, so TypeScript takes one for the other and only the bytes tell. The
 * compiler itself is asked what each name means and which names there are; the module has to have
 * the same names, no more and no less, and to write what wire.json has for the type meant.
 */
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {pathToFileURL} from 'node:url';

const [typescript, module, wireFile] = process.argv.slice(2).map(name => path.resolve(name));
const ts = (await import(pathToFileURL(typescript))).default;
const device = await import(pathToFileURL(module));
const wire = JSON.parse(fs.readFileSync(wireFile, 'utf8'));
const declaration = module.replace(/\.js$/, '.d.ts');
let checks = 0;

function compiled(files, skipLibCheck)
{
	const program = ts.createProgram(files, {
		strict : true,
		noEmit : true,
		target : ts.ScriptTarget.ES2022,
		module : ts.ModuleKind.ES2022,
		moduleResolution : ts.ModuleResolutionKind.Node10,
		skipLibCheck,
	});
	const said = ts.getPreEmitDiagnostics(program).map(
	    each =>
	        `${each.file?.fileName}: ${ts.flattenDiagnosticMessageText(each.messageText, ' ')}`);
	assert.deepEqual(said, [], `skipLibCheck ${skipLibCheck}`);
	++checks;
	return program;
}

// The declared names, each with the type the compiler gives its value and its type.
const program = compiled([ declaration ], false);
const checker = program.getTypeChecker();
const source = program.getSourceFile(declaration);
const idOf = text => /(?:Type_|\boff)(\d+)/.exec(text)?.[1];
const declared = new Map();

function look(holder, where)
{
	for (const symbol of checker.getExportsOfModule(holder)) {
		const meant =
		    symbol.flags & ts.SymbolFlags.Alias ? checker.getAliasedSymbol(symbol) : symbol;
		const name = [...where, symbol.name ];
		if (meant.flags & ts.SymbolFlags.Namespace) {
			look(meant, name);
			continue;
		}
		const id = idOf(checker.typeToString(checker.getTypeOfSymbolAtLocation(meant, source)));
		assert.ok(id in wire, `${name.join('.')} is declared as no type`);
		// An enum's type is a plain number there, so only a struct says which it is.
		if (typeof wire[id] === 'string')
			assert.equal(idOf(checker.typeToString(checker.getDeclaredTypeOfSymbol(meant))), id);
		declared.set(name.join('.'), id);
		++checks;
	}
}

look(checker.getExportsOfModule(checker.getSymbolAtLocation(source))
         .find(each => each.name === 'types'),
     [ 'types' ]);

// The names the module has, and what each of them writes.
const value = {
	a : 1,
	b : 2,
	c : 3
};
const given = new Set();

function read(holder, where)
{
	for (const [name, each] of Object.entries(holder)) {
		const at = `${where}.${name}`;
		const leaf =
		    'wireBytes' in each || Object.values(each).every(code => typeof code === 'number');
		if (!leaf) {
			read(each, at);
			continue;
		}
		given.add(at);
		assert.ok(declared.has(at), `${at} is there and not declared`);
		const meant = wire[declared.get(at)];
		assert.deepEqual(typeof meant === 'string' ? Buffer.from(each.encode(value)).toString('hex')
		                                           : {...each},
		                 meant, `${at} is declared as Type_${declared.get(at)} and is another`);
		++checks;
	}
}

read(device.types, 'types');
assert.deepEqual([...declared.keys() ].sort(), [...given ].sort());

// A program that uses each of them, as `tsc --init` sets it up and with the declarations checked.
const program_ = path.join(path.dirname(module), 'TypeNamesUse.ts');
const lines = [ "import * as api from './device.js';", 'const value = {a: 1, b: 2, c: 3};' ];
for (const [name, id] of declared)
	lines.push(typeof wire[id] === 'string'
	               ? `{ const one: api.${name} = value; api.${name}.encode(one); }`
			       : `{ const one: api.${name} = api.${name}.off${id}; void one; }`);
fs.writeFileSync(program_, lines.join('\n') + '\n');
for (const skipLibCheck of [false, true])
	compiled([ program_ ], skipLibCheck);

console.log(`names of types checks=${checks} failures=0`);
