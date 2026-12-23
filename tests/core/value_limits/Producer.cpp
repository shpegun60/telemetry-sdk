/*
 * @file Producer.cpp
 * @brief Ranges, units and defaults: the C++ producer's bytes and the C++ decoder's reading.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * A Model whose structs write limits in TypeReflection<T>::limits and whose
 * Fields take range(), unit() and defaultValue(). The program checks what
 * RuntimeSchema::limits() reads back for every path, that the same Model
 * without limits has another fingerprint, and - built with
 * TELEMETRY_VALUE_LIMITS=0 - that nothing reaches the descriptor at all. It
 * writes the descriptor and the limits it read (one line per path) for the
 * JS and Python decoders to agree with, and with --refuse checks that every
 * damaged descriptor given is refused.
 */

#include <telemetry/Telemetry.hpp>
#include <telemetry/descriptor/Descriptor.hpp>
#include <telemetry/runtime/RuntimeSchema.hpp>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace ts = telemetry;
namespace rt = telemetry::runtime;

namespace bench {
enum class Mode : std::uint8_t {
	Idle,
	Run,
	Fault
};

struct Inner {
	std::int16_t trim = -3;
	bool armed = false;
};

struct Config {
	std::uint32_t rateHz = 1000;
	Mode mode = Mode::Run;
	bool enabled = true;
	std::array<float, 3> gains{1.0f, 2.0f, 3.0f};
	double setpoint = 0.5;
	std::uint64_t counter = 7;
	std::int64_t offset = -9;
	Inner inner{};
};

struct Plain {
	std::uint8_t level = 3;
	float scale = 1.0f;
};

struct Request {
	std::uint16_t delayMs = 10;
};

struct Reading {
	float voltage = 0;
	std::array<Inner, 2> phase{};
	std::uint32_t samples = 0;
};

inline Config config{};
inline Plain plain{};
inline float gain = 1.5f;
inline std::array<std::int16_t, 4> taps{};
inline Mode mode = Mode::Idle;
inline bool enabled = false;
inline std::uint64_t big = 0;
inline std::int8_t tiny = 0;
inline unsigned started = 0;

inline ts::CommandResult start(const Request&) noexcept
{
	++started;
	return ts::CommandResult::Executed;
}

inline Reading measure(const Request&) noexcept
{
	return {};
}
} // namespace bench

template<>
struct telemetry::reflection::TypeReflection<bench::Config> {
	static constexpr auto limits = telemetry::memberLimits(
	    telemetry::range("rateHz", 100, 10000u), telemetry::unit("rateHz", "Hz"),
	    telemetry::step("rateHz", 100), telemetry::step("gains", 0.5),
	    telemetry::range("gains", -1.5, 10), telemetry::unit("gains", "V/V"),
	    telemetry::range("setpoint", 0, 1.0), telemetry::unit("setpoint", "°C"),
	    telemetry::range("counter", 0u, std::numeric_limits<std::uint64_t>::max()),
	    telemetry::range("offset", std::numeric_limits<std::int64_t>::min(), 0),
	    telemetry::defaults());
};

template<>
struct telemetry::reflection::TypeReflection<bench::Inner> {
	static constexpr auto limits =
	    telemetry::memberLimits(telemetry::range("trim", -100, 100), telemetry::defaults("trim"));
};

template<>
struct telemetry::reflection::TypeReflection<bench::Request> {
	static constexpr auto limits = telemetry::memberLimits(telemetry::range("delayMs", 1, 5000),
	                                                       telemetry::unit("delayMs", "ms"));
};

template<>
struct telemetry::reflection::TypeReflection<bench::Reading> {
	static constexpr auto limits = telemetry::memberLimits(telemetry::range("voltage", 0, 300),
	                                                       telemetry::unit("voltage", "V"));
};

namespace bench {
inline constexpr ts::Model model{ts::group(
    "bench", ts::field("Config", config), ts::field("Plain", plain),
    ts::field("Gain", gain).range(0, 10).unit("V/V").defaultValue(1).step(0.25),
    ts::field("Taps", taps).range(-512, 511).defaultValue(std::array<std::int16_t, 4>{1, 2, 3, 4}),
    ts::field("Mode", mode).defaultValue(Mode::Run),
    ts::field("Enabled", enabled).defaultValue(true),
    ts::field("Big", big)
        .range(1u, std::numeric_limits<std::uint64_t>::max())
        .unit("counts")
        .step(10u),
    ts::field("Tiny", std::cref(tiny)).unit("dB"), ts::command<&start>("Start"),
    ts::service<&measure>("Measure"))};

// The same Fields without one option: the descriptor's identity covers limits.
inline constexpr ts::Model plainModel{ts::group(
    "bench", ts::field("Config", config), ts::field("Plain", plain), ts::field("Gain", gain),
    ts::field("Taps", taps), ts::field("Mode", mode), ts::field("Enabled", enabled),
    ts::field("Big", big), ts::field("Tiny", std::cref(tiny)), ts::command<&start>("Start"),
    ts::service<&measure>("Measure"))};

inline constexpr ts::descriptor::Descriptor descriptor{model};
inline constexpr ts::descriptor::Descriptor plainDescriptor{plainModel};
inline constexpr auto bytes = ts::descriptor::packDescriptor<descriptor>();
inline constexpr auto plainBytes = ts::descriptor::packDescriptor<plainDescriptor>();
} // namespace bench

static int checks = 0;
static int failures = 0;

static void check(bool condition, const char* what)
{
	++checks;
	if (!condition) {
		++failures;
		std::printf("FAIL %s\n", what);
	}
}

template<class T>
static T read(std::span<const std::byte> bytes)
{
	T value{};
	if (bytes.size() == sizeof(T))
		std::memcpy(&value, bytes.data(), sizeof(T));
	return value;
}

static std::string hex(std::span<const std::byte> bytes)
{
	std::string text;
	char part[3];
	for (const auto b : bytes) {
		std::snprintf(part, sizeof part, "%02x", static_cast<unsigned>(b));
		text += part;
	}
	return text;
}

// One path's limits as a line: path, range bytes, unit, default bytes, step.
static std::string line(std::string_view path, const rt::ValueLimits& limits)
{
	std::string text{path};
	text += " range=" + (limits.hasRange() ? std::to_string(static_cast<int>(limits.number)) + ":" +
	                                             hex(limits.low) + ":" + hex(limits.high)
	                                       : std::string{"-"});
	text += " unit=" + (limits.unit.empty() ? std::string{"-"} : std::string{limits.unit});
	text +=
	    " default=" + (limits.defaultValue.empty() ? std::string{"-"} : hex(limits.defaultValue));
	text += " step=" + (limits.hasStep() ? std::to_string(static_cast<int>(limits.number)) + ":" +
	                                           hex(limits.step)
	                                     : std::string{"-"});
	return text;
}

struct Workspace {
	std::array<rt::RuntimeType, 64> types{};
	std::array<rt::RuntimeMember, 64> members{};
	std::array<rt::RuntimeEnumEntry, 64> enums{};
	std::array<rt::RuntimeCatalog, 16> catalogs{};
	std::array<rt::RuntimeEndpoint, 32> endpoints{};
	rt::RuntimeSchemaWorkspace schema{types, members, enums, catalogs, endpoints};
};

static int refuse(int argc, char** argv)
{
	int refused = 0;
	for (int i = 2; i < argc; ++i) {
		std::vector<std::byte> data;
		if (FILE* in = std::fopen(argv[i], "rb")) {
			int c;
			while ((c = std::fgetc(in)) != EOF)
				data.push_back(static_cast<std::byte>(c));
			std::fclose(in);
		}
		Workspace workspace;
		const auto parsed = rt::RuntimeSchema::parse(data, workspace.schema);
		if (parsed) {
			std::printf("ACCEPTED %s\n", argv[i]);
		} else {
			++refused;
			std::printf("REFUSED %s %d\n", argv[i], static_cast<int>(parsed.error));
		}
	}
	std::printf("Value limits refusals: %d of %d refused\n", refused, argc - 2);
	return refused == argc - 2 ? 0 : 1;
}

#if TELEMETRY_VALUE_LIMITS == 0
// With the switch at 0 the options run their checks and keep nothing: a Model
// with options is the size of the same Model without them.
namespace off_size {
inline float gain = 1.0f;
inline std::array<float, 64> table{};
inline constexpr ts::Model plain{
    ts::group("p", ts::field("Gain", gain), ts::field("Table", table))};
inline constexpr ts::Model withOptions{
    ts::group("p", ts::field("Gain", gain).range(0, 10).unit("V/V").defaultValue(1).step(0.5),
              ts::field("Table", table).range(0, 10).unit("V/V"))};
static_assert(sizeof(withOptions) == sizeof(plain),
              "TELEMETRY_VALUE_LIMITS 0: Field options must keep nothing");
} // namespace off_size
#endif

int main(int argc, char** argv)
{
	if (argc > 1 && std::string_view{argv[1]} == "--refuse")
		return refuse(argc, argv);
	const char* folder = argc > 1 ? argv[1] : ".";

	Workspace workspace;
	const auto parsed = rt::RuntimeSchema::parse(bench::bytes, workspace.schema);
	check(static_cast<bool>(parsed), "the descriptor with limits parses");
	const auto& schema = parsed.schema;
	const auto at = [&](std::string_view path) {
		return schema.limits(path);
	};
	// A Service's reply: no path names it, its type does.
	const auto* service = schema.findService("bench", "Measure");
	const auto reply = [&](std::string_view member) {
		return schema.limits(service ? service->responseTypeId : ts::TypeId{0xffff}, member);
	};

#if TELEMETRY_VALUE_LIMITS
	check(bench::descriptor.fingerprint() != bench::plainDescriptor.fingerprint() &&
	          bench::bytes.size() > bench::plainBytes.size(),
	      "limits are part of the descriptor's bytes and identity");
	const auto rate = at("bench/Config.rateHz").value;
	check(rate.number == ts::ScalarCode::U32 && read<std::uint32_t>(rate.low) == 100 &&
	          read<std::uint32_t>(rate.high) == 10000 && rate.unit == "Hz" &&
	          read<std::uint32_t>(rate.defaultValue) == 1000 &&
	          read<std::uint32_t>(rate.step) == 100,
	      "a struct member: range, unit, default, step");
	const auto mode = at("bench/Config.mode").value;
	check(!mode.hasRange() && !mode.hasStep() && mode.unit.empty() &&
	          mode.defaultValue.size() == 1 && std::to_integer<int>(mode.defaultValue[0]) == 1,
	      "an enum member: a default only");
	const auto enabled = at("bench/Config.enabled").value;
	check(!enabled.hasRange() && enabled.defaultValue.size() == 1 &&
	          std::to_integer<int>(enabled.defaultValue[0]) == 1,
	      "a bool member: a default only");
	const auto gains = at("bench/Config.gains").value;
	check(gains.number == ts::ScalarCode::F32 && read<float>(gains.low) == -1.5f &&
	          read<float>(gains.high) == 10.0f && gains.unit == "V/V" &&
	          gains.defaultValue.size() == 12 && read<float>(gains.step) == 0.5f,
	      "an array member: the range and unit of every element, the whole default");
	const auto gain2 = at("bench/Config.gains[2]").value;
	check(gain2.hasRange() && gain2.unit == "V/V" && read<float>(gain2.defaultValue) == 3.0f &&
	          read<float>(gain2.step) == 0.5f,
	      "an element: the member's range, unit and step, its part of the default");
	const auto setpoint = at("bench/Config.setpoint").value;
	check(setpoint.number == ts::ScalarCode::F64 && read<double>(setpoint.high) == 1.0 &&
	          setpoint.unit == "°C" && read<double>(setpoint.defaultValue) == 0.5,
	      "a double member and a unit beyond ASCII");
	const auto counter = at("bench/Config.counter").value;
	check(read<std::uint64_t>(counter.high) == std::numeric_limits<std::uint64_t>::max() &&
	          read<std::uint64_t>(counter.defaultValue) == 7,
	      "a u64 member up to its largest value");
	const auto offset = at("bench/Config.offset").value;
	check(read<std::int64_t>(offset.low) == std::numeric_limits<std::int64_t>::min() &&
	          read<std::int64_t>(offset.defaultValue) == -9,
	      "an s64 member from its smallest value");
	const auto inner = at("bench/Config.inner").value;
	check(!inner.hasRange() && inner.defaultValue.size() == 3, "a nested struct member's default");
	const auto trim = at("bench/Config.inner.trim").value;
	check(read<std::int16_t>(trim.low) == -100 && read<std::int16_t>(trim.defaultValue) == -3,
	      "a member of a nested struct: its own type's limits");
	check(at("bench/Config.inner.armed").value.empty(),
	      "a member defaults() did not name has no default");
	check(at("bench/Config").value.empty(), "a struct Field has no limits of its own");
	check(at("bench/Plain.level").value.empty() && at("bench/Plain").value.empty(),
	      "a struct without limits");
	const auto gain = at("bench/Gain").value;
	check(read<float>(gain.low) == 0.0f && read<float>(gain.high) == 10.0f && gain.unit == "V/V" &&
	          read<float>(gain.defaultValue) == 1.0f && read<float>(gain.step) == 0.25f,
	      "a Field's own range, unit, default and step");
	const auto taps = at("bench/Taps").value;
	check(taps.number == ts::ScalarCode::S16 && read<std::int16_t>(taps.low) == -512 &&
	          taps.defaultValue.size() == 8,
	      "an array Field");
	check(read<std::int16_t>(at("bench/Taps[3]").value.defaultValue) == 4,
	      "an array Field's element default");
	check(at("bench/Mode").value.defaultValue.size() == 1 &&
	          at("bench/Enabled").value.defaultValue.size() == 1,
	      "enum and bool Fields: defaults");
	const auto big = at("bench/Big").value;
	check(read<std::uint64_t>(big.low) == 1 && big.unit == "counts" && big.defaultValue.empty() &&
	          read<std::uint64_t>(big.step) == 10,
	      "a u64 Field's range and step");
	check(at("bench/Tiny").value.unit == "dB", "a read-only Field's unit");
	const auto delay = at("bench/Start.delayMs").value;
	check(read<std::uint16_t>(delay.high) == 5000 && delay.unit == "ms",
	      "a Command's argument: its request struct");
	check(at("bench/Start").value.empty(), "a Command has no limits of its own");
	const auto voltage = reply("voltage").value;
	check(service && voltage.number == ts::ScalarCode::F32 && read<float>(voltage.low) == 0.0f &&
	          read<float>(voltage.high) == 300.0f && voltage.unit == "V" &&
	          voltage.defaultValue.empty(),
	      "a Service's reply: a member's range and unit, by the reply's type");
	const auto phaseTrim = reply("phase[1].trim").value;
	check(read<std::int16_t>(phaseTrim.low) == -100 &&
	          read<std::int16_t>(phaseTrim.defaultValue) == -3,
	      "a member of an element of the reply: its own type's limits");
	check(at("bench/Measure.delayMs").value.unit == "ms" &&
	          at("bench/Measure.voltage").status == rt::Status::MemberNotFound,
	      "a path still reads the request");
#else
	check(bench::descriptor.fingerprint() == bench::plainDescriptor.fingerprint() &&
	          bench::bytes.size() == bench::plainBytes.size() &&
	          std::memcmp(bench::bytes.data(), bench::plainBytes.data(), bench::bytes.size()) == 0,
	      "TELEMETRY_VALUE_LIMITS=0: the descriptor is the Model's without limits");
	for (const auto* path :
	     {"bench/Config.rateHz", "bench/Gain", "bench/Taps", "bench/Start.delayMs"})
		check(at(path).value.empty(), "TELEMETRY_VALUE_LIMITS=0: nothing to read");
	check(service && reply("voltage") && reply("voltage").value.empty(),
	      "TELEMETRY_VALUE_LIMITS=0: nothing in a reply");
#endif
	check(reply("") && reply("").value.empty() && reply("samples") &&
	          reply("samples").value.empty(),
	      "a type on its own, and a member without limits: empty");
	check(reply("nope").status == rt::Status::MemberNotFound &&
	          reply("phase[2]").status == rt::Status::IndexOutOfRange &&
	          reply("voltage.x").status == rt::Status::TypeMismatch &&
	          schema.limits(ts::TypeId{60000}, "voltage").status == rt::Status::InvalidPath,
	      "a reply's member, element and type that do not exist");
	check(at("bench/Nothing").status == rt::Status::InvalidPath, "a path that names nothing");
	check(at("bench/Config.nope").status == rt::Status::MemberNotFound,
	      "a member that does not exist");
	check(at("bench/Config.gains[3]").status == rt::Status::IndexOutOfRange,
	      "an element past the end");
	check(at("bench/Gain.x").status == rt::Status::TypeMismatch, "a member of a number");

	// The bytes and the reading, for the JS and Python decoders.
	const std::string base = std::string{folder} + "/";
	if (FILE* out = std::fopen((base + "limits.bin").c_str(), "wb")) {
		std::fwrite(bench::bytes.data(), 1, bench::bytes.size(), out);
		std::fclose(out);
	}
	if (FILE* out = std::fopen((base + "limits.txt").c_str(), "wb")) {
		for (const auto* path : {"bench/Config",
		                         "bench/Config.rateHz",
		                         "bench/Config.mode",
		                         "bench/Config.enabled",
		                         "bench/Config.gains",
		                         "bench/Config.gains[0]",
		                         "bench/Config.gains[2]",
		                         "bench/Config.setpoint",
		                         "bench/Config.counter",
		                         "bench/Config.offset",
		                         "bench/Config.inner",
		                         "bench/Config.inner.trim",
		                         "bench/Config.inner.armed",
		                         "bench/Plain",
		                         "bench/Plain.level",
		                         "bench/Gain",
		                         "bench/Taps",
		                         "bench/Taps[3]",
		                         "bench/Mode",
		                         "bench/Enabled",
		                         "bench/Big",
		                         "bench/Tiny",
		                         "bench/Start",
		                         "bench/Start.delayMs"})
			std::fprintf(out, "%s\n", line(path, at(path).value).c_str());
		std::fclose(out);
	}
	if (FILE* out = std::fopen((base + "reply.txt").c_str(), "wb")) {
		for (const auto* member :
		     {"voltage", "phase", "phase[1]", "phase[1].trim", "phase[0].armed", "samples"})
			std::fprintf(out, "%s\n", line(member, reply(member).value).c_str());
		std::fclose(out);
	}
	std::printf("Value limits producer: %d checks, %d failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
