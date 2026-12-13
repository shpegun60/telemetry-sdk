/*
 * @file Plain.cpp
 * @brief A Field written from a plain value: every scalar, an enum, the refusals.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * ROADMAP A7 (D2 of the client's CLIENT_SYMMETRY.md). client.write(binding,
 * value, callback) and handle.write(value, callback) encode a number, a bool
 * or an enum's integer as the Field's own scalar. Each write goes over the
 * Encoded wire into a native Model, which must hold exactly the value written.
 * A value that does not fit - out of range, a fraction or NaN for an integer,
 * a bool for a number, a number for a bool - and a struct Field are refused
 * with InvalidArgument, and nothing is queued.
 */
#include "Fixture.hpp"

#include <cmath>
#include <limits>

namespace {
using namespace dynamic_fixture;

enum class Mode : std::int8_t {
	Off = -1,
	Idle = 0,
	Run = 2
};

template<class T>
struct Cell {
	T value{};
	unsigned writes = 0;

	T read() noexcept
	{
		return value;
	}

	telemetry::WriteResult write(const T& next) noexcept
	{
		++writes;
		value = next;
		return telemetry::WriteResult::Applied;
	}
};

Cell<bool> flag;
Cell<std::uint8_t> u8;
Cell<std::int8_t> s8;
Cell<std::uint16_t> u16;
Cell<std::int16_t> s16;
Cell<std::uint32_t> u32;
Cell<std::int32_t> s32;
Cell<std::uint64_t> u64;
Cell<std::int64_t> s64;
Cell<float> f32;
Cell<double> f64;
Cell<Mode> mode;
Cell<Config> config;

constexpr telemetry::Model plainModel{telemetry::group(
    "plain", telemetry::field<&Cell<bool>::read, &Cell<bool>::write>("Flag", flag),
    telemetry::field<&Cell<std::uint8_t>::read, &Cell<std::uint8_t>::write>("U8", u8),
    telemetry::field<&Cell<std::int8_t>::read, &Cell<std::int8_t>::write>("S8", s8),
    telemetry::field<&Cell<std::uint16_t>::read, &Cell<std::uint16_t>::write>("U16", u16),
    telemetry::field<&Cell<std::int16_t>::read, &Cell<std::int16_t>::write>("S16", s16),
    telemetry::field<&Cell<std::uint32_t>::read, &Cell<std::uint32_t>::write>("U32", u32),
    telemetry::field<&Cell<std::int32_t>::read, &Cell<std::int32_t>::write>("S32", s32),
    telemetry::field<&Cell<std::uint64_t>::read, &Cell<std::uint64_t>::write>("U64", u64),
    telemetry::field<&Cell<std::int64_t>::read, &Cell<std::int64_t>::write>("S64", s64),
    telemetry::field<&Cell<float>::read, &Cell<float>::write>("F32", f32),
    telemetry::field<&Cell<double>::read, &Cell<double>::write>("F64", f64),
    telemetry::field<&Cell<Mode>::read, &Cell<Mode>::write>("Mode", mode),
    telemetry::field<&Cell<Config>::read, &Cell<Config>::write>("Config", config))};
constexpr telemetry::descriptor::Descriptor plainDescriptor{plainModel};
constexpr auto plainBytes = telemetry::descriptor::packDescriptor<plainDescriptor>();

struct Harness {
	std::array<rt::RuntimeType, 64> types{};
	std::array<rt::RuntimeMember, 16> members{};
	std::array<rt::RuntimeEnumEntry, 8> enums{};
	std::array<rt::RuntimeCatalog, 8> catalogs{};
	std::array<rt::RuntimeEndpoint, 32> endpoints{};
	rt::RuntimeSchemaWorkspace metadata{types, members, enums, catalogs, endpoints};
	rt::RuntimeSchema schema{};
	std::uint32_t now = 0;
	cl::Clock clock{this, +[](void* context) noexcept {
		                return static_cast<Harness*>(context)->now;
	                }};
	std::array<std::byte, 1024> tx{}, rx{}, port{}, reply{}, scratch{};
	telemetry::Workspace workspace{scratch};
	en::EncodedBackend backend{tx, rx, clock};
	dy::DynamicClient<8, 4096> client{backend, clock};

	Harness() noexcept
	{
		const auto parsed = rt::RuntimeSchema::parse(plainBytes, metadata);
		CHECK(parsed);
		schema = parsed.schema;
		CHECK(client.admit(schema, cl::Input{plainBytes}.first(64), 21) == cl::Status::Ok);
	}

	dy::EndpointBinding bound(std::string_view path,
	                          cl::Operation operation = cl::Operation::FieldWrite) noexcept
	{
		const auto* endpoint = schema.findEndpoint(path);
		CHECK(endpoint);
		const auto result = client.bind(operation, endpoint->id);
		CHECK(result);
		return result.endpoint;
	}

	void pump() noexcept
	{
		for (unsigned i = 0; i < 8 && client.pending(); ++i) {
			auto packet = client.nextPacket();
			CHECK(packet && packet.bytes.size() <= port.size());
			std::copy(packet.bytes.begin(), packet.bytes.end(), port.begin());
			packet.bytes = cl::Input{port}.first(packet.bytes.size());
			CHECK(client.prepareHandoff(packet.session, packet.requestId));
			CHECK(client.onSendAccepted(packet.session, packet.requestId));
			const auto r = en::dispatchEncoded(plainModel.view(), workspace, packet.session,
			                                   packet.bytes, reply);
			CHECK(r.status == en::EncodedDispatchStatus::Ok);
			CHECK(client.onReply(cl::Input{reply}.first(r.written), packet.session,
			                     packet.requestId));
			client.process(now);
		}
		CHECK(client.pending() == 0);
	}

	// The write's submission status, or its completion's once it is accepted.
	template<class T>
	cl::Status write(std::string_view path, T value) noexcept
	{
		bool done = false;
		auto status = cl::Status::Busy;
		const auto submitted =
		    client.write(bound(path), value, [&](const dy::DynamicResult& r) noexcept {
			    done = true;
			    status = r.operation.status;
		    });
		if (submitted.status != cl::Status::Ok) {
			CHECK(client.pending() == 0);
			return submitted.status;
		}
		pump();
		CHECK(done);
		return status;
	}
};

unsigned modelWrites() noexcept
{
	return flag.writes + u8.writes + s8.writes + u16.writes + s16.writes + u32.writes + s32.writes +
	       u64.writes + s64.writes + f32.writes + f64.writes + mode.writes + config.writes;
}
} // namespace

int main()
{
	Harness h;
	constexpr auto ok = cl::Status::Ok;
	constexpr auto refused = cl::Status::InvalidArgument;
	// Every scalar, from the value a caller has: the Model holds it exactly.
	CHECK(h.write("plain/Flag", true) == ok && flag.value);
	CHECK(h.write("plain/U8", 200) == ok && u8.value == 200);
	CHECK(h.write("plain/S8", -100) == ok && s8.value == -100);
	CHECK(h.write("plain/U16", 65535u) == ok && u16.value == 65535);
	CHECK(h.write("plain/S16", std::int16_t{-32768}) == ok && s16.value == -32768);
	CHECK(h.write("plain/U32", 4000000000u) == ok && u32.value == 4000000000u);
	CHECK(h.write("plain/S32", -7.0) == ok && s32.value == -7); // an integral double
	CHECK(h.write("plain/U64", std::numeric_limits<std::uint64_t>::max()) == ok &&
	      u64.value == std::numeric_limits<std::uint64_t>::max());
	CHECK(h.write("plain/S64", std::numeric_limits<std::int64_t>::min()) == ok &&
	      s64.value == std::numeric_limits<std::int64_t>::min());
	CHECK(h.write("plain/F32", 1.5) == ok && f32.value == 1.5f); // a double, as an F32
	CHECK(h.write("plain/F64", 0.1f) == ok && f64.value == static_cast<double>(0.1f));
	CHECK(h.write("plain/Mode", 2) == ok && mode.value == Mode::Run); // an enum's integer
	CHECK(h.write("plain/Mode", -1) == ok && mode.value == Mode::Off);
	// What does not fit: refused, nothing queued, the Model untouched.
	const auto writes = modelWrites();
	CHECK(h.write("plain/U8", 256) == refused);
	CHECK(h.write("plain/U8", -1) == refused);
	CHECK(h.write("plain/S32", 1.5) == refused);
	CHECK(h.write("plain/S32", std::nan("")) == refused);
	CHECK(h.write("plain/S32", std::numeric_limits<double>::infinity()) == refused);
	CHECK(h.write("plain/U64", 18446744073709551616.0) == refused); // 2^64
	CHECK(h.write("plain/S64", 9223372036854775808.0) == refused);  // 2^63
	CHECK(h.write("plain/U8", true) == refused);
	CHECK(h.write("plain/Flag", 1) == refused);
	CHECK(h.write("plain/Mode", 200) == refused);
	CHECK(h.write("plain/Config", 1) == refused);
	CHECK(modelWrites() == writes);
	// A read binding is not a write's.
	CHECK(h.client
	          .write(h.bound("plain/U8", cl::Operation::FieldRead), 1,
	                 [](const dy::DynamicResult&) noexcept {
	                 })
	          .status == refused);
	// The handle by path writes the same way.
	bool done = false;
	CHECK(h.client.endpoint("plain/F32")
	          .handle
	          .write(2.5f,
	                 [&](const dy::DynamicResult& r) noexcept {
		                 done = r.operation.succeeded();
	                 })
	          .status == ok);
	h.pump();
	CHECK(done && f32.value == 2.5f);
	std::printf("Dynamic plain writes: %u checks, 0 failures\n", checks);
	return 0;
}
