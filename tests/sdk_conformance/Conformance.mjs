// One native Model, four SDK surfaces, actual Encoded packets. MIT.
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {readFile, writeFile} from 'node:fs/promises';
import {createInterface} from 'node:readline';
import {pathToFileURL} from 'node:url';

const [dynamicPath, runtimePath, sdkPath, descriptorPath, trmPath, tbmPath, executable, nativePath,
       metadataPath, metadataModulePath, outputPath] = process.argv.slice(2);
const {DynamicClient} = await import(pathToFileURL(dynamicPath).href);
const {parseDescriptor, endpointPath} =
    await import(new URL('./telemetry.js', pathToFileURL(dynamicPath)));
const {DeviceClient, EncodedBackend, Status, Operations, Batch} =
    await import(pathToFileURL(runtimePath).href);
const {control, matchesHeader} = await import(pathToFileURL(sdkPath).href);
const descriptor = await readFile(descriptorPath), header = descriptor.subarray(0, 64);
const trm = await readFile(trmPath), tbm = await readFile(tbmPath);
const schema = parseDescriptor(descriptor);
let checks = 0, packets = 0;
const equal = (a, b) => {
	++checks;
	assert.deepEqual(a, b);
};
const truth = (value, message) => {
	++checks;
	assert(value, message);
};
const hex = bytes => Buffer.from(bytes).toString('hex');
const dto = number => ({
	number,
	enabled : true,
	gains : [ 0, 65535, 17 ],
	mode : -123,
	large : 0xffffffffffffffffn,
	negative : -0x8000000000000000n,
	f32 : 4.25,
	f64 : -0
});
const exact = (value, number) => {
	equal(Object.keys(value), Object.keys(dto(number)));
	equal({...value}, dto(number));
	truth(Object.is(value.f64, -0));
};
const child = spawn(executable, [], {stdio : [ 'pipe', 'pipe', 'pipe' ]});
let pending, stderr = '';
child.stderr.on('data', data => stderr += data);
createInterface({input : child.stdout}).on('line', line => {
	assert(pending, 'Unexpected native peer response');
	const resolve = pending;
	pending = undefined;
	resolve(line);
});
const exited = new Promise((resolve, reject) => {
	child.once('error', reject);
	child.once('exit', code => pending ? reject(Error(`Peer ${code}: ${stderr}`)) : resolve(code));
});
const native = command => new Promise(resolve => {
	assert(!pending, 'Parallel exchanges bypassed the one FIFO');
	pending = resolve;
	child.stdin.write(command + '\n');
});
const facts = (result, present, valueStatus = null) => ({
	operation : Operations[result.operation],
	status : result.status,
	dispatch : result.dispatch,
	endpointStatus : result.endpointStatus,
	succeeded : result.succeeded,
	accepted : result.accepted,
	executed : result.executed,
	hasValue : present,
	valueStatus
});
const record = (result, dynamic, request, reply) => {
	const operation = dynamic ? result.operation : result;
	const rawItems =
	    result.items ?? (!dynamic && operation.operation === 'ReadMany' ? result.value : undefined);
	const items = rawItems?.map(item => {
		const present = item.value !== undefined;
		if (operation.operation === 'ReadMany')
			return {
				id : item.id,
				status : item.status,
				hasValue : present,
				valueStatus : item.valueStatus ?? null
			};
		return {id : item.id, ...facts(item, present, item.valueStatus ?? null)};
	}) ?? [];
	return {
		...facts(operation, items.length ? items.some(i => i.hasValue) : result.value !== undefined,
		         result.valueStatus ?? null),
		request,
		reply,
		payload : hex(operation.payload),
		items
	};
};

// Four refused admissions on fresh clients: a header the descriptor does not match,
// session 0, a second admission without confirmQuiescence(), a closed client.
function refusals(dynamic)
{
	const make = () => {
		const backend = EncodedBackend.fromExchange(async () => new Uint8Array(0));
		return dynamic ? new DynamicClient({backend, timeoutMs : 5000})
		               : new DeviceClient({backend, matchesHeader, timeoutMs : 5000});
	};
	const admit = (client, h, session) =>
	    dynamic ? client.admit(schema, h, session) : client.admit(h, session);
	const a = make(), b = make();
	const wrong = new Uint8Array(64);
	const out = [ admit(a, wrong, 17), admit(a, header, 0) ];
	equal(admit(a, header, 17), Status.Ok);
	out.push(admit(a, header, 17));
	b.close();
	out.push(admit(b, header, 17));
	return out;
}

async function sequence(dynamic)
{
	await native('reset');
	let retire = false, corrupt = false, client;
	const sent = [], replies = [];
	const backend = EncodedBackend.fromExchange(async bytes => {
		++packets;
		sent.push(hex(bytes));
		const reply = Uint8Array.from(Buffer.from(await native(hex(bytes)), 'hex'));
		// Config's Bool member (frame byte 36) set to 2 on the way: the envelope
		// still checks, the value cannot be read.
		if (corrupt) {
			reply[36] = 2;
			corrupt = false;
		}
		replies.push(hex(reply));
		if (retire)
			client.invalidate();
		return reply;
	}, {readMany : true, batch : true});
	client = dynamic ? new DynamicClient({backend, timeoutMs : 5000})
	                 : new DeviceClient({backend, matchesHeader, timeoutMs : 5000});
	if (dynamic)
		equal(client.admit(schema, header, 17), Status.Ok);
	else
		equal(client.admit(header, 17), Status.Ok);
	const bind = (operation, id) => {
		const result = client.bind(operation, id);
		equal(result.status, Status.Ok);
		return result.endpoint;
	};
	const F = control, C = control, S = control;
	const read = dynamic ? bind('FieldRead', 65536) : F.Config;
	const write = dynamic ? bind('FieldWrite', 65536) : F.Config;
	const command = dynamic ? bind('Command', 65536) : C.Configure;
	const service = dynamic ? bind('Service', 65536) : S.Echo;
	const accepted = dynamic ? bind('Command', 65538) : C.Accepted;
	const busy = dynamic ? bind('Service', 65539) : S.Busy;
	const counter = dynamic ? bind('FieldRead', 65537) : F.Counter;
	const flag = dynamic ? bind('FieldRead', 65540) : F.Bool;
	const watch = client.bindReadMany(trm, [ counter, flag ]);
	equal(watch.status, Status.Ok);
	// Public happy API: no wire bytes or per-device transport wrapper.
	const batch = () =>
	    dynamic ? client.batch(tbm,
	                           [
		                           {endpoint : write, value : dto(888)}, {endpoint : read},
		                           {endpoint : accepted, value : dto(37)},
		                           {endpoint : busy, value : dto(99)},
		                           {endpoint : service, value : dto(55)}
	                           ])
	            : client.batch(tbm, Batch.items(Batch.write(write, dto(888)), Batch.read(read),
	                                            Batch.command(accepted, dto(37)),
	                                            Batch.service(busy, dto(99)),
	                                            Batch.service(service, dto(55))));
	const results = [
		await client.write(write, dto(1111)), await client.read(read),
		await client.command(command, dto(37)), await client.service(service, dto(99)),
		await client.readMany(watch.binding), await batch()
	];
	exact(results[1].value, 1000);
	exact(results[3].value, 99);
	const watchItems = dynamic ? results[4].items : results[4].value;
	truth(watchItems);
	equal(watchItems.map(i => i.value), [ 112, true ]);
	exact(results[5].items[1].value, 888);
	exact(results[5].items[4].value, 55);
	const acceptedResult = results[5].items[2];
	const busyResult = results[5].items[3];
	truth(acceptedResult.accepted && !acceptedResult.executed);
	truth(!busyResult.accepted && !busyResult.succeeded);
	equal(busyResult.endpointStatus, 3);
	// A2: the device answered, so the read is Ok; its value could not be read.
	corrupt = true;
	results.push(await client.read(read));
	const unreadable = dynamic ? results[6].operation : results[6];
	equal([ unreadable.status, unreadable.succeeded, results[6].valueStatus, results[6].value ],
	      [ Status.Ok, true, 'InvalidPayload', undefined ]);
	retire = true;
	results.push(await batch());
	equal(results[7].valueStatus, 'Stale');
	truth(results[7].items.every(i => i.value === undefined));
	const staleAccepted = results[7].items[2];
	truth(staleAccepted.accepted && !staleAccepted.executed);
	client.close();
	truth(client.drained);
	// A second connection: a write whose reply is lost after the device ran it.
	const lostBackend = EncodedBackend.fromExchange(async bytes => {
		++packets;
		sent.push(hex(bytes));
		await native(hex(bytes));
		replies.push('');
		throw new Error('The reply was lost');
	}, {readMany : true, batch : true});
	const second = dynamic
	                   ? new DynamicClient({backend : lostBackend, timeoutMs : 5000})
	                   : new DeviceClient({backend : lostBackend, matchesHeader, timeoutMs : 5000});
	if (dynamic)
		equal(second.admit(schema, header, 17), Status.Ok);
	else
		equal(second.admit(header, 17), Status.Ok);
	if (dynamic) {
		const bound = second.bind('FieldWrite', 65536);
		equal(bound.status, Status.Ok);
		results.push(await second.write(bound.endpoint, dto(777)));
	} else {
		results.push(await second.write(control.Config, dto(777)));
	}
	equal((dynamic ? results[8].operation : results[8]).status, Status.OutcomeUnknown);
	truth(second.recoveryRequired);
	second.close();
	const state = JSON.parse(await native('state'));
	equal(state.decoy, [ 0, 0, 0, 0 ]);
	delete state.decoy;
	equal(sent.length, 9);
	equal(replies.length, 9);
	return {
		name : dynamic ? 'js-dynamic' : 'js-static',
		records : results.map((r, i) => record(r, dynamic, sent[i], replies[i])),
		state,
		refusals : refusals(dynamic),
		negatives : await negatives(dynamic)
	};
}

// The negative cases N1-N13: each on a fresh connection after the scenario, the same
// observations NativeConformance.cpp writes for the C++ surfaces.
const ids = {
	Config : 65536,
	Counter : 65537,
	ReadOnly : 65538,
	Bool : 65540,
	Unavailable : 65541
};
const lostReply = () => new Error('The reply was lost');

async function negatives(dynamic)
{
	const out = {};
	const reply = async bytes => Uint8Array.from(Buffer.from(await native(hex(bytes)), 'hex'));
	// A fresh client over a backend that counts the packets it is asked to send.
	const connect = (exchange = reply, capabilities = {readMany : true, batch : true}) => {
		let count = 0;
		const backend = EncodedBackend.fromExchange(async bytes => {
			++count;
			++packets;
			return exchange(bytes);
		}, capabilities);
		const client = dynamic ? new DynamicClient({backend, timeoutMs : 5000})
		                       : new DeviceClient({backend, matchesHeader, timeoutMs : 5000});
		return {client, offered : () => count};
	};
	const admit = client => dynamic ? client.admit(schema, header, 17) : client.admit(header, 17);
	const connected = (...options) => {
		const made = connect(...options);
		equal(admit(made.client), Status.Ok);
		return made;
	};
	const field = (client, name) => {
		if (!dynamic)
			return control[name];
		const bound = client.bind('FieldRead', ids[name]);
		equal(bound.status, Status.Ok);
		return bound.endpoint;
	};
	const bound = (client, operation, id) => {
		const result = client.bind(operation, id);
		equal(result.status, Status.Ok);
		return result.endpoint;
	};
	const operation = result => dynamic ? result.operation : result;
	const items = result => dynamic ? result.items : result.value;
	// A ReadMany or a Batch has a value when one of its items has.
	const brief = (result, many = false) => ({
		status : operation(result).status,
		valueStatus : result.valueStatus,
		hasValue : many ? (items(result) ?? []).some(item => item.value !== undefined)
		                : result.value !== undefined
	});
	const refusal = (result, offered) => ({status : result.status, offered});
	const mutate = change => async bytes => {
		const answer = await reply(bytes);
		change(answer);
		return answer;
	};
	const watchOf = client => {
		const watch = client.bindReadMany(trm, [ field(client, 'Counter'), field(client, 'Bool') ]);
		equal(watch.status, Status.Ok);
		return watch;
	};
	const config = dto(888);
	const batchOf = (client, many = false) => {
		const items = many
		                  ? [
			                    [ 'FieldWrite', 'Config', config ], [ 'FieldRead', 'Config' ],
			                    [ 'Command', 'Accepted', dto(37) ], [ 'Service', 'Busy', dto(99) ],
			                    [ 'Service', 'Echo', dto(55) ]
		                    ]
		                  : [ [ 'FieldWrite', 'Config', config ], [ 'FieldRead', 'Config' ] ];
		const kinds = {Accepted : 65538, Busy : 65539, Echo : 65536, Config : 65536};
		if (dynamic)
			return client.batch(
			    tbm, items.map(([ kind, name, value ]) =>
			                       ({endpoint : bound(client, kind, kinds[name]), value})));
		const make = {
			FieldWrite : Batch.write,
			FieldRead : Batch.read,
			Command : Batch.command,
			Service : Batch.service
		};
		return client.batch(tbm, Batch.items(...items.map(([ kind, name, value ]) =>
		                                                      make[kind](control[name], value))));
	};
	{ // N1: a read before any admit
		const {client, offered} = connect();
		const result =
		    dynamic ? client.bind('FieldRead', ids.Config) : await client.read(control.Config);
		out.n1 = refusal(result, offered());
	}
	{ // N2: a read after close()
		const {client, offered} = connected();
		const read = field(client, 'Config');
		client.close();
		out.n2 = refusal(operation(await client.read(read)), offered());
	}
	{ // N3-N6: after a write lost once it ran
		let lose = false;
		const {client, offered} = connected(async bytes => {
			const answer = await reply(bytes);
			if (lose) {
				lose = false;
				throw lostReply();
			}
			return answer;
		});
		const read = field(client, 'Config');
		const watch = watchOf(client);
		const staleBatch =
		    dynamic ? [ {endpoint : bound(client, 'FieldRead', ids.Config)} ] : undefined;
		lose = true;
		const written = await client.write(
		    dynamic ? bound(client, 'FieldWrite', ids.Config) : control.Config, dto(777));
		equal(operation(written).status, Status.OutcomeUnknown);
		truth(client.recoveryRequired);
		out.n3 = {admit : admit(client)};
		out.n4 = refusal(operation(await client.read(read)), offered() - 1);
		const before = JSON.parse(await native('state'));
		const partial = client.confirmQuiescence({
			session : 17,
			txReleased : true,
			oldFramesExcluded : false,
			remoteSessionClosed : true
		});
		const confirmed = client.confirmQuiescence({
			session : 17,
			txReleased : true,
			oldFramesExcluded : true,
			remoteSessionClosed : true
		});
		const again = admit(client);
		const target = dynamic ? client.bind('FieldRead', ids.Config)
		                       : {status : Status.Ok, endpoint : control.Config};
		// A refused bind is the answer, not a reason to stop.
		const result = target.status === Status.Ok
		                   ? await client.read(target.endpoint)
		                   : {status : target.status, operation : {status : target.status}};
		const after = JSON.parse(await native('state'));
		out.n5 = {
			partial,
			confirmed,
			admit : again,
			read : brief(result),
			number : result.value?.number ?? 0,
			writes : after.writes - before.writes,
			reads : after.reads - before.reads
		};
		const mark = offered();
		out.n6 = {
			readMany : operation(await client.readMany(watch.binding)).status,
			// A Static JS Batch is built at each call: it has no binding to go stale.
			batch : dynamic ? operation(await client.batch(tbm, staleBatch)).status : null,
			endpoint : dynamic ? operation(await client.read(read)).status : null,
			offered : offered() - mark
		};
	}
	for (const closing of [false, true]) { // N7, N7b: cancelled by invalidate(), by close()
		const {client} = connected();
		const watch = watchOf(client);
		const pending = [
			client.read(field(client, 'Config')), client.readMany(watch.binding), batchOf(client)
		];
		if (closing)
			client.close();
		else
			client.invalidate();
		const [read, many, mixed] = await Promise.all(pending);
		out[closing ? 'n7b' : 'n7'] = {
			read : brief(read),
			readMany : brief(many, true),
			batch :
			    {...brief(mixed), hasValue : (mixed.items ?? []).some(i => i.value !== undefined)}
		};
	}
	{ // N8: a ReadMany reply whose items cannot be read whole
		const {client} = connected(mutate(answer => answer[answer.length - 1] = 2));
		const result = await client.readMany(watchOf(client).binding);
		out.n8 = {
			result : brief(result, true),
			items : (items(result) ?? []).map(i => i.valueStatus)
		};
	}
	{ // N9: the same for a mixed Batch reply
		const marker = [ 0x78, 3, 0, 0 ];
		const {client} = connected(mutate(answer => {
			const at =
			    answer.findIndex((_, i) => marker.every((byte, n) => answer[i + n] === byte));
			truth(at > 0);
			answer[at + 4] = 2;
		}));
		const result = await batchOf(client, true);
		out.n9 = {
			result : {
				...brief(result),
				hasValue : (result.items ?? []).some(i => i.value !== undefined)
			},
			items : (result.items ?? []).map(i => i.valueStatus)
		};
	}
	{ // N10: the only reply is another operation's
		const {client} = connected(mutate(answer => answer[6] = 3));
		out.n10 = brief(await client.read(field(client, 'Config'), 50));
		client.close();
	}
	{ // N11: a Command the device rejects, a Field it cannot read
		const {client} = connected();
		const outcome = result => ({
			status : operation(result).status,
			succeeded : operation(result).succeeded,
			dispatch : operation(result).dispatch,
			endpointStatus : operation(result).endpointStatus,
			hasValue : result.value !== undefined,
			valueStatus : result.valueStatus
		});
		const command = await client.command(
		    dynamic ? bound(client, 'Command', 65540) : control.Reject, dto(5));
		out.n11 = {
			command : outcome(command),
			field : outcome(await client.read(field(client, 'Unavailable')))
		};
	}
	{ // N12: a write to a read-only Field
		const {client, offered} = connected();
		const result = dynamic ? client.bind('FieldWrite', ids.ReadOnly)
		                       : await client.write(control.ReadOnly, dto(1));
		out.n12 = refusal(result, offered());
	}
	{ // N13: ReadMany and Batch over a backend without the capability
		const {client, offered} = connected(reply, {});
		const many = client.bindReadMany(trm, [ field(client, 'Counter'), field(client, 'Bool') ]);
		const readMany = many.status === Status.Ok
		                     ? operation(await client.readMany(many.binding)).status
		                     : many.status;
		out.n13 = {readMany, batch : operation(await batchOf(client)).status, offered : offered()};
	}
	return out;
}

// Compare structural wire metadata with the existing independent runtime parser.
function graph(model)
{
	const types = model.types.map(type => {
		const record = {id : type.id, kind : type.kind, wireBytes : type.wireBytes};
		if (type.kind === 1)
			record.scalarCode = type.scalarCode;
		if (type.kind === 2) {
			record.underlyingTypeId = type.underlyingTypeId;
			record.entries = type.entries.map(e => ({code : e.code.toString(), name : e.name}));
		}
		if (type.kind === 3) {
			let offset = 0;
			record.members = type.members.map(m => {
				const member =
				    {typeId : m.typeId, name : m.name, wireOffset : offset, jsName : m.name};
				offset += model.types[m.typeId].wireBytes;
				return member;
			});
		}
		if (type.kind === 4) {
			record.elementTypeId = type.elementTypeId;
			record.elementCount = type.elementCount;
		}
		// Descriptor v3.1: the wire name the generated metadata must repeat.
		if (type.name !== undefined)
			record.name = type.name;
		return record;
	});
	const catalogs = [], endpoints = [];
	for (const [index, key] of ['field', 'command', 'service'].entries()) {
		const rows = model[key + 'Catalogs'],
		      entries = model[key === 'field' ? 'fields' : key + 's'];
		for (const catalog of rows) {
			catalogs.push({
				category : index + 1,
				group : catalog.group,
				firstInCategory : catalog.first,
				count : catalog.count,
				name : catalog.name
			});
			for (const endpoint of entries.slice(catalog.first, catalog.first + catalog.count))
				endpoints.push({
					category : index + 1,
					id : endpoint.id,
					catalogName : catalog.name,
					name : endpoint.name,
					valueType : key === 'field' ? endpoint.typeId : 0,
					requestType : key === 'field' ? 0 : endpoint.requestTypeId,
					responseType : key === 'service' ? endpoint.responseTypeId : 0,
					capabilities : endpoint.capabilities ?? 0,
					path : endpointPath(model, index, endpoint)
				});
		}
	}
	return {types, catalogs, endpoints};
}

const stripPresentation = document => ({
	types : document.types.map(
	    ({cppName, jsName, ...t}) =>
	        ({...t, ...(t.members ? {members : t.members.map(({cppName, ...m}) => m)} : {})})),
	catalogs : document.catalogs.map(({category, group, firstInCategory, count, name}) =>
	                                     ({category, group, firstInCategory, count, name})),
	endpoints : document.endpoints.map(({
		                                   category,
		                                   id,
		                                   catalogName,
		                                   name,
		                                   valueType,
		                                   requestType,
		                                   responseType,
		                                   capabilities,
		                                   path
	                                   }) => ({
		                                   category,
		                                   id,
		                                   catalogName,
		                                   name,
		                                   valueType,
		                                   requestType,
		                                   responseType,
		                                   capabilities,
		                                   ...(path !== undefined ? {path} : {})
	                                   }))
});
const frozen = value => {
	if (!value || typeof value !== 'object')
		return;
	truth(Object.isFrozen(value));
	for (const child of Object.values(value))
		frozen(child);
};
const withoutLabels = ({valueStatus, ...value}) =>
    ({...value, ...(value.items ? {items : value.items.map(withoutLabels)} : {})});
const expectedState = {
	number : 777,
	reads : 6,
	writes : 4,
	commands : 3,
	services : 5,
	trace : [
		[ 2, 1, 0, 1111 ], [ 1, 1, 0, 1000 ], [ 3, 1, 0, 37 ], [ 4, 1, 0, 99 ], [ 1, 1, 1, 112 ],
		[ 1, 1, 4, 1 ], [ 2, 1, 0, 888 ], [ 1, 1, 0, 888 ], [ 3, 1, 2, 37 ], [ 4, 1, 3, 99 ],
		[ 4, 1, 0, 55 ], [ 1, 1, 0, 888 ], [ 2, 1, 0, 888 ], [ 1, 1, 0, 888 ], [ 3, 1, 2, 37 ],
		[ 4, 1, 3, 99 ], [ 4, 1, 0, 55 ], [ 2, 1, 0, 777 ]
	]
};
// What every surface answers to the negative cases. Static JS has no Batch binding
// and no endpoint binding, so it has no stale one to be refused; those two are null.
const expectedNegatives = name => {
	const dynamic = name.endsWith('dynamic');
	const refused = (status, offered = 0) => ({status, offered});
	const cancelled = {status : Status.Cancelled, valueStatus : 'Stale', hasValue : false};
	const unreadable = {status : Status.Ok, valueStatus : 'InvalidPayload', hasValue : false};
	const outcome = (dispatch, endpointStatus) => ({
		status : Status.Ok,
		succeeded : false,
		dispatch,
		endpointStatus,
		hasValue : false,
		valueStatus : 'NoValue'
	});
	return {
		n1 : refused(Status.NotAdmitted),
		n2 : refused(Status.Closed),
		n3 : {admit : Status.RecoveryRequired},
		n4 : refused(Status.RecoveryRequired),
		n5 : {
			partial : false,
			confirmed : true,
			admit : Status.Ok,
			read : {status : Status.Ok, valueStatus : 'Ok', hasValue : true},
			number : 777,
			writes : 0,
			reads : 1
		},
		n6 : {
			readMany : Status.NotAdmitted,
			batch : name === 'js-static' ? null : Status.NotAdmitted,
			endpoint : dynamic ? Status.NotAdmitted : null,
			offered : 0
		},
		n7 : {read : cancelled, readMany : cancelled, batch : cancelled},
		n7b : {read : cancelled, readMany : cancelled, batch : cancelled},
		n8 : {result : unreadable, items : []},
		n9 : {result : unreadable, items : Array(5).fill('InvalidPayload')},
		n10 : {status : Status.Timeout, valueStatus : 'NoValue', hasValue : false},
		n11 : {command : outcome(0, 5), field : outcome(9, 0)},
		n12 : refused(Status.ReadOnly),
		n13 : {readMany : Status.Unsupported, batch : Status.Unsupported, offered : 0}
	};
};

let report;
try {
	const original = JSON.parse(await readFile(nativePath, 'utf8'));
	const surfaces = [...original.surfaces, await sequence(false), await sequence(true) ];
	equal(surfaces.map(s => s.name), [ 'cpp-static', 'cpp-dynamic', 'js-static', 'js-dynamic' ]);
	for (const surface of surfaces) {
		equal(surface.state, expectedState);
		// One refused admission says the same in all four clients.
		equal(surface.refusals,
		      [ Status.NotAdmitted, Status.InvalidArgument, Status.Busy, Status.Closed ]);
		equal(surface.records.map(r => r.operation), [ 1, 4, 2, 3, 5, 6, 4, 6, 1 ]);
		equal(surface.records.map(r => r.hasValue),
		      [ false, true, false, true, true, true, false, false, false ]);
		equal(surface.records.map(r => r.status),
		      [ 0, 0, 0, 0, 0, 0, 0, 0, Status.OutcomeUnknown ]);
		equal(surface.records.map(r => r.items.length), [ 0, 0, 0, 0, 2, 5, 0, 5, 0 ]);
		equal(surface.records[5].items.map(i => i.endpointStatus), [ 0, 0, 1, 3, 0 ]);
		equal(surface.records[7].items.map(i => i.endpointStatus), [ 0, 0, 1, 3, 0 ]);
		equal(surface.records[7].items.map(i => i.hasValue), [ false, false, false, false, false ]);
		equal(surface.records[8].reply, '');
		equal(surface.records[5].items.map(i => i.valueStatus),
		      [ 'NoValue', 'Ok', 'NoValue', 'NoValue', 'Ok' ]);
		for (const [index, record] of surface.records.entries()) {
			const request = Uint8Array.from(Buffer.from(record.request, 'hex'));
			const frame = new DataView(request.buffer);
			equal([...request.subarray(0, 4) ], [ 0x54, 0x45, 0x51, 0x31 ]);
			equal(frame.getUint32(8, true), 17);
			// The lost write is the second connection's first request.
			equal(frame.getUint32(12, true), index === 8 ? 1 : index + 1);
		}
		equal(surface.records.map(withoutLabels), surfaces[0].records.map(withoutLabels));
		// The negative cases, each on a fresh connection after the scenario.
		equal(surface.negatives, expectedNegatives(surface.name));
	}
	// One rule for every surface (A2): the same value status, step by step.
	for (const surface of surfaces) {
		equal(
		    surface.records.map(r => r.valueStatus),
		    [ 'NoValue', 'Ok', 'NoValue', 'Ok', 'Ok', 'Ok', 'InvalidPayload', 'Stale', 'NoValue' ]);
		equal(surface.records[4].items.map(i => i.valueStatus), [ 'Ok', 'Ok' ]);
		equal(surface.records[7].items.map(i => i.valueStatus), Array(5).fill('Stale'));
	}
	const metadata = JSON.parse(await readFile(metadataPath, 'utf8'));
	const {structuralMetadata} = await import(pathToFileURL(metadataModulePath).href);
	equal(structuralMetadata, metadata);
	frozen(structuralMetadata);
	equal(metadata.format, 'telemetry-structural-metadata');
	equal(metadata.version, 1);
	equal(metadata.fingerprint, '0x' + schema.fingerprint.toString(16).padStart(16, '0'));
	equal(metadata.descriptorHeader, [...header ]);
	equal(stripPresentation(metadata), graph(schema));
	const number = metadata.types.flatMap(t => t.members ?? []).find(m => m.name === 'number');
	equal(number.cppName, 'number_value');
	equal(number.jsName, 'number');
	report = {
		passed : true,
		hardware : false,
		checks,
		packets,
		surfaces,
		metadataGraph : {
			types : metadata.types.length,
			catalogs : metadata.catalogs.length,
			endpoints : metadata.endpoints.length
		}
	};
} finally {
	child.stdin.end();
	equal(await exited, 0);
	equal(stderr, '');
}
report.checks = checks;
await writeFile(outputPath, JSON.stringify(report, null, 2) + '\n');
console.log(`SDK four-surface conformance checks=${checks} packets=${packets} failures=0`);
