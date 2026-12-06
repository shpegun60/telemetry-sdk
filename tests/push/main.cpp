/*
 * @file main.cpp
 * @brief Device-pushed values, slice 1: subscribe.bin and pushes, device and host back to back.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * A device Model with a SubscriptionEndpoint; the host side writes and reads
 * subscribe.bin through the device's own file table and decodes every push
 * with SubscribeWire's parsePush and parseItems, on one simulated clock:
 * the capability; admission and its refusals (none of which disturbs the
 * subscription held); Every and Changed with their periods and the heartbeat;
 * the lease running out and a renewal keeping it; a busy transmitter
 * skipping a push - coalescing, the sequence showing the gap; the session's
 * end; and today's encoded::parse() still refusing a push.
 * It prints "Push: N checks, 0 failures".
 */

#include <integration/encoded/Subscription.hpp>
#include <telemetry/Telemetry.hpp>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace ts = telemetry;
namespace sw = telemetry::protocol::encoded::subscribe;
namespace en = telemetry::integration::encoded;

namespace bench {
enum class Mode : std::uint8_t {
	Idle,
	Run
};

struct Config {
	std::uint16_t rate;
	bool enabled;
};

inline float voltage = 230.0f;
inline std::uint32_t count = 0;
inline Mode mode = Mode::Idle;
inline bool flag = false;
inline std::uint64_t big = 1;
inline Config config{100, true};

inline constexpr ts::Model model{ts::group(
    "bench", ts::field("Voltage", voltage), ts::field("Count", count), ts::field("Mode", mode),
    ts::field("Flag", flag), ts::field("Big", big), ts::field("Config", config))};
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

static std::vector<std::byte> subscription(sw::Mode mode, std::uint32_t period,
                                           std::uint32_t heartbeat, std::uint32_t lease,
                                           std::initializer_list<std::uint32_t> ids)
{
	sw::Subscription value;
	value.mode = mode;
	value.periodMs = period;
	value.heartbeatMs = heartbeat;
	value.leaseMs = lease;
	for (const auto id : ids)
		value.ids[value.count++] = id;
	std::vector<std::byte> bytes(sw::maxSubscriptionBytes);
	const auto written = sw::writeSubscription(bytes, value);
	bytes.resize(written ? written.written : 0);
	return bytes;
}

// The same bytes by hand, for a field the writer refuses to write.
static std::vector<std::byte> raw(std::uint8_t mode, std::uint32_t period, std::uint32_t heartbeat,
                                  std::uint32_t lease, std::initializer_list<std::uint32_t> ids)
{
	std::vector<std::byte> bytes(sw::subscriptionHeaderBytes + 4 * ids.size());
	const auto put32 = [&](std::size_t at, std::uint32_t v) {
		for (int i = 0; i < 4; ++i)
			bytes[at + i] = std::byte((v >> (8 * i)) & 0xff);
	};
	put32(0, sw::magic);
	bytes[4] = std::byte{1};
	bytes[6] = std::byte{mode};
	put32(8, period);
	put32(12, heartbeat);
	put32(16, lease);
	bytes[20] = std::byte(ids.size());
	std::size_t at = sw::subscriptionHeaderBytes;
	for (const auto id : ids) {
		put32(at, id);
		at += 4;
	}
	return bytes;
}

template<class T>
static T valueOf(const ts::protocol::encoded::read_many::ItemView& item)
{
	T value{};
	if (item.payload.size() == sizeof(T))
		std::memcpy(&value, item.payload.data(), sizeof(T));
	return value;
}

int main()
{
	constexpr auto voltage = ts::idOf<bench::model, "bench/Voltage">();
	constexpr auto count = ts::idOf<bench::model, "bench/Count">();
	constexpr auto mode = ts::idOf<bench::model, "bench/Mode">();
	constexpr auto flag = ts::idOf<bench::model, "bench/Flag">();
	constexpr auto big = ts::idOf<bench::model, "bench/Big">();
	constexpr auto config = ts::idOf<bench::model, "bench/Config">();

	std::array<std::byte, 128> scratch{};
	ts::Workspace workspace{scratch};
	std::array<std::byte, sw::maxPushBytes> buffer{};
	en::SubscriptionEndpoint endpoint{
	    bench::model.view(),
	    buffer,
	    workspace,
	    {10, 500, 60000, sw::maxItems, sw::modeEvery | sw::modeChanged}};
	auto table = ::resource::filesystem(endpoint.file());
	const auto files = table.view();
	const auto write = [&](const std::vector<std::byte>& bytes) {
		return files.write(0, 0, bytes, true).status == ::resource::Status::Ok;
	};
	check(endpoint.valid(), "the limits make a capability");

	// The capability, read back as a host reads it.
	std::array<std::byte, sw::capabilityBytes> image{};
	const auto read = files.read(0, 0, image);
	const auto capability = sw::parseCapability(image);
	check(read.status == ::resource::Status::Ok && capability &&
	          capability.capability.minPeriodMs == 10 &&
	          capability.capability.maxLeaseMs == 60000 &&
	          capability.capability.pushBytes == sw::maxPushBytes &&
	          capability.capability.modes == (sw::modeEvery | sw::modeChanged),
	      "subscribe.bin reads as the capability");

	// No session yet: nothing is accepted.
	check(!write(subscription(sw::Mode::Every, 100, 0, 2000, {voltage})),
	      "no subscription before a session");
	endpoint.bind(7);

	// Refusals, each leaving the endpoint idle.
	check(!write(subscription(sw::Mode::Every, 5, 0, 2000, {voltage})),
	      "a period below the minimum");
	check(!write(subscription(sw::Mode::Every, 100, 0, 100, {voltage})),
	      "a lease below the minimum");
	check(!write(subscription(sw::Mode::Every, 100, 0, 70000, {voltage})),
	      "a lease above the maximum");
	check(!write(subscription(sw::Mode::Every, 100, 0, 2000, {config})), "a struct Field");
	check(!write(subscription(sw::Mode::Every, 100, 0, 2000, {0x00ff0000u})), "an id no Field has");
	check(!write(raw(1, 100, 0, 2000, {voltage, voltage})), "an id twice");
	check(!write(raw(3, 100, 0, 2000, {voltage})), "an unknown mode");
	check(!write(raw(2, 100, 50, 2000, {voltage})), "a heartbeat shorter than the period");
	check(!write(raw(1, 100, 30, 2000, {voltage})), "a heartbeat on Every");
	check(!endpoint.active() && endpoint.pump(0, true).empty(),
	      "a refused subscription pushes nothing");

	// Every: all Fields each period, the sequence 1, 2, 3.
	std::uint32_t now = 1000;
	check(write(subscription(sw::Mode::Every, 100, 0, 2000, {voltage, count, mode, flag, big})),
	      "Every accepted");
	const std::array<std::uint32_t, 5> every{voltage, count, mode, flag, big};
	auto frame = endpoint.pump(now, true);
	auto push = sw::parsePush(frame);
	auto items = sw::parseItems(push.push.body, every, sw::Mode::Every);
	check(push && push.push.session == 7 && push.push.sequence == 1 && items && items.count == 5 &&
	          valueOf<float>(items.items[0]) == 230.0f &&
	          valueOf<std::uint64_t>(items.items[4]) == 1,
	      "the first push goes out at once, every Field in subscription order");
	check(sw::isPush(frame) && !ts::protocol::encoded::parse(frame),
	      "today's parse() still refuses a push");
	check(endpoint.pump(now + 50, true).empty(), "nothing before the period");
	bench::count = 5;
	frame = endpoint.pump(now + 100, true);
	push = sw::parsePush(frame);
	items = sw::parseItems(push.push.body, every, sw::Mode::Every);
	check(push && push.push.sequence == 2 && valueOf<std::uint32_t>(items.items[1]) == 5,
	      "the next period's push");

	// A busy transmitter: the push is skipped, not queued; the next one is newer.
	bench::count = 6;
	check(endpoint.pump(now + 200, false).empty() && endpoint.sequence() == 3,
	      "a busy transmitter skips the push");
	bench::count = 7;
	frame = endpoint.pump(now + 300, true);
	push = sw::parsePush(frame);
	items = sw::parseItems(push.push.body, every, sw::Mode::Every);
	check(push && push.push.sequence == 4 && valueOf<std::uint32_t>(items.items[1]) == 7,
	      "the next push carries the newest value; the gap in the sequence shows the skip");

	// The lease: renewed by writing again, gone when not.
	check(write(subscription(sw::Mode::Every, 100, 0, 2000, {voltage, count, mode, flag, big})),
	      "a renewal");
	frame = endpoint.pump(now + 1900, true);
	check(!frame.empty() && sw::parsePush(frame).push.sequence == 5,
	      "the renewal keeps the schedule and the sequence");
	check(!endpoint.pump(now + 3800, true).empty(), "still within the renewed lease");
	check(endpoint.pump(now + 3900, true).empty() && !endpoint.active(),
	      "the lease runs out without a renewal");

	// Changed: only what changed; a heartbeat when nothing did.
	now = 10000;
	const std::array<std::uint32_t, 3> watched{voltage, count, flag};
	check(write(subscription(sw::Mode::Changed, 50, 200, 5000, {voltage, count, flag})),
	      "Changed accepted");
	frame = endpoint.pump(now, true);
	items = sw::parseItems(sw::parsePush(frame).push.body, watched, sw::Mode::Changed);
	check(items && items.count == 3, "the first Changed push carries everything");
	check(endpoint.pump(now + 50, true).empty(), "nothing changed, no heartbeat due: nothing");
	bench::voltage = 231.5f;
	frame = endpoint.pump(now + 100, true);
	items = sw::parseItems(sw::parsePush(frame).push.body, watched, sw::Mode::Changed);
	check(items && items.count == 1 && items.items[0].id == voltage &&
	          valueOf<float>(items.items[0]) == 231.5f,
	      "one Field changed: one item");
	frame = endpoint.pump(now + 300, true);
	items = sw::parseItems(sw::parsePush(frame).push.body, watched, sw::Mode::Changed);
	check(items.heartbeat(), "nothing changed for a heartbeat's time: an empty push");
	bench::flag = true;
	check(endpoint.pump(now + 350, false).empty(),
	      "a change while the transmitter is busy is skipped");
	frame = endpoint.pump(now + 400, true);
	items = sw::parseItems(sw::parsePush(frame).push.body, watched, sw::Mode::Changed);
	check(items && items.count == 1 && items.items[0].id == flag,
	      "the skipped change is still news on the next push");
	check(!sw::parseItems(sw::parsePush(frame).push.body, std::array<std::uint32_t, 1>{voltage},
	                      sw::Mode::Changed),
	      "an item outside the subscription is refused by the host");

	// Mode Off ends it; a new session ends it too.
	check(write(subscription(sw::Mode::Off, 0, 0, 0, {})) && !endpoint.active(),
	      "mode Off ends the subscription");
	check(write(subscription(sw::Mode::Every, 100, 0, 2000, {voltage})) && endpoint.active(),
	      "subscribed again");
	endpoint.bind(8);
	check(!endpoint.active() && endpoint.pump(now + 1000, true).empty(),
	      "another session ends the subscription");

	std::printf("Push: %d checks, %d failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
