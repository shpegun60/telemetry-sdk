/*
 * @file Watch.cpp
 * @brief Device-pushed values by path: a watch's Fields from their paths, each push decoded.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * BasicWatchPaths against the RuntimeSchema of a device's own descriptor,
 * with the device's SubscriptionEndpoint and the host's Subscriber back to
 * back on one simulated clock: the paths a program cannot watch, each refused
 * by its position (misspelt, a Command, a struct, a part of a Field, a Field
 * twice, an empty list, more than the watch holds) with the words
 * describePath() gives; Every decoded into every Field's value by the
 * position of its path, in the paths' order, not the Model's; Changed
 * carrying only what changed, still named by its path; a heartbeat with no
 * values; and a Field whose bytes do not fit the schema's type marked
 * InvalidPayload while the rest of the push decodes.
 * It prints "Watch: N checks, 0 failures".
 */

#include <integration/read_many/Watch.hpp>
#include <integration/encoded/Subscriber.hpp>
#include <integration/encoded/Subscription.hpp>
#include <telemetry/Telemetry.hpp>
#include <telemetry/descriptor/Descriptor.hpp>

#include <array>
#include <cstdint>
#include <cstdio>
#include <string_view>

namespace ts = telemetry;
namespace rt = telemetry::runtime;
namespace sw = telemetry::protocol::encoded::subscribe;
namespace en = telemetry::integration::encoded;
namespace dy = telemetry::integration::dynamic;
namespace rm = telemetry::integration::read_many;

namespace bench {
enum class Mode : std::uint8_t {
	Idle,
	Run
};

struct Config {
	std::uint16_t rate;
	bool enabled;
};

inline float voltage = 230.5f;
inline std::uint32_t count = 7;
inline Mode mode = Mode::Run;
inline bool flag = false;
inline std::uint64_t big = 0x1122334455667788ull;
inline Config config{100, true};

inline void reset() noexcept
{}

inline constexpr ts::Model model{ts::group("bench", ts::field("Voltage", voltage),
                                           ts::field("Count", count), ts::field("Mode", mode),
                                           ts::field("Flag", flag), ts::field("Big", big),
                                           ts::field("Config", config)),
                                 ts::group("actions", ts::command<&reset>("Reset"))};
inline constexpr ts::descriptor::Descriptor descriptor{model};
inline constexpr auto packed = ts::descriptor::packDescriptor<descriptor>();
} // namespace bench

// The same paths with Count two bytes wide: a host whose schema disagrees
// with what the device pushes.
namespace narrow {
inline float voltage = 0;
inline std::uint16_t count = 0;
inline bench::Mode mode = bench::Mode::Idle;
inline bool flag = false;
inline std::uint64_t big = 0;
inline bench::Config config{};

inline constexpr ts::Model model{ts::group("bench", ts::field("Voltage", voltage),
                                           ts::field("Count", count), ts::field("Mode", mode),
                                           ts::field("Flag", flag), ts::field("Big", big),
                                           ts::field("Config", config)),
                                 ts::group("actions", ts::command<&bench::reset>("Reset"))};
inline constexpr ts::descriptor::Descriptor descriptor{model};
inline constexpr auto packed = ts::descriptor::packDescriptor<descriptor>();
} // namespace narrow

namespace {
unsigned checks = 0, failures = 0;

void check(bool condition, const char* what)
{
	++checks;
	if (!condition) {
		++failures;
		std::printf("FAIL %u: %s\n", checks, what);
	}
}

// A RuntimeSchema over a packed descriptor, as a host admits one.
struct Schema {
	std::array<rt::RuntimeType, 32> types{};
	std::array<rt::RuntimeMember, 8> members{};
	std::array<rt::RuntimeEnumEntry, 4> enums{};
	std::array<rt::RuntimeCatalog, 8> catalogs{};
	std::array<rt::RuntimeEndpoint, 16> endpoints{};
	rt::RuntimeSchemaWorkspace workspace{types, members, enums, catalogs, endpoints};
	rt::RuntimeSchema schema;

	explicit Schema(std::span<const std::byte> bytes)
	{
		const auto parsed = rt::RuntimeSchema::parse(bytes, workspace);
		check(bool(parsed), "the descriptor parses into a schema");
		schema = parsed.schema;
	}
};

template<std::size_t N>
using Paths = std::array<std::string_view, N>;

std::string_view described(dy::PathStatus status, std::string_view path, std::string_view kind,
                           std::array<char, 256>& out)
{
	const auto size = dy::describePath(status, path, kind, "watch", out);
	return {out.data(), size < out.size() ? size : out.size()};
}

// The device and the host's Subscriber on one clock, the subscription
// written through the device's own subscribe.bin.
struct Link {
	std::array<std::byte, 128> scratch{};
	ts::Workspace workspace{scratch};
	std::array<std::byte, sw::defaultPushBytes> buffer{};
	en::SubscriptionEndpoint endpoint{
	    bench::model.view(),
	    buffer,
	    workspace,
	    {10, 500, 60000, sw::defaultMaxItems, sw::modeEvery | sw::modeChanged}};
	decltype(::resource::filesystem(endpoint.file())) table =
	    ::resource::filesystem(endpoint.file());
	en::Subscriber subscriber;

	Link()
	{
		endpoint.bind(7);
	}

	bool start(const sw::Subscription& wanted, std::span<const std::uint32_t> ids,
	           std::uint32_t now)
	{
		if (!subscriber.start(wanted, ids, 7, 0))
			return false;
		const auto packet = subscriber.due(now);
		const auto body = packet.subspan(::resource::protocol::wire::writeRequestHeaderSize);
		if (table.view().write(0, 0, body, true).status != ::resource::Status::Ok)
			return false;
		subscriber.sent(now);
		return true;
	}

	en::PushEvent pump(std::uint32_t now)
	{
		return subscriber.onPush(endpoint.pump(now, true));
	}
};

void refusals(const rt::RuntimeSchema& schema)
{
	std::array<char, 256> text{};
	rm::WatchPaths paths;

	auto result = paths.resolve(schema, Paths<2>{"bench/Voltage", "bench/Voltag"});
	check(result.status == dy::PathStatus::NoEndpoint && result.index == 1 && paths.ids().empty(),
	      "a misspelt path is refused by its position, and no id is kept");
	check(described(result.status, "bench/Voltag", "Field", text) ==
	          "No endpoint at path \"bench/Voltag\"",
	      "with the words every client uses");

	result = paths.resolve(schema, Paths<1>{"actions/Reset"});
	check(result.status == dy::PathStatus::WrongKind && result.index == 0, "a Command is refused");
	check(described(result.status, "actions/Reset", "Command", text) ==
	          "\"actions/Reset\" is a Command: watch() takes a Field",
	      "and named as a Command");

	result = paths.resolve(schema, Paths<2>{"bench/Count", "bench/Config"});
	check(result.status == dy::PathStatus::NotPushable && result.index == 1,
	      "a struct Field is refused: a device pushes scalars");
	check(
	    described(result.status, "bench/Config", "Field", text) ==
	        "\"bench/Config\" is not pushed: watch() takes a whole Field of a number, a bool or an enum",
	    "in words that say what is taken");

	result = paths.resolve(schema, Paths<1>{"bench/Config.rate"});
	check(result.status == dy::PathStatus::NotPushable && result.index == 0,
	      "a part of a Field is refused, even a scalar one: a push carries whole Fields");

	result = paths.resolve(schema, Paths<1>{"bench/Config.speed"});
	check(result.status == dy::PathStatus::NoMember && result.index == 0,
	      "a member that does not exist is NoMember");

	result = paths.resolve(schema, Paths<3>{"bench/Flag", "bench/Count", "bench/Flag"});
	check(result.status == dy::PathStatus::Repeated && result.index == 2,
	      "a Field named twice is refused at its second path");

	result = paths.resolve(schema, std::span<const std::string_view>{});
	check(result.status == dy::PathStatus::NoEndpoint && result.index == 0,
	      "an empty list is refused");

	rm::BasicWatchPaths<2> two;
	result = two.resolve(schema, Paths<3>{"bench/Voltage", "bench/Count", "bench/Flag"});
	check(result.status == dy::PathStatus::TooMany && result.index == 3,
	      "more paths than the watch holds are refused as a list");

	check(paths.resolve(rt::RuntimeSchema{}, Paths<1>{"bench/Count"}).status ==
	          dy::PathStatus::NotAdmitted,
	      "no schema, nothing resolves");
}

void every(const rt::RuntimeSchema& schema)
{
	// The paths in an order of the program's own, not the Model's.
	const Paths<5> wanted{"bench/Big", "bench/Mode", "bench/Voltage", "bench/Flag", "bench/Count"};
	rm::WatchPaths paths;
	check(bool(paths.resolve(schema, wanted)) && paths.ids().size() == 5 &&
	          paths.ids()[0] == ts::idOf<bench::model, "bench/Big">() &&
	          paths.ids()[4] == ts::idOf<bench::model, "bench/Count">(),
	      "the paths resolve to their Fields' ids, in the paths' order");

	Link link;
	check(link.start({sw::Mode::Every, 100, 0, 2000}, paths.ids(), 0),
	      "the device takes the subscription the ids make");
	auto event = link.pump(100);
	check(event.status == en::PushStatus::Ok, "the first push arrives");
	const auto values = paths.values(schema, event.items, event.missed, event.heartbeat);
	check(values.size() == 5 && !values.heartbeat && values.missed == 0,
	      "Every holds every Field of the watch");
	std::size_t seen = 0;
	bool right = true;
	for (const auto& item : values) {
		right = right && item.index == seen && item.id == paths.ids()[seen] && item.hasValue();
		++seen;
	}
	check(right && seen == 5, "each value carries the position of its path");

	auto it = values.begin();
	const auto bigValue = (*it).value.get<std::uint64_t>();
	++it;
	const auto modeName = (*it).value.enumName();
	++it;
	const auto voltageValue = (*it).value.get<float>();
	++it;
	const auto flagValue = (*it).value.get<bool>();
	++it;
	const auto countValue = (*it).value.get<std::uint32_t>();
	check(bigValue && bigValue.value == 0x1122334455667788ull, "a u64 decodes");
	check(modeName && modeName.value.known && modeName.value.name == "Run",
	      "an enum decodes to its name");
	check(voltageValue && voltageValue.value == 230.5f, "an f32 decodes");
	check(flagValue && !flagValue.value, "a bool decodes");
	check(countValue && countValue.value == 7, "a u32 decodes");

	bench::count = 8;
	event = link.pump(200);
	const auto next = paths.values(schema, event.items, event.missed, event.heartbeat);
	std::uint32_t latest = 0;
	for (const auto& item : next)
		if (item.index == 4)
			latest = item.value.get<std::uint32_t>().value;
	check(latest == 8, "the next push carries the new value at its path");
	bench::count = 7;
}

void changed(const rt::RuntimeSchema& schema)
{
	const Paths<3> wanted{"bench/Flag", "bench/Count", "bench/Voltage"};
	rm::WatchPaths paths;
	check(bool(paths.resolve(schema, wanted)), "three paths for Changed");
	Link link;
	check(link.start({sw::Mode::Changed, 50, 200, 5000}, paths.ids(), 0), "Changed is taken");
	auto event = link.pump(50);
	check(paths.values(schema, event.items).size() == 3, "the first Changed push has everything");

	bench::voltage = 231.0f;
	event = link.pump(100);
	auto values = paths.values(schema, event.items, event.missed, event.heartbeat);
	check(values.size() == 1, "then only what changed");
	const auto only = *values.begin();
	check(only.index == 2 && only.value.get<float>().value == 231.0f,
	      "named by the position of its path, the last of three");

	bench::flag = true;
	bench::voltage = 232.0f;
	event = link.pump(150);
	values = paths.values(schema, event.items, event.missed, event.heartbeat);
	std::size_t indices[2]{9, 9};
	std::size_t n = 0;
	for (const auto& item : values)
		if (n < 2)
			indices[n++] = item.index;
	check(values.size() == 2 && indices[0] == 0 && indices[1] == 2,
	      "two changes on either side of an unchanged Field keep their positions");

	event = link.pump(400);
	values = paths.values(schema, event.items, event.missed, event.heartbeat);
	check(event.status == en::PushStatus::Ok && values.heartbeat && values.empty() &&
	          values.begin() == values.end(),
	      "a heartbeat holds no values");
	bench::flag = false;
	bench::voltage = 230.5f;
}

void disagreeing(const rt::RuntimeSchema& narrowSchema)
{
	// The host resolved against a schema where Count is two bytes; the device
	// pushes four. That value is marked, the others decode.
	const Paths<2> wanted{"bench/Count", "bench/Voltage"};
	rm::WatchPaths paths;
	check(bool(paths.resolve(narrowSchema, wanted)), "the narrow schema resolves the same paths");
	Link link;
	check(link.start({sw::Mode::Every, 100, 0, 2000}, paths.ids(), 0), "the device takes them");
	const auto event = link.pump(100);
	const auto values = paths.values(narrowSchema, event.items);
	auto it = values.begin();
	const auto countItem = *it;
	++it;
	const auto voltageItem = *it;
	check(countItem.valueStatus == dy::ValueStatus::InvalidPayload && !countItem.hasValue() &&
	          countItem.index == 0,
	      "a Field whose bytes do not fit its type is InvalidPayload");
	check(voltageItem.hasValue() && voltageItem.value.get<float>().value == 230.5f,
	      "and the rest of the push still decodes");
}
} // namespace

int main()
{
	Schema bench{bench::packed};
	Schema narrow{narrow::packed};
	refusals(bench.schema);
	every(bench.schema);
	changed(bench.schema);
	disagreeing(narrow.schema);
	std::printf("Watch: %u checks, %u failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
