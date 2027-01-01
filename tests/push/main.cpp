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
 * keeping a push until it is free, the sequence showing a whole period missed; the session's
 * end; and today's encoded::parse() still refusing a push. And what it takes to
 * see that no id stands twice in a subscription: comparisons, counted.
 * It prints "Push: N checks, 0 failures".
 */

#include <integration/encoded/Subscriber.hpp>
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

// More Fields than ReadMany's 32: a device that takes 40 in one subscription.
namespace wide {
inline std::uint16_t values[40]{};
inline constexpr char names[40][4] = {"w00", "w01", "w02", "w03", "w04", "w05", "w06", "w07",
                                      "w08", "w09", "w10", "w11", "w12", "w13", "w14", "w15",
                                      "w16", "w17", "w18", "w19", "w20", "w21", "w22", "w23",
                                      "w24", "w25", "w26", "w27", "w28", "w29", "w30", "w31",
                                      "w32", "w33", "w34", "w35", "w36", "w37", "w38", "w39"};

template<std::size_t... I>
constexpr auto fields(std::index_sequence<I...>)
{
	return ts::group("wide", ts::field(names[I], values[I])...);
}

inline constexpr ts::Model model{fields(std::make_index_sequence<40>{})};

// A group's Fields have consecutive ids; the last one checks it.
constexpr std::array<std::uint32_t, 40> idsOf()
{
	std::array<std::uint32_t, 40> ids{};
	for (std::size_t i = 0; i < ids.size(); ++i)
		ids[i] = ts::idOf<model, "wide/w00">() + static_cast<std::uint32_t>(i);
	return ids;
}

static_assert(idsOf()[39] == ts::idOf<model, "wide/w39">());
} // namespace wide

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
	const sw::Subscription value{mode, period, heartbeat, lease};
	const std::vector<std::uint32_t> list(ids);
	std::vector<std::byte> bytes(sw::subscriptionBytes(list.size()));
	const auto written = sw::writeSubscription(bytes, value, list);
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

// The item at index, read the way a host reads them: one after another.
static ts::protocol::encoded::read_many::ItemView nth(const sw::ItemsResult& items,
                                                      std::size_t index)
{
	auto item = items.begin();
	for (std::size_t i = 0; i < index && item != items.end(); ++i)
		++item;
	return item != items.end() ? *item : ts::protocol::encoded::read_many::ItemView{};
}

// A subscription of more Fields than ReadMany's 32, read in its batches and
// carried in one push; the device's limit is its own and the host learns it
// from the capability.
static void wideSubscription()
{
	constexpr auto ids = wide::idsOf();
	for (std::size_t i = 0; i < 40; ++i)
		wide::values[i] = static_cast<std::uint16_t>(1000 + i);
	std::array<std::byte, 64> scratch{};
	ts::Workspace workspace{scratch};
	// The push of 40 Fields of 2 bytes: header, count, 40 records of 8 + 2.
	constexpr std::size_t pushBytes = ts::protocol::encoded::headerBytes + 2 + 40 * 10;
	std::array<std::byte, pushBytes> buffer{};
	en::BasicSubscriptionEndpoint<40> endpoint{wide::model.view(), buffer, workspace};
	auto table = ::resource::filesystem(endpoint.file());
	const auto files = table.view();
	std::array<std::byte, sw::capabilityBytes> image{};
	(void)files.read(0, 0, image);
	const auto capability = sw::parseCapability(image);
	check(endpoint.valid() && capability && capability.capability.maxItems == 40 &&
	          capability.capability.pushBytes == pushBytes,
	      "the capability states the endpoint's own 40 Fields and its push size");

	// The host's half, sized for the device: the write it makes is the device's input.
	en::BasicSubscriber<40> subscriber;
	check(subscriber.start({sw::Mode::Every, 100, 0, 2000}, ids, 7, 0),
	      "a subscriber for 40 takes 40 ids");
	en::Subscriber small;
	check(!small.start({sw::Mode::Every, 100, 0, 2000}, ids, 7, 0),
	      "the default subscriber holds 32 and refuses 40");
	const auto packet = subscriber.due(0);
	const auto body = packet.subspan(::resource::protocol::wire::writeRequestHeaderSize);
	endpoint.bind(7);
	check(files.write(0, 0, body, true).status == ::resource::Status::Ok && endpoint.active() &&
	          endpoint.items().size() == 40,
	      "the device takes a subscription of 40");
	subscriber.sent(0);

	auto frame = endpoint.pump(1000, true);
	auto event = subscriber.onPush(frame);
	bool inOrder = event.status == en::PushStatus::Ok && event.items.count == 40;
	std::size_t index = 0;
	for (const auto item : event.items) {
		inOrder = inOrder && index < 40 && item.id == ids[index] &&
		          valueOf<std::uint16_t>(item) == 1000 + index;
		++index;
	}
	check(inOrder && index == 40 && frame.size() == pushBytes,
	      "one push carries all 40, across ReadMany's batch of 32, in order");

	// Changed over 40: one change below the batch boundary and one above it.
	check(subscriber.start({sw::Mode::Changed, 50, 500, 2000}, ids, 7, 0), "Changed over 40");
	check(files.write(0, 0, subscriber.due(2000).subspan(16), true).status ==
	          ::resource::Status::Ok,
	      "the device takes it");
	subscriber.sent(2000);
	frame = endpoint.pump(3000, true);
	check(subscriber.onPush(frame).items.count == 40, "the first Changed push has all 40");
	wide::values[2] = 7;
	wide::values[35] = 9;
	frame = endpoint.pump(3050, true);
	event = subscriber.onPush(frame);
	check(event.status == en::PushStatus::Ok && event.items.count == 2 &&
	          nth(event.items, 0).id == ids[2] &&
	          valueOf<std::uint16_t>(nth(event.items, 0)) == 7 &&
	          nth(event.items, 1).id == ids[35] && valueOf<std::uint16_t>(nth(event.items, 1)) == 9,
	      "two changes, one each side of the batch boundary, in subscription order");

	// The device's own bounds: a capability of 39, and a push too small for 40.
	std::array<std::byte, 64> scratch2{};
	ts::Workspace workspace2{scratch2};
	std::array<std::byte, pushBytes> buffer2{};
	en::BasicSubscriptionEndpoint<40> fewer{
	    wide::model.view(), buffer2, workspace2, {10, 500, 60000, 39, sw::modeEvery}};
	auto fewerTable = ::resource::filesystem(fewer.file());
	fewer.bind(7);
	const auto writeTo = [](auto& view, std::span<const std::uint32_t> list) {
		const sw::Subscription settings{sw::Mode::Every, 100, 0, 2000};
		std::vector<std::byte> bytes(sw::subscriptionBytes(list.size()));
		(void)sw::writeSubscription(bytes, settings, list);
		return view.write(0, 0, bytes, true).status == ::resource::Status::Ok;
	};
	auto fewerView = fewerTable.view();
	check(!writeTo(fewerView, ids) && writeTo(fewerView, std::span{ids}.first(39)),
	      "a capability of 39 refuses 40 and takes 39");
	en::BasicSubscriptionEndpoint<40> over{
	    wide::model.view(), buffer2, workspace2, {10, 500, 60000, 41, sw::modeEvery}};
	check(!over.valid(), "limits above the endpoint's capacity make no capability");
	std::array<std::byte, 200> tight{};
	en::BasicSubscriptionEndpoint<40> cramped{wide::model.view(), tight, workspace2};
	auto crampedTable = ::resource::filesystem(cramped.file());
	auto crampedView = crampedTable.view();
	cramped.bind(7);
	check(!writeTo(crampedView, ids) && writeTo(crampedView, std::span{ids}.first(16)),
	      "a push buffer too small for 40 refuses them and takes 16");
}

// An id that counts how often it is compared: a time would say another thing on every computer.
struct CountedId {
	std::uint32_t value;
	static inline std::size_t compared = 0;

	friend bool operator==(const CountedId& one, const CountedId& other) noexcept
	{
		++compared;
		return one.value == other.value;
	}

	friend bool operator>(const CountedId& one, const CountedId& other) noexcept
	{
		++compared;
		return one.value > other.value;
	}
};

static void distinctIds()
{
	constexpr sw::Subscription every{sw::Mode::Every, 100, 0, 2000};
	std::size_t compared = 0;
	const auto taken = [&](const std::vector<std::uint32_t>& ids) {
		CountedId::compared = 0;
		const bool counted = sw::detail::wellFormed(every, ids.size(), [&](std::size_t i) noexcept {
			return CountedId{ids[i]};
		});
		compared = CountedId::compared;
		return counted == sw::wellFormed(every, ids) && counted;
	};
	constexpr std::size_t many = 300;
	std::vector<std::uint32_t> growing(many);
	for (std::size_t i = 0; i < many; ++i)
		growing[i] = static_cast<std::uint32_t>(i / 50 << 16 | i % 50);

	check(taken(growing) && compared < many, "ids that grow are compared once each");
	// One that comes too late is looked for among those before it, and no other is.
	auto one = growing;
	one.erase(one.begin());
	one.push_back(growing.front());
	check(taken(one) && compared < 2 * many, "one that is too late");
	// The worst stays what it was, every pair: the highest first, or ids that fall.
	constexpr std::size_t pairs = many * (many - 1) / 2;
	one = growing;
	one.insert(one.begin(), one.back());
	one.pop_back();
	check(taken(one) && compared >= pairs && compared < pairs + many, "the highest at the front");
	const std::vector<std::uint32_t> falling(growing.rbegin(), growing.rend());
	check(taken(falling) && compared >= pairs && compared < pairs + many, "ids that fall");

	// A double is refused wherever it stands, and whichever of the two comes first.
	const auto doubled = [&](std::size_t at, std::size_t of) {
		auto ids = growing;
		ids[at] = ids[of];
		return !taken(ids);
	};
	check(doubled(0, 1) && doubled(1, 0), "a double at the front");
	check(doubled(many / 2, many / 2 - 1) && doubled(many / 2, 0) && doubled(many / 2, many - 1),
	      "a double in the middle");
	check(doubled(many - 1, many - 2) && doubled(many - 1, 0) && doubled(0, many - 1),
	      "a double at the end");
	one = falling;
	one.back() = one.front();
	check(!taken(one), "a double among ids that fall");

	// Every list of five out of five ids is taken or refused as a look at all pairs says.
	bool same = true;
	unsigned distinct = 0;
	for (unsigned all = 0; all < 5 * 5 * 5 * 5 * 5; ++all) {
		std::vector<std::uint32_t> ids;
		for (unsigned rest = all, i = 0; i < 5; ++i, rest /= 5)
			ids.push_back(rest % 5);
		bool apart = true;
		for (std::size_t i = 0; i < ids.size(); ++i)
			for (std::size_t j = 0; j < i; ++j)
				apart = apart && ids[i] != ids[j];
		same = same && taken(ids) == apart;
		distinct += apart;
	}
	check(same && distinct == 120, "every list of five");
}

int main()
{
	distinctIds();
	constexpr auto voltage = ts::idOf<bench::model, "bench/Voltage">();
	constexpr auto count = ts::idOf<bench::model, "bench/Count">();
	constexpr auto mode = ts::idOf<bench::model, "bench/Mode">();
	constexpr auto flag = ts::idOf<bench::model, "bench/Flag">();
	constexpr auto big = ts::idOf<bench::model, "bench/Big">();
	constexpr auto config = ts::idOf<bench::model, "bench/Config">();

	std::array<std::byte, 128> scratch{};
	ts::Workspace workspace{scratch};
	std::array<std::byte, sw::defaultPushBytes> buffer{};
	en::SubscriptionEndpoint endpoint{
	    bench::model.view(),
	    buffer,
	    workspace,
	    {10, 500, 60000, sw::defaultMaxItems, sw::modeEvery | sw::modeChanged}};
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
	          capability.capability.maxItems == sw::defaultMaxItems &&
	          capability.capability.pushBytes == sw::defaultPushBytes &&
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
	          valueOf<float>(nth(items, 0)) == 230.0f && valueOf<std::uint64_t>(nth(items, 4)) == 1,
	      "the first push goes out at once, every Field in subscription order");
	check(sw::isPush(frame) && !ts::protocol::encoded::parse(frame),
	      "today's parse() still refuses a push");
	check(endpoint.pump(now + 50, true).empty(), "nothing before the period");
	bench::count = 5;
	frame = endpoint.pump(now + 100, true);
	push = sw::parsePush(frame);
	items = sw::parseItems(push.push.body, every, sw::Mode::Every);
	check(push && push.push.sequence == 2 && valueOf<std::uint32_t>(nth(items, 1)) == 5,
	      "the next period's push");

	// A busy transmitter: the push waits for it and is made then, of the newest values.
	bench::count = 6;
	check(endpoint.pump(now + 200, false).empty() && endpoint.pump(now + 299, false).empty() &&
	          endpoint.sequence() == 2,
	      "a busy transmitter keeps the push");
	bench::count = 7;
	frame = endpoint.pump(now + 299, true);
	push = sw::parsePush(frame);
	items = sw::parseItems(push.push.body, every, sw::Mode::Every);
	check(push && push.push.sequence == 3 && valueOf<std::uint32_t>(nth(items, 1)) == 7,
	      "it goes out as soon as it can, with the newest value and no gap");
	// Busy for whole periods: one push is missed for each, and none is queued.
	check(endpoint.pump(now + 400, false).empty() && endpoint.pump(now + 650, false).empty() &&
	          endpoint.sequence() == 5,
	      "a push waits for a period and no longer");
	frame = endpoint.pump(now + 660, true);
	push = sw::parsePush(frame);
	check(push && push.push.sequence == 6 && endpoint.pump(now + 661, true).empty(),
	      "one push after the gap, which the sequence shows");

	// The lease: renewed by writing again, gone when not.
	check(write(subscription(sw::Mode::Every, 100, 0, 2000, {voltage, count, mode, flag, big})),
	      "a renewal");
	frame = endpoint.pump(now + 1900, true);
	check(!frame.empty() && sw::parsePush(frame).push.sequence == 7,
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
	check(items && items.count == 1 && nth(items, 0).id == voltage &&
	          valueOf<float>(nth(items, 0)) == 231.5f,
	      "one Field changed: one item");
	frame = endpoint.pump(now + 300, true);
	items = sw::parseItems(sw::parsePush(frame).push.body, watched, sw::Mode::Changed);
	check(items.heartbeat(), "nothing changed for a heartbeat's time: an empty push");
	bench::flag = true;
	const auto sequence = endpoint.sequence();
	check(endpoint.pump(now + 350, false).empty() && endpoint.pump(now + 500, false).empty(),
	      "a change while the transmitter is busy waits");
	frame = endpoint.pump(now + 501, true);
	items = sw::parseItems(sw::parsePush(frame).push.body, watched, sw::Mode::Changed);
	check(items && items.count == 1 && nth(items, 0).id == flag &&
	          sw::parsePush(frame).push.sequence == sequence + 1,
	      "the change is still news once it can go out, and nothing was missed");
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

	wideSubscription();

	std::printf("Push: %d checks, %d failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
