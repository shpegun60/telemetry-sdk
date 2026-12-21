/* Four-surface SDK oracle: actual typed/runtime clients and the existing native Model. MIT. */
#include "../batch_static/Model.hpp"
#include <conformance_api/ClientBindings.hpp>
#include <integration/batch/StaticClient.hpp>
#include <integration/batch/Client.hpp>
#include <integration/read_many/StaticClient.hpp>
#include <integration/read_many/Client.hpp>
#include <integration/encoded/Backend.hpp>
#include <integration/encoded/BatchDispatcher.hpp>
#include <telemetry/runtime/DynamicValueWriter.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace native = static_batch_fixture;
namespace api = conformance_api;
namespace cl = telemetry::client;
namespace en = telemetry::integration::encoded;
namespace dy = telemetry::integration::dynamic;
namespace rm = telemetry::integration::read_many;
namespace bt = telemetry::integration::batch;
namespace rt = telemetry::runtime;
namespace ew = telemetry::protocol::encoded;
using Data = api::control::types::Config;
static unsigned checks = 0;

static void check(bool ok, unsigned line) noexcept
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "SDK conformance check=%u line=%u failed\n", checks, line);
		std::abort();
	}
}

#define CHECK(...) check(bool(__VA_ARGS__), __LINE__)

static std::string hex(cl::Input input)
{
	static constexpr char digits[] = "0123456789abcdef";
	std::string result;
	for (auto byte : input) {
		const auto value = std::to_integer<unsigned>(byte);
		result.push_back(digits[value >> 4]);
		result.push_back(digits[value & 15]);
	}
	return result;
}

template<class Status>
static const char* label(Status status) noexcept
{
	switch (status) {
		case Status::Ok:
			return "Ok";
		case Status::Stale:
			return "Stale";
		case Status::NoValue:
			return "NoValue";
		case Status::InvalidPayload:
			return "InvalidPayload";
		default:
			return "TypeMismatch";
	}
}

struct Item {
	std::uint32_t id;
	unsigned operation = 0, status = 0, dispatch = 0, endpointStatus = 0;
	bool succeeded = false, accepted = false, executed = false, hasValue = false;
	const char* valueStatus = nullptr;
};

struct Record {
	unsigned operation = 0, status = 0, dispatch = 0, endpointStatus = 0;
	bool succeeded = false, accepted = false, executed = false, hasValue = false;
	const char* valueStatus = nullptr;
	std::string request, reply, payload;
	std::vector<Item> items;

	void capture(const cl::ResultView& result, bool present, const char* values = nullptr)
	{
		operation = static_cast<unsigned>(result.operation);
		status = static_cast<unsigned>(result.status);
		dispatch = result.dispatch;
		endpointStatus = result.endpointStatus;
		succeeded = result.succeeded();
		accepted = result.accepted();
		executed = result.executed();
		hasValue = present;
		valueStatus = values;
		payload = hex(result.payload);
	}

	void item(std::uint32_t id, const cl::ResultView& outcome, bool present, const char* values)
	{
		items.push_back({id, static_cast<unsigned>(outcome.operation),
		                 static_cast<unsigned>(outcome.status), outcome.dispatch,
		                 outcome.endpointStatus, outcome.succeeded(), outcome.accepted(),
		                 outcome.executed(), present, values});
	}
};

// One observation of a negative case, written as JSON: the same keys and values
// Conformance.mjs builds on the JS surfaces.
struct Obj {
	std::string text;

	Obj& raw(const char* key, const std::string& value)
	{
		text += (text.empty() ? "\"" : ",\"") + std::string{key} + "\":" + value;
		return *this;
	}

	Obj& num(const char* key, unsigned value)
	{
		return raw(key, std::to_string(value));
	}

	Obj& flag(const char* key, bool value)
	{
		return raw(key, value ? "true" : "false");
	}

	Obj& str(const char* key, const char* value)
	{
		return raw(key, std::string{"\""} + value + "\"");
	}

	Obj& obj(const char* key, const Obj& value)
	{
		return raw(key, value.json());
	}

	[[nodiscard]] std::string json() const
	{
		return "{" + text + "}";
	}
};

struct Surface {
	const char* name;
	std::array<Record, 9> records{};
	std::array<native::Event, 128> trace{};
	unsigned count = 0, number = 0, reads = 0, writes = 0, commands = 0, services = 0;
	// Statuses of four refused admissions: a header the descriptor does not match, session 0,
	// a second admission without confirmQuiescence(), and a closed client.
	std::array<unsigned, 4> refusals{};
	// The negative cases N1-N13, each on a fresh connection after the scenario.
	std::string negatives{};

	void finish() noexcept
	{
		trace = native::trace;
		count = native::traceCount;
		number = native::device.current.number;
		reads = native::device.reads;
		writes = native::device.writes;
		commands = native::device.commands;
		services = native::device.services;
		CHECK(native::decoy.reads == 0 && native::decoy.writes == 0 &&
		      native::decoy.commands == 0 && native::decoy.services == 0);
	}
};

struct Metadata {
	std::array<rt::RuntimeType, 32> types{};
	std::array<rt::RuntimeMember, 32> members{};
	std::array<rt::RuntimeEnumEntry, 16> enums{};
	std::array<rt::RuntimeCatalog, 8> catalogs{};
	std::array<rt::RuntimeEndpoint, 40> endpoints{};
	rt::RuntimeSchemaWorkspace workspace{types, members, enums, catalogs, endpoints};
	rt::RuntimeSchema schema;

	Metadata() noexcept
	{
		const auto parsed = rt::RuntimeSchema::parse(native::descriptorBytes, workspace);
		CHECK(parsed);
		schema = parsed.schema;
	}
};

struct Port {
	std::uint32_t now = 0;
	cl::Clock clock{this, +[](void* p) noexcept {
		                return static_cast<Port*>(p)->now;
	                }};
	std::array<std::byte, 8192> tx{}, rx{}, response{}, scratch{}, packet{};
	telemetry::Workspace workspace{scratch};
	en::EncodedBackend backend;
	rm::wire::Capability trm{17, native::descriptor.fingerprint()};
	bt::wire::Capability tbm{17, native::descriptor.fingerprint(), 32, 8192, 8192};
	// The next reply arrives with a Bool member set to 2: the envelope still checks, the
	// value cannot be read. 1: Config's, in a single read (frame byte 36); 2: the last byte
	// of a reply, a ReadMany's Bool; 3: Config's, in a Batch (the byte after number 888).
	unsigned corrupt = 0;

	// A port whose backend offers ReadMany and Batch, or does not.
	explicit Port(bool optional = true) noexcept : backend{tx, rx, clock, 30000, optional, optional}
	{}

	void damage(std::size_t size) noexcept
	{
		if (corrupt == 1) {
			response[36] = std::byte{2};
		} else if (corrupt == 2) {
			response[size - 1] = std::byte{2};
		} else if (corrupt == 3) {
			constexpr std::array<std::byte, 4> marker{std::byte{0x78}, std::byte{3}, std::byte{0},
			                                          std::byte{0}};
			const auto end = response.begin() + static_cast<std::ptrdiff_t>(size);
			const auto at = std::search(response.begin(), end, marker.begin(), marker.end());
			CHECK(at != end && end - at > 4);
			at[4] = std::byte{2};
		}
		corrupt = 0;
	}

	template<class Client, class Retire>
	void exchange(Client& client, Record& record, Retire retire)
	{
		auto offered = client.nextPacket();
		CHECK(offered);
		std::copy(offered.bytes.begin(), offered.bytes.end(), packet.begin());
		offered.bytes = cl::Input{packet}.first(offered.bytes.size());
		record.request = hex(offered.bytes);
		CHECK(client.prepareHandoff(offered.session, offered.requestId));
		CHECK(client.onSendAccepted(offered.session, offered.requestId));
		const auto parsed = ew::parse(offered.bytes);
		CHECK(parsed);
		const auto reply = parsed.header.operation == ew::Operation::ReadMany
		                       ? en::dispatchEncoded(native::model.view(), workspace, 17,
		                                             offered.bytes, response, trm)
		                       : en::dispatchEncoded(native::model.view(), workspace, 17,
		                                             offered.bytes, response, tbm);
		CHECK(reply);
		if (corrupt)
			damage(reply.written);
		record.reply = hex(cl::Input{response}.first(reply.written));
		retire();
		CHECK(client.onReply(cl::Input{response}.first(reply.written), offered.session,
		                     offered.requestId));
		client.process(now);
	}

	template<class Client>
	void exchange(Client& client, Record& record)
	{
		exchange(client, record, []() noexcept {
		});
	}

	// The request reaches the device and runs there; its reply never comes
	// back, and the request's time runs out.
	template<class Client>
	void lose(Client& client, Record& record)
	{
		auto offered = client.nextPacket();
		CHECK(offered);
		std::copy(offered.bytes.begin(), offered.bytes.end(), packet.begin());
		offered.bytes = cl::Input{packet}.first(offered.bytes.size());
		record.request = hex(offered.bytes);
		CHECK(client.prepareHandoff(offered.session, offered.requestId));
		CHECK(client.onSendAccepted(offered.session, offered.requestId));
		CHECK(
		    en::dispatchEncoded(native::model.view(), workspace, 17, offered.bytes, response, tbm));
		now += 30001;
		client.process(now);
	}

	// The reply reaches the client with another operation's byte (a Service's for a
	// read's): the backend takes it for another request's and goes on waiting, and the
	// request's time runs out.
	template<class Client>
	void misdirect(Client& client)
	{
		auto offered = client.nextPacket();
		CHECK(offered);
		std::copy(offered.bytes.begin(), offered.bytes.end(), packet.begin());
		offered.bytes = cl::Input{packet}.first(offered.bytes.size());
		CHECK(client.prepareHandoff(offered.session, offered.requestId));
		CHECK(client.onSendAccepted(offered.session, offered.requestId));
		const auto reply =
		    en::dispatchEncoded(native::model.view(), workspace, 17, offered.bytes, response, tbm);
		CHECK(reply);
		response[6] = std::byte{3};
		(void)client.onReply(cl::Input{response}.first(reply.written), offered.session,
		                     offered.requestId);
		now += 30001;
		client.process(now);
	}
};

static unsigned code(cl::Status status) noexcept
{
	return static_cast<unsigned>(status);
}

// Packets a client would still send: none for a refused request.
template<class Client>
static unsigned offered(Client& client) noexcept
{
	return client.nextPacket() ? 1u : 0u;
}

static Obj refusal(cl::Status status, unsigned sent)
{
	return Obj{}.num("status", code(status)).num("offered", sent);
}

// What a completed request says, in the terms every surface shares.
struct Seen {
	unsigned status = 99;
	const char* values = "";
	bool value = false;

	[[nodiscard]] Obj brief() const
	{
		return Obj{}.num("status", status).str("valueStatus", values).flag("hasValue", value);
	}
};

static Obj outcome(const cl::ResultView& result, const char* values, bool value)
{
	return Obj{}
	    .num("status", code(result.status))
	    .flag("succeeded", result.succeeded())
	    .num("dispatch", result.dispatch)
	    .num("endpointStatus", result.endpointStatus)
	    .flag("hasValue", value)
	    .str("valueStatus", values);
}

static std::string quoted(const char* value)
{
	return std::string{"\""} + value + "\"";
}

static Data data(std::uint32_t number) noexcept
{
	return {
	    number,     true,      {0, 65535, 17}, static_cast<decltype(Data::mode)>(-123),
	    UINT64_MAX, INT64_MIN, 4.25f,          std::bit_cast<double>(UINT64_C(0x8000000000000000))};
}

static void exact(const Data& value, std::uint32_t number) noexcept
{
	CHECK(value.number_value == number && value.enabled);
	CHECK((value.gains == std::array<std::uint16_t, 3>{0, 65535, 17}));
	CHECK(static_cast<std::int16_t>(value.mode) == -123);
	CHECK(value.large == UINT64_MAX && value.negative == INT64_MIN);
	CHECK(std::bit_cast<std::uint32_t>(value.f32) == 0x40880000);
	CHECK(std::bit_cast<std::uint64_t>(value.f64) == UINT64_C(0x8000000000000000));
}

static std::uint32_t number(rt::DynamicValueView value) noexcept
{
	const auto member = value.member("number");
	CHECK(member);
	const auto result = member.value.get<std::uint32_t>();
	CHECK(result);
	return result.value;
}

static std::array<std::byte, 41> runtimeData(const rt::RuntimeSchema& schema,
                                             std::uint32_t number) noexcept
{
	// This fixture's all-zero representation is canonical, checked by begin(); it is not a device default.
	std::array<std::byte, 41> seed{}, staging{}, output{};
	auto writer = rt::DynamicValueWriter::begin(schema, 14, seed, staging);
	CHECK(writer);
	auto set = [&](const char* path, auto value) noexcept {
		const auto handle = schema.resolve(14, path);
		CHECK(handle);
		CHECK(writer.set(handle.value, value) == rt::Status::Ok);
	};
	set("number", number);
	set("enabled", true);
	set("gains[0]", std::uint16_t{0});
	set("gains[1]", std::uint16_t{65535});
	set("gains[2]", std::uint16_t{17});
	const auto mode = schema.resolve(14, "mode");
	CHECK(mode);
	CHECK(writer.setEnumUnderlying(mode.value, std::int16_t{-123}) == rt::Status::Ok);
	set("large", UINT64_MAX);
	set("negative", INT64_MIN);
	set("f32", 4.25f);
	set("f64", std::bit_cast<double>(UINT64_C(0x8000000000000000)));
	CHECK(writer.commit(output));
	return output;
}

// N1-N13 for the typed Static client, each on a fresh connection after the scenario.
static std::string staticNegatives()
{
	using Client = cl::DeviceClient<api::client::CodecPolicy, 4, 4096, 256>;
	const auto good = api::client::CodecPolicy::descriptorHeader();
	const auto ignore = [](const auto&) noexcept {
	};
	const auto fields = [] {
		return rm::fields(api::control::Counter, api::control::Bool);
	};
	const auto admitted = [&](Client& client) {
		CHECK(client.admit(good, 17) == cl::Status::Ok);
	};
	Obj all;
	{ // N1: a read before any admit
		Port port;
		Client client{port.backend, port.clock};
		const auto result = client.read(api::control::Config, ignore);
		all.obj("n1", refusal(result.status, offered(client)));
	}
	{ // N2: a read after close()
		Port port;
		Client client{port.backend, port.clock};
		admitted(client);
		client.close();
		const auto result = client.read(api::control::Config, ignore);
		all.obj("n2", refusal(result.status, offered(client)));
	}
	{ // N3-N6: after a write lost once it ran
		Port port;
		Client client{port.backend, port.clock};
		admitted(client);
		const auto watch = rm::bindReadMany(client, port.backend, port.trm, fields());
		CHECK(watch);
		const auto first = data(888);
		const auto request =
		    bt::items(bt::write(api::control::Config, first), bt::read(api::control::Config));
		bt::StaticBatchStorage<api::client::CodecPolicy, decltype(request)> storage;
		const auto batch = bt::bindBatch(client, port.backend, port.tbm, request);
		CHECK(batch);
		CHECK(client.write(api::control::Config, data(777), [](const auto& result) noexcept {
			CHECK(result.status == cl::Status::OutcomeUnknown);
		}));
		Record unused;
		port.lose(client, unused);
		CHECK(client.recoveryRequired());
		all.obj("n3", Obj{}.num("admit", code(client.admit(good, 17))));
		const auto blocked = client.read(api::control::Config, ignore);
		all.obj("n4", refusal(blocked.status, offered(client)));
		const auto reads = native::device.reads, writes = native::device.writes;
		const bool partial = client.confirmQuiescence({17, true, false, true});
		const bool confirmed = client.confirmQuiescence({17, true, true, true});
		const auto again = client.admit(good, 17);
		Seen read;
		std::uint32_t number = 0;
		CHECK(client.read(api::control::Config, [&](const auto& result) noexcept {
			read = {code(result.status), label(result.valueStatus), result.hasValue()};
			if (result.hasValue())
				number = result.value().number_value;
		}));
		port.exchange(client, unused);
		all.obj("n5", Obj{}
		                  .flag("partial", partial)
		                  .flag("confirmed", confirmed)
		                  .num("admit", code(again))
		                  .obj("read", read.brief())
		                  .num("number", number)
		                  .num("writes", native::device.writes - writes)
		                  .num("reads", native::device.reads - reads));
		const auto many = rm::readMany(client, watch.binding, ignore);
		const auto mixed = bt::batch(client, batch.binding, request, storage, ignore);
		all.obj("n6", Obj{}
		                  .num("readMany", code(many.status))
		                  .num("batch", code(mixed.status))
		                  .raw("endpoint", "null")
		                  .num("offered", offered(client)));
	}
	for (const bool closing : {false, true}) { // N7, N7b: cancelled by invalidate(), by close()
		Port port;
		Client client{port.backend, port.clock};
		admitted(client);
		const auto watch = rm::bindReadMany(client, port.backend, port.trm, fields());
		CHECK(watch);
		const auto first = data(1);
		const auto request = bt::items(bt::write(api::control::Config, first));
		bt::StaticBatchStorage<api::client::CodecPolicy, decltype(request)> storage;
		const auto batch = bt::bindBatch(client, port.backend, port.tbm, request);
		CHECK(batch);
		Seen read, many, mixed;
		CHECK(client.read(api::control::Config, [&](const auto& result) noexcept {
			read = {code(result.status), label(result.valueStatus), result.hasValue()};
		}));
		CHECK(rm::readMany(client, watch.binding, [&](const auto& result) noexcept {
			many = {code(result.operation.status), label(result.valueStatus),
			        result.template get<0>().hasValue() || result.template get<1>().hasValue()};
		}));
		CHECK(bt::batch(client, batch.binding, request, storage, [&](const auto& result) noexcept {
			mixed = {code(result.operation.status), label(result.valueStatus), false};
		}));
		if (closing)
			client.close();
		else
			client.invalidate();
		for (unsigned i = 0; i < 4; ++i)
			client.process(port.now);
		CHECK(client.pending() == 0);
		all.obj(closing ? "n7b" : "n7", Obj{}
		                                    .obj("read", read.brief())
		                                    .obj("readMany", many.brief())
		                                    .obj("batch", mixed.brief()));
	}
	{ // N8: a ReadMany reply whose items cannot be read whole
		Port port;
		Client client{port.backend, port.clock};
		admitted(client);
		const auto watch = rm::bindReadMany(client, port.backend, port.trm, fields());
		CHECK(watch);
		Seen seen;
		std::string items = "[";
		CHECK(rm::readMany(client, watch.binding, [&](const auto& result) noexcept {
			seen = {code(result.operation.status), label(result.valueStatus), false};
			[&]<std::size_t... I>(std::index_sequence<I...>) {
				(
				    [&] {
					    if (result.template get<I>())
						    items += (items.size() > 1 ? "," : "") +
						             quoted(label(result.template get<I>().valueStatus));
				    }(),
				    ...);
			}(std::make_index_sequence<2>{});
		}));
		port.corrupt = 2;
		Record unused;
		port.exchange(client, unused);
		all.obj("n8", Obj{}.obj("result", seen.brief()).raw("items", items + "]"));
	}
	{ // N9: the same for a mixed Batch reply
		Port port;
		Client client{port.backend, port.clock};
		admitted(client);
		const auto written = data(888), configured = data(37), echoed = data(99), final = data(55);
		const auto request = bt::items(
		    bt::write(api::control::Config, written), bt::read(api::control::Config),
		    bt::command(api::control::Accepted, configured),
		    bt::service(api::control::Busy, echoed), bt::service(api::control::Echo, final));
		bt::StaticBatchStorage<api::client::CodecPolicy, decltype(request)> storage;
		const auto batch = bt::bindBatch(client, port.backend, port.tbm, request);
		CHECK(batch);
		Seen seen;
		std::string items = "[";
		CHECK(bt::batch(client, batch.binding, request, storage, [&](const auto& result) noexcept {
			seen = {code(result.operation.status), label(result.valueStatus), false};
			[&]<std::size_t... I>(std::index_sequence<I...>) {
				(
				    [&] {
					    const auto item = result.template get<I>();
					    if (item) {
						    items +=
						        (items.size() > 1 ? "," : "") + quoted(label(item->valueStatus));
						    seen.value = seen.value || item->hasValue();
					    }
				    }(),
				    ...);
			}(std::make_index_sequence<5>{});
		}));
		port.corrupt = 3;
		Record unused;
		port.exchange(client, unused);
		all.obj("n9", Obj{}.obj("result", seen.brief()).raw("items", items + "]"));
	}
	{ // N10: the only reply is another operation's
		Port port;
		Client client{port.backend, port.clock};
		admitted(client);
		Seen seen;
		CHECK(client.read(api::control::Config, [&](const auto& result) noexcept {
			seen = {code(result.status), label(result.valueStatus), result.hasValue()};
		}));
		port.misdirect(client);
		all.obj("n10", seen.brief());
	}
	{ // N11: a Command the device rejects, a Field it cannot read
		Port port;
		Client client{port.backend, port.clock};
		admitted(client);
		Obj command, field;
		Record unused;
		CHECK(client.command(api::control::Reject, data(5), [&](const auto& result) noexcept {
			command = outcome(result, label(result.valueStatus), false);
		}));
		port.exchange(client, unused);
		CHECK(client.read(api::control::Unavailable, [&](const auto& result) noexcept {
			field = outcome(result, label(result.valueStatus), result.hasValue());
		}));
		port.exchange(client, unused);
		all.obj("n11", Obj{}.obj("command", command).obj("field", field));
	}
	{ // N12: a write to a read-only Field. The typed handle compiles; the answer is at run time.
		Port port;
		Client client{port.backend, port.clock};
		admitted(client);
		const auto result = client.write(api::control::ReadOnly, data(1), ignore);
		all.obj("n12", refusal(result.status, offered(client)));
	}
	{ // N13: ReadMany and Batch over a backend without the capability
		Port port{false};
		Client client{port.backend, port.clock};
		admitted(client);
		const auto many = rm::bindReadMany(client, port.backend, port.trm, fields());
		const auto first = data(1);
		const auto request = bt::items(bt::write(api::control::Config, first));
		bt::StaticBatchStorage<api::client::CodecPolicy, decltype(request)> storage;
		const auto batch = bt::bindBatch(client, port.backend, port.tbm, request);
		const auto manyStatus =
		    many ? rm::readMany(client, many.binding, ignore).status : many.status;
		const auto batchStatus =
		    batch ? bt::batch(client, batch.binding, request, storage, ignore).status
		          : batch.status;
		all.obj("n13", Obj{}
		                   .num("readMany", code(manyStatus))
		                   .num("batch", code(batchStatus))
		                   .num("offered", offered(client)));
	}
	return all.json();
}

static Surface staticSequence()
{
	native::reset();
	Port port;
	Surface surface{"cpp-static"};
	cl::DeviceClient<api::client::CodecPolicy, 4, 4096, 256> client{port.backend, port.clock};
	CHECK(client.admit(api::client::CodecPolicy::descriptorHeader(), 17) == cl::Status::Ok);
	const auto written = data(1111), configured = data(37), echoed = data(99),
	           batchValue = data(888), final = data(55);
	CHECK(client.write(api::control::Config, written, [&](const auto& result) noexcept {
		surface.records[0].capture(result, false, label(result.valueStatus));
	}));
	port.exchange(client, surface.records[0]);
	CHECK(client.read(api::control::Config, [&](const auto& result) noexcept {
		CHECK(result.hasValue());
		exact(result.value(), 1000);
		surface.records[1].capture(result, true, label(result.valueStatus));
	}));
	port.exchange(client, surface.records[1]);
	CHECK(client.command(api::control::Configure, configured, [&](const auto& result) noexcept {
		CHECK(result.executed());
		surface.records[2].capture(result, false, label(result.valueStatus));
	}));
	port.exchange(client, surface.records[2]);
	CHECK(client.service(api::control::Echo, echoed, [&](const auto& result) noexcept {
		CHECK(result.hasValue());
		exact(result.value(), 99);
		surface.records[3].capture(result, true, label(result.valueStatus));
	}));
	port.exchange(client, surface.records[3]);
	const auto watch = rm::bindReadMany(client, port.backend, port.trm,
	                                    rm::fields(api::control::Counter, api::control::Bool));
	CHECK(watch);
	CHECK(rm::readMany(client, watch.binding, [&](const auto& result) noexcept {
		auto& record = surface.records[4];
		record.capture(result.operation, false, label(result.valueStatus));
		CHECK(result.template get<0>().hasValue() && result.template get<0>().value() == 112);
		CHECK(result.template get<1>().hasValue() && result.template get<1>().value());
		[&]<std::size_t... I>(std::index_sequence<I...>) {
			(record.items.push_back({result.template get<I>().id, 0,
			                         static_cast<unsigned>(result.template get<I>().status), 0, 0,
			                         false, false, false, result.template get<I>().hasValue(),
			                         label(result.template get<I>().valueStatus)}),
			 ...);
		}(std::make_index_sequence<2>{});
		record.hasValue =
		    std::any_of(record.items.begin(), record.items.end(), [](const auto& item) {
			    return item.hasValue;
		    });
	}));
	port.exchange(client, surface.records[4]);
	const auto request =
	    bt::items(bt::write(api::control::Config, batchValue), bt::read(api::control::Config),
	              bt::command(api::control::Accepted, configured),
	              bt::service(api::control::Busy, echoed), bt::service(api::control::Echo, final));
	bt::StaticBatchStorage<api::client::CodecPolicy, decltype(request)> storage;
	const auto batch = bt::bindBatch(client, port.backend, port.tbm, request);
	CHECK(batch);
	auto complete = [&](auto& record, const auto& result) noexcept {
		record.capture(result.operation, false, label(result.valueStatus));
		[&]<std::size_t... I>(std::index_sequence<I...>) {
			(
			    [&] {
				    const auto item = result.template get<I>();
				    CHECK(item);
				    constexpr std::array<std::uint32_t, 5> ids{65536, 65536, 65538, 65539, 65536};
				    record.item(ids[I], item->operation, item->hasValue(),
				                label(item->valueStatus));
			    }(),
			    ...);
		}(std::make_index_sequence<5>{});
		record.hasValue =
		    std::any_of(record.items.begin(), record.items.end(), [](const auto& item) {
			    return item.hasValue;
		    });
	};
	CHECK(bt::batch(client, batch.binding, request, storage, [&](const auto& result) noexcept {
		complete(surface.records[5], result);
		exact(result.template get<1>()->value(), 888);
		exact(result.template get<4>()->value(), 55);
	}));
	port.exchange(client, surface.records[5]);
	// A2: the device answered, so the read is Ok; its value could not be read.
	CHECK(client.read(api::control::Config, [&](const auto& result) noexcept {
		CHECK(result.status == cl::Status::Ok && result.succeeded() && !result.hasValue());
		CHECK(result.valueStatus == cl::ValueStatus::InvalidPayload);
		surface.records[6].capture(result, false, label(result.valueStatus));
	}));
	port.corrupt = 1;
	port.exchange(client, surface.records[6]);
	CHECK(bt::batch(client, batch.binding, request, storage, [&](const auto& result) noexcept {
		complete(surface.records[7], result);
		CHECK(result.valueStatus == bt::ValueStatus::Stale);
		for (const auto& item : surface.records[7].items)
			CHECK(!item.hasValue);
	}));
	port.exchange(client, surface.records[7], [&]() noexcept {
		client.invalidate();
	});
	client.close();
	client.process(port.now);
	CHECK(client.drained());
	// A second connection: a write whose reply is lost after the device ran it.
	{
		Port lost;
		cl::DeviceClient<api::client::CodecPolicy, 4, 4096, 256> second{lost.backend, lost.clock};
		CHECK(second.admit(api::client::CodecPolicy::descriptorHeader(), 17) == cl::Status::Ok);
		CHECK(second.write(api::control::Config, data(777), [&](const auto& result) noexcept {
			CHECK(result.status == cl::Status::OutcomeUnknown);
			surface.records[8].capture(result, false, label(result.valueStatus));
		}));
		lost.lose(second, surface.records[8]);
		CHECK(second.recoveryRequired());
		second.close();
		second.process(lost.now);
	}
	surface.finish();
	{
		Port rport;
		const auto good = api::client::CodecPolicy::descriptorHeader();
		std::array<std::byte, 64> wrong{};
		cl::DeviceClient<api::client::CodecPolicy, 4, 4096, 256> a{rport.backend, rport.clock};
		surface.refusals[0] = static_cast<unsigned>(a.admit(wrong, 17));
		surface.refusals[1] = static_cast<unsigned>(a.admit(good, 0));
		CHECK(a.admit(good, 17) == cl::Status::Ok);
		surface.refusals[2] = static_cast<unsigned>(a.admit(good, 17));
		Port cport;
		cl::DeviceClient<api::client::CodecPolicy, 4, 4096, 256> b{cport.backend, cport.clock};
		b.close();
		surface.refusals[3] = static_cast<unsigned>(b.admit(good, 17));
	}
	surface.negatives = staticNegatives();
	return surface;
}

// N1-N13 for the runtime Dynamic client, each on a fresh connection after the scenario.
static std::string dynamicNegatives(const Metadata& metadata)
{
	using Client = dy::DynamicClient<4, 4096, 2048>;
	const auto good = cl::Input{native::descriptorBytes}.first(64);
	const auto ignore = [](const dy::DynamicResult&) noexcept {
	};
	const auto admitted = [&](Client& client) {
		CHECK(client.admit(metadata.schema, good, 17) == cl::Status::Ok);
	};
	const auto bind = [](Client& client, cl::Operation operation, std::uint32_t id) {
		const auto bound = client.bind(operation, id);
		CHECK(bound);
		return bound.endpoint;
	};
	const std::array<std::uint32_t, 2> ids{65537, 65540};
	Obj all;
	{ // N1: a read before any admit. bind() is refused too, so the read needs a binding
		// of an earlier admission to be tried at all: none exists, the refusal is bind's.
		Port port;
		Client client{port.backend, port.clock};
		const auto bound = client.bind(cl::Operation::FieldRead, 65536);
		all.obj("n1", refusal(bound.status, offered(client)));
	}
	{ // N2: a read after close()
		Port port;
		Client client{port.backend, port.clock};
		admitted(client);
		const auto read = bind(client, cl::Operation::FieldRead, 65536);
		client.close();
		const auto result = client.read(read, ignore);
		all.obj("n2", refusal(result.status, offered(client)));
	}
	{ // N3-N6: after a write lost once it ran
		Port port;
		Client client{port.backend, port.clock};
		admitted(client);
		const auto read = bind(client, cl::Operation::FieldRead, 65536);
		const auto write = bind(client, cl::Operation::FieldWrite, 65536);
		const auto watch = rm::bindReadMany(client, port.backend, port.trm, ids);
		CHECK(watch);
		const std::array<bt::Endpoint, 2> endpoints{
		    {{cl::Operation::FieldWrite, 65536}, {cl::Operation::FieldRead, 65536}}};
		const auto batch = bt::bindBatch(client, port.backend, port.tbm, endpoints);
		CHECK(batch);
		const auto lostValue = runtimeData(metadata.schema, 777);
		CHECK(client.write(write, lostValue, [](const dy::DynamicResult& result) noexcept {
			CHECK(result.operation.status == cl::Status::OutcomeUnknown);
		}));
		Record unused;
		port.lose(client, unused);
		CHECK(client.recoveryRequired());
		all.obj("n3", Obj{}.num("admit", code(client.admit(metadata.schema, good, 17))));
		const auto blocked = client.read(read, ignore);
		all.obj("n4", refusal(blocked.status, offered(client)));
		const auto reads = native::device.reads, writes = native::device.writes;
		const bool partial = client.confirmQuiescence({17, true, false, true});
		const bool confirmed = client.confirmQuiescence({17, true, true, true});
		const auto again = client.admit(metadata.schema, good, 17);
		const auto fresh = client.bind(cl::Operation::FieldRead, 65536);
		CHECK(fresh);
		Seen seen;
		std::uint32_t value = 0;
		CHECK(client.read(fresh.endpoint, [&](const dy::DynamicResult& result) noexcept {
			seen = {code(result.operation.status), label(result.valueStatus), result.hasValue()};
			if (result.hasValue())
				value = number(result.value);
		}));
		port.exchange(client, unused);
		all.obj("n5", Obj{}
		                  .flag("partial", partial)
		                  .flag("confirmed", confirmed)
		                  .num("admit", code(again))
		                  .obj("read", seen.brief())
		                  .num("number", value)
		                  .num("writes", native::device.writes - writes)
		                  .num("reads", native::device.reads - reads));
		const auto many =
		    rm::readMany(client, watch.binding, [](const rm::ReadManyResult&) noexcept {
		    });
		const std::array<cl::Input, 2> payloads{lostValue, {}};
		std::array<std::byte, 8192> scratch{};
		const auto mixed = bt::batch(client, batch.binding, payloads, scratch,
		                             [](const bt::BatchResult&) noexcept {
		                             });
		const auto old = client.read(read, ignore);
		all.obj("n6", Obj{}
		                  .num("readMany", code(many.status))
		                  .num("batch", code(mixed.status))
		                  .num("endpoint", code(old.status))
		                  .num("offered", offered(client)));
	}
	for (const bool closing : {false, true}) { // N7, N7b: cancelled by invalidate(), by close()
		Port port;
		Client client{port.backend, port.clock};
		admitted(client);
		const auto read = bind(client, cl::Operation::FieldRead, 65536);
		const auto watch = rm::bindReadMany(client, port.backend, port.trm, ids);
		CHECK(watch);
		const std::array<bt::Endpoint, 1> endpoints{{{cl::Operation::FieldWrite, 65536}}};
		const auto batch = bt::bindBatch(client, port.backend, port.tbm, endpoints);
		CHECK(batch);
		const auto value = runtimeData(metadata.schema, 1);
		const std::array<cl::Input, 1> payloads{value};
		std::array<std::byte, 8192> scratch{};
		Seen one, many, mixed;
		CHECK(client.read(read, [&](const dy::DynamicResult& result) noexcept {
			one = {code(result.operation.status), label(result.valueStatus), result.hasValue()};
		}));
		CHECK(rm::readMany(client, watch.binding, [&](const rm::ReadManyResult& result) noexcept {
			many = {code(result.operation.status), label(result.valueStatus),
			        result.count && result.items[0].hasValue()};
		}));
		CHECK(bt::batch(
		    client, batch.binding, payloads, scratch, [&](const bt::BatchResult& result) noexcept {
			    mixed = {code(result.operation.status), label(result.valueStatus), false};
		    }));
		if (closing)
			client.close();
		else
			client.invalidate();
		for (unsigned i = 0; i < 4; ++i)
			client.process(port.now);
		CHECK(client.pending() == 0);
		all.obj(closing ? "n7b" : "n7", Obj{}
		                                    .obj("read", one.brief())
		                                    .obj("readMany", many.brief())
		                                    .obj("batch", mixed.brief()));
	}
	{ // N8: a ReadMany reply whose items cannot be read whole
		Port port;
		Client client{port.backend, port.clock};
		admitted(client);
		const auto watch = rm::bindReadMany(client, port.backend, port.trm, ids);
		CHECK(watch);
		Seen seen;
		std::string items = "[";
		CHECK(rm::readMany(client, watch.binding, [&](const rm::ReadManyResult& result) noexcept {
			seen = {code(result.operation.status), label(result.valueStatus), false};
			for (unsigned i = 0; i < result.count; ++i)
				items += (items.size() > 1 ? "," : "") + quoted(label(result.items[i].valueStatus));
		}));
		port.corrupt = 2;
		Record unused;
		port.exchange(client, unused);
		all.obj("n8", Obj{}.obj("result", seen.brief()).raw("items", items + "]"));
	}
	{ // N9: the same for a mixed Batch reply
		Port port;
		Client client{port.backend, port.clock};
		admitted(client);
		const std::array<bt::Endpoint, 5> endpoints{{{cl::Operation::FieldWrite, 65536},
		                                             {cl::Operation::FieldRead, 65536},
		                                             {cl::Operation::Command, 65538},
		                                             {cl::Operation::Service, 65539},
		                                             {cl::Operation::Service, 65536}}};
		const auto batch = bt::bindBatch(client, port.backend, port.tbm, endpoints);
		CHECK(batch);
		const auto written = runtimeData(metadata.schema, 888),
		           configured = runtimeData(metadata.schema, 37),
		           echoed = runtimeData(metadata.schema, 99),
		           final = runtimeData(metadata.schema, 55);
		const std::array<cl::Input, 5> payloads{written, {}, configured, echoed, final};
		std::array<std::byte, 8192> scratch{};
		Seen seen;
		std::string items = "[";
		CHECK(bt::batch(
		    client, batch.binding, payloads, scratch, [&](const bt::BatchResult& result) noexcept {
			    seen = {code(result.operation.status), label(result.valueStatus), false};
			    for (unsigned i = 0; i < result.count; ++i) {
				    items +=
				        (items.size() > 1 ? "," : "") + quoted(label(result.items[i].valueStatus));
				    seen.value = seen.value || result.items[i].hasValue();
			    }
		    }));
		port.corrupt = 3;
		Record unused;
		port.exchange(client, unused);
		all.obj("n9", Obj{}.obj("result", seen.brief()).raw("items", items + "]"));
	}
	{ // N10: the only reply is another operation's
		Port port;
		Client client{port.backend, port.clock};
		admitted(client);
		const auto read = bind(client, cl::Operation::FieldRead, 65536);
		Seen seen;
		CHECK(client.read(read, [&](const dy::DynamicResult& result) noexcept {
			seen = {code(result.operation.status), label(result.valueStatus), result.hasValue()};
		}));
		port.misdirect(client);
		all.obj("n10", seen.brief());
	}
	{ // N11: a Command the device rejects, a Field it cannot read
		Port port;
		Client client{port.backend, port.clock};
		admitted(client);
		const auto reject = bind(client, cl::Operation::Command, 65540);
		const auto unavailable = bind(client, cl::Operation::FieldRead, 65541);
		const auto value = runtimeData(metadata.schema, 5);
		Obj command, field;
		Record unused;
		CHECK(client.command(reject, value, [&](const dy::DynamicResult& result) noexcept {
			command = outcome(result.operation, label(result.valueStatus), result.hasValue());
		}));
		port.exchange(client, unused);
		CHECK(client.read(unavailable, [&](const dy::DynamicResult& result) noexcept {
			field = outcome(result.operation, label(result.valueStatus), result.hasValue());
		}));
		port.exchange(client, unused);
		all.obj("n11", Obj{}.obj("command", command).obj("field", field));
	}
	{ // N12: a write to a read-only Field is refused when the endpoint is bound
		Port port;
		Client client{port.backend, port.clock};
		admitted(client);
		const auto bound = client.bind(cl::Operation::FieldWrite, 65538);
		all.obj("n12", refusal(bound.status, offered(client)));
	}
	{ // N13: ReadMany and Batch over a backend without the capability
		Port port{false};
		Client client{port.backend, port.clock};
		admitted(client);
		const auto many = rm::bindReadMany(client, port.backend, port.trm, ids);
		const std::array<bt::Endpoint, 1> endpoints{{{cl::Operation::FieldWrite, 65536}}};
		const auto batch = bt::bindBatch(client, port.backend, port.tbm, endpoints);
		const auto manyStatus = many ? rm::readMany(client, many.binding,
		                                            [](const rm::ReadManyResult&) noexcept {
		                                            })
		                                   .status
		                             : many.status;
		const auto value = runtimeData(metadata.schema, 1);
		const std::array<cl::Input, 1> payloads{value};
		std::array<std::byte, 8192> scratch{};
		const auto batchStatus = batch ? bt::batch(client, batch.binding, payloads, scratch,
		                                           [](const bt::BatchResult&) noexcept {
		                                           })
		                                     .status
		                               : batch.status;
		all.obj("n13", Obj{}
		                   .num("readMany", code(manyStatus))
		                   .num("batch", code(batchStatus))
		                   .num("offered", offered(client)));
	}
	return all.json();
}

static Surface dynamicSequence()
{
	native::reset();
	Metadata metadata;
	Port port;
	Surface surface{"cpp-dynamic"};
	dy::DynamicClient<4, 4096, 2048> client{port.backend, port.clock};
	CHECK(client.admit(metadata.schema, cl::Input{native::descriptorBytes}.first(64), 17) ==
	      cl::Status::Ok);
	auto bind = [&](cl::Operation operation, std::uint32_t id = 65536) noexcept {
		const auto bound = client.bind(operation, id);
		CHECK(bound);
		return bound.endpoint;
	};
	const auto write = bind(cl::Operation::FieldWrite), read = bind(cl::Operation::FieldRead);
	const auto command = bind(cl::Operation::Command), service = bind(cl::Operation::Service);
	const auto written = runtimeData(metadata.schema, 1111),
	           configured = runtimeData(metadata.schema, 37);
	const auto echoed = runtimeData(metadata.schema, 99),
	           batchValue = runtimeData(metadata.schema, 888),
	           final = runtimeData(metadata.schema, 55);
	auto submit = [&](unsigned index, const auto& endpoint, cl::Input payload) {
		CHECK(
		    client.submit(endpoint, payload, [&, index](const dy::DynamicResult& result) noexcept {
			    surface.records[index].capture(result.operation, result.hasValue(),
			                                   label(result.valueStatus));
			    if (result.hasValue())
				    CHECK(number(result.value) == (index == 1 ? 1000u : 99u));
			    if (index == 6)
				    CHECK(result.operation.status == cl::Status::Ok &&
				          result.valueStatus == dy::ValueStatus::InvalidPayload);
		    }));
		port.exchange(client, surface.records[index]);
	};
	submit(0, write, written);
	submit(1, read, {});
	submit(2, command, configured);
	submit(3, service, echoed);
	const std::array<std::uint32_t, 2> ids{65537, 65540};
	const auto watch = rm::bindReadMany(client, port.backend, port.trm, ids);
	CHECK(watch);
	CHECK(rm::readMany(client, watch.binding, [&](const rm::ReadManyResult& result) noexcept {
		auto& record = surface.records[4];
		record.capture(result.operation, false, label(result.valueStatus));
		CHECK(result.count == 2 && result.items[0].hasValue() && result.items[1].hasValue());
		const auto counter = result.items[0].value.get<std::uint32_t>();
		CHECK(counter && counter.value == 112);
		const auto flag = result.items[1].value.get<bool>();
		CHECK(flag && flag.value);
		for (unsigned i = 0; i < result.count; ++i) {
			const auto& item = result.items[i];
			record.items.push_back({item.id, 0, static_cast<unsigned>(item.status), 0, 0, false,
			                        false, false, item.hasValue(), label(item.valueStatus)});
		}
		record.hasValue =
		    std::any_of(record.items.begin(), record.items.end(), [](const auto& item) {
			    return item.hasValue;
		    });
	}));
	port.exchange(client, surface.records[4]);
	const std::array<bt::Endpoint, 5> endpoints{{{cl::Operation::FieldWrite, 65536},
	                                             {cl::Operation::FieldRead, 65536},
	                                             {cl::Operation::Command, 65538},
	                                             {cl::Operation::Service, 65539},
	                                             {cl::Operation::Service, 65536}}};
	const auto batch = bt::bindBatch(client, port.backend, port.tbm, endpoints);
	CHECK(batch);
	const std::array<cl::Input, 5> payloads{batchValue, {}, configured, echoed, final};
	std::array<std::byte, 8192> request{};
	auto complete = [&](auto& record, const bt::BatchResult& result) noexcept {
		record.capture(result.operation, false, label(result.valueStatus));
		CHECK(result.count == 5);
		for (unsigned i = 0; i < result.count; ++i) {
			const auto& item = result.items[i];
			record.item(item.id, item.operation, item.hasValue(), label(item.valueStatus));
		}
		record.hasValue =
		    std::any_of(record.items.begin(), record.items.end(), [](const auto& item) {
			    return item.hasValue;
		    });
	};
	CHECK(bt::batch(
	    client, batch.binding, payloads, request, [&](const bt::BatchResult& result) noexcept {
		    complete(surface.records[5], result);
		    CHECK(number(result.items[1].value) == 888 && number(result.items[4].value) == 55);
	    }));
	port.exchange(client, surface.records[5]);
	port.corrupt = 1;
	submit(6, read, {});
	CHECK(bt::batch(client, batch.binding, payloads, request,
	                [&](const bt::BatchResult& result) noexcept {
		                complete(surface.records[7], result);
		                CHECK(result.valueStatus == bt::ValueStatus::Stale);
		                for (const auto& item : surface.records[7].items)
			                CHECK(!item.hasValue);
	                }));
	port.exchange(client, surface.records[7], [&]() noexcept {
		client.invalidate();
	});
	client.close();
	client.process(port.now);
	CHECK(client.drained());
	// A second connection: a write whose reply is lost after the device ran it.
	{
		Port lost;
		dy::DynamicClient<4, 4096, 2048> second{lost.backend, lost.clock};
		CHECK(second.admit(metadata.schema, cl::Input{native::descriptorBytes}.first(64), 17) ==
		      cl::Status::Ok);
		const auto bound = second.bind(cl::Operation::FieldWrite, 65536);
		CHECK(bound);
		const auto value = runtimeData(metadata.schema, 777);
		CHECK(second.submit(bound.endpoint, value, [&](const dy::DynamicResult& result) noexcept {
			CHECK(result.operation.status == cl::Status::OutcomeUnknown);
			surface.records[8].capture(result.operation, result.hasValue(),
			                           label(result.valueStatus));
		}));
		lost.lose(second, surface.records[8]);
		CHECK(second.recoveryRequired());
		second.close();
		second.process(lost.now);
	}
	surface.finish();
	{
		Port rport;
		const auto good = cl::Input{native::descriptorBytes}.first(64);
		std::array<std::byte, 64> wrong{};
		dy::DynamicClient<4, 4096, 2048> a{rport.backend, rport.clock};
		surface.refusals[0] = static_cast<unsigned>(a.admit(metadata.schema, wrong, 17));
		surface.refusals[1] = static_cast<unsigned>(a.admit(metadata.schema, good, 0));
		CHECK(a.admit(metadata.schema, good, 17) == cl::Status::Ok);
		surface.refusals[2] = static_cast<unsigned>(a.admit(metadata.schema, good, 17));
		Port cport;
		dy::DynamicClient<4, 4096, 2048> b{cport.backend, cport.clock};
		b.close();
		surface.refusals[3] = static_cast<unsigned>(b.admit(metadata.schema, good, 17));
	}
	surface.negatives = dynamicNegatives(metadata);
	return surface;
}

static const char* boolean(bool value) noexcept
{
	return value ? "true" : "false";
}

static void facts(std::FILE* out, const auto& value)
{
	std::fprintf(
	    out,
	    "\"operation\":%u,\"status\":%u,\"dispatch\":%u,\"endpointStatus\":%u,"
	    "\"succeeded\":%s,\"accepted\":%s,\"executed\":%s,\"hasValue\":%s,\"valueStatus\":",
	    value.operation, value.status, value.dispatch, value.endpointStatus,
	    boolean(value.succeeded), boolean(value.accepted), boolean(value.executed),
	    boolean(value.hasValue));
	if (value.valueStatus)
		std::fprintf(out, "\"%s\"", value.valueStatus);
	else
		std::fputs("null", out);
}

static void emit(std::FILE* out, const Surface& surface)
{
	std::fprintf(out, "{\"name\":\"%s\",\"records\":[", surface.name);
	for (unsigned i = 0; i < surface.records.size(); ++i) {
		const auto& record = surface.records[i];
		std::fputs(i ? ",{" : "{", out);
		facts(out, record);
		std::fprintf(out, ",\"request\":\"%s\",\"reply\":\"%s\",\"payload\":\"%s\",\"items\":[",
		             record.request.c_str(), record.reply.c_str(), record.payload.c_str());
		for (unsigned n = 0; n < record.items.size(); ++n) {
			const auto& item = record.items[n];
			std::fprintf(out, "%s{\"id\":%u,", n ? "," : "", item.id);
			if (item.operation)
				facts(out, item);
			else
				std::fprintf(out, "\"status\":%u,\"hasValue\":%s,\"valueStatus\":\"%s\"",
				             item.status, boolean(item.hasValue), item.valueStatus);
			std::fputc('}', out);
		}
		std::fputs("]}", out);
	}
	std::fprintf(
	    out,
	    "],\"state\":{\"number\":%u,\"reads\":%u,\"writes\":%u,\"commands\":%u,\"services\":%u,\"trace\":[",
	    surface.number, surface.reads, surface.writes, surface.commands, surface.services);
	for (unsigned i = 0; i < surface.count; ++i) {
		const auto& event = surface.trace[i];
		std::fprintf(out, "%s[%u,%u,%u,%u]", i ? "," : "", event.operation, event.group,
		             event.index, event.number);
	}
	std::fprintf(out, "]},\"refusals\":[%u,%u,%u,%u],\"negatives\":%s}", surface.refusals[0],
	             surface.refusals[1], surface.refusals[2], surface.refusals[3],
	             surface.negatives.c_str());
}

int main(int argc, char** argv)
{
	if (argc != 2)
		return 2;
	const auto first = staticSequence(), second = dynamicSequence();
	for (unsigned i = 0; i < first.records.size(); ++i) {
		CHECK(first.records[i].request == second.records[i].request);
		CHECK(first.records[i].reply == second.records[i].reply);
	}
	CHECK(first.count == second.count && first.number == second.number);
	for (unsigned i = 0; i < first.count; ++i)
		CHECK(first.trace[i] == second.trace[i]);
	auto* output = std::fopen(argv[1], "wb");
	if (!output)
		return 3;
	std::fputs("{\"surfaces\":[", output);
	emit(output, first);
	std::fputc(',', output);
	emit(output, second);
	std::fputs("]}\n", output);
	if (std::fclose(output) != 0)
		return 3;
	std::printf("SDK native conformance checks=%u failures=0\n", checks);
	return 0;
}
