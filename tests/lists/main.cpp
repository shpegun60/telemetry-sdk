// The list of device-pushed values: the wire, what the device takes and what it refuses, its
// pushes, and the SDK's own host class against a real DeviceServer. MIT.
#include <integration/encoded/ListSubscriber.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <resource/protocol/Packets.hpp>
#include <telemetry/Telemetry.hpp>

#include <array>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <utility>
#include <vector>

namespace {
namespace ts = telemetry;
namespace tcp = telemetry::integration::tcp;
namespace encoded = telemetry::integration::encoded;
namespace lists = telemetry::protocol::encoded::lists;
namespace sw = telemetry::protocol::encoded::subscribe;
namespace rc = resource::protocol::client;
using Bytes = std::vector<std::byte>;
using Input = std::span<const std::byte>;
using lists::Item;
using Two = std::array<std::uint16_t, 2>;
using Three = std::array<std::uint32_t, 3>;

unsigned checks = 0, failures = 0;

void check(bool good, int line, const char* what)
{
	++checks;
	if (good)
		return;
	++failures;
	std::printf("main.cpp:%d: %s\n", line, what);
}

#define CHECK(good, what) check(bool(good), __LINE__, what)

// ---- The device ----
struct Point {
	std::uint8_t Kind;
	float X, Y;
	std::array<std::uint16_t, 3> Raw;
};

float speed = 1.5f;
std::uint8_t mode = 3;
unsigned pointReads = 0;
std::array<std::uint32_t, 1024> wave{};
ts::FunctionSlot<std::uint32_t() noexcept> sensor;

Point point() noexcept
{
	// Another one at each reading, so that parts of one reading show.
	const auto n = float(++pointReads);
	return {
	    std::uint8_t(pointReads),
	    n,
	    n + 0.5f,
	    {std::uint16_t(pointReads), std::uint16_t(pointReads + 1), std::uint16_t(pointReads + 2)}};
}

constexpr ts::Model model{ts::group(
    "m", ts::field("Speed", std::cref(speed)), ts::field("Mode", std::cref(mode)),
    ts::field<&point>("Point"), ts::field("Wave", std::cref(wave)), ts::field("Sensor", sensor))};
constexpr std::uint32_t speedField = 0, modeField = 1, pointField = 2, waveField = 3,
                        sensorField = 4;
constexpr std::uint32_t pointBytes = 1 + 4 + 4 + 6;
constexpr resource::FileIndex sessionFile = 1, listFile = 4;

template<tcp::DeviceServerOptions options>
struct Device {
	tcp::DeviceServer<model, options> server{};
	std::uint32_t now = 1000;

	Device()
	{
		server.accept();
	}

	// One request, and the answer to it; pushes on the way go to `pushed`.
	Bytes ask(Input packet)
	{
		(void)server.receiveFrame(packet);
		for (;;) {
			const auto out = server.outgoing(now);
			if (out.empty())
				return {};
			const Bytes bytes(out.begin(), out.end());
			server.sent();
			if (!sw::isPush(bytes))
				return bytes;
			pushed.push_back(bytes);
		}
	}

	bool write(resource::FileIndex file, std::size_t cursor, Input content, bool final)
	{
		Bytes packet(content.size() + 32);
		const auto built = rc::makeWrite(packet, file, cursor, content, final);
		const auto answer = ask(Input(packet).first(built.written));
		const auto reply = rc::parseWrite(answer, content.size());
		return reply && reply.response.status == resource::Status::Ok;
	}

	bool session(std::uint32_t number)
	{
		std::array<std::byte, 4> bytes{};
		lists::store<std::uint32_t>(bytes, 0, number);
		return write(sessionFile, 0, bytes, true);
	}

	// The push that goes out after so many milliseconds, if one does.
	Bytes after(std::uint32_t milliseconds)
	{
		now += milliseconds;
		const auto out = server.outgoing(now);
		const Bytes bytes(out.begin(), out.end());
		if (!out.empty())
			server.sent();
		return bytes;
	}

	std::vector<Bytes> pushed;
};

Bytes image(const lists::Settings& settings, std::span<const Item> items)
{
	Bytes bytes(lists::listBytes(items.size()));
	auto wanted = settings;
	wanted.items = static_cast<std::uint16_t>(items.size());
	lists::writePiece(bytes, wanted, items, 0);
	return bytes;
}

template<class T>
T at(Input bytes)
{
	T value{};
	if (bytes.size() == sizeof value)
		std::memcpy(&value, bytes.data(), sizeof value);
	return value;
}

const lists::Settings each{0, lists::Mode::Every, 0, 100, 0, 5000};

// ---- The wire ----
void wire()
{
	constexpr lists::Capability offered{2, 3, 300, 10, 500, 60000, 2048, 496, 4096};
	std::array<std::byte, lists::capabilityBytes> bytes{};
	lists::writeCapability(bytes, offered);
	lists::Capability read{};
	CHECK(lists::readCapability(bytes, read) && read.lists == 2 && read.modes == 3 &&
	          read.maxItems == 300 && read.minPeriodMs == 10 && read.minLeaseMs == 500 &&
	          read.maxLeaseMs == 60000 && read.pushBytes == 2048 && read.pieceBytes == 496 &&
	          read.partBytes == 4096,
	      "a capability there and back");
	CHECK(!lists::readCapability(Input(bytes).first(27), read), "a capability cut short");
	CHECK(!sw::parseCapability(bytes), "a host from before lists does not take it for its own");
	std::array<std::byte, sw::capabilityBytes> old{};
	(void)sw::writeCapability(old, {32, 10, 500, 60000, 546, 3});
	CHECK(!lists::readCapability(old, read), "nor the other way round");
	// A device made later: modes and bytes that this host does not know are passed over, and it
	// keeps nothing of them.
	std::array<std::byte, lists::capabilityBytes + 8> later{};
	std::ranges::copy(bytes, later.begin());
	later[5] |= std::byte{0xfc};
	later[lists::capabilityBytes] = std::byte{9};
	read = {};
	std::array<std::byte, lists::capabilityBytes> kept{};
	const bool taken = lists::readCapability(later, read);
	lists::writeCapability(kept, read);
	CHECK(taken && kept == bytes, "what is not known in an offer is passed over");

	// The CRC is the usual one, of zip and Ethernet.
	constexpr std::array<std::byte, 9> digits{std::byte{'1'}, std::byte{'2'}, std::byte{'3'},
	                                          std::byte{'4'}, std::byte{'5'}, std::byte{'6'},
	                                          std::byte{'7'}, std::byte{'8'}, std::byte{'9'}};
	static_assert(~lists::crc32(~0u, digits) == 0xcbf43926u);
	CHECK(true, "the CRC-32");

	// In pieces as in one.
	std::vector<Item> items;
	for (std::uint32_t i = 0; i < 40; ++i)
		items.push_back({i, i * 3, i + 1});
	const auto whole = image(each, items);
	for (const std::size_t room : {20u, 31u, 32u, 100u, 1000u}) {
		Bytes joined;
		bool aligned = true;
		for (std::size_t cursor = 0; cursor < whole.size() && aligned;) {
			const auto length = lists::pieceOf(items.size(), cursor, room < 32 ? 32 : room);
			Bytes piece(length);
			auto wanted = each;
			wanted.items = 40;
			lists::writePiece(piece, wanted, items, cursor);
			joined.insert(joined.end(), piece.begin(), piece.end());
			cursor += length;
			aligned = length != 0 && (cursor - lists::listHeaderBytes) % lists::itemBytes == 0;
		}
		CHECK(aligned && joined == whole, "a list in pieces");
	}
	const auto held = lists::hold(7, 0, items);
	CHECK(held.list == lists::crc32(lists::beginList(7, 0), Input(whole).subspan(20)),
	      "both sides reckon the same of a list");
}

// ---- What the device takes ----
void taken()
{
	Device<{.pushFields = 8, .pushBytes = 200, .partOfModel = true, .partBytes = 4096}> device;
	auto& push = device.server.push();
	const std::array whole{Item{speedField, 0, 4}, Item{modeField, 0, 1}};
	CHECK(!device.write(listFile, 0, image(each, whole), true) && !push.active(),
	      "a list without a session");
	CHECK(device.session(7), "the session");
	CHECK(device.write(listFile, 0, image(each, whole), true) && push.active(), "a list");
	CHECK(push.crc() == lists::hold(7, 0, whole).crc(), "its name");

	const auto refused = [&](const lists::Settings& settings, std::vector<Item> items) {
		const bool good = device.write(listFile, 0, image(settings, items), true);
		const bool active = push.active();
		(void)device.write(listFile, 0, image(each, whole), true);
		return !good && !active;
	};
	CHECK(refused(each, {{speedField, 0, 0}}), "an item of no bytes");
	CHECK(refused(each, {{speedField, 0, 5}}), "more bytes than the Field has");
	CHECK(refused(each, {{speedField, 1, 3}}) && refused(each, {{speedField, 0, 2}}),
	      "a part of a number");
	CHECK(refused(each, {{99, 0, 4}}), "a Field that is not there");
	CHECK(refused(each, {{pointField, 1, 5}}) && refused(each, {{pointField, 0, 2}}) &&
	          refused(each, {{pointField, 9, 3}}),
	      "a part that ends within a member");
	CHECK(refused(each, {{waveField, 4096, 4}}) && refused(each, {{waveField, 0xfffffffc, 8}}) &&
	          refused(each, {{waveField, 0x10000, 4}}),
	      "a part behind the end");
	CHECK(refused(each, {{waveField, 0, 200}}), "more than a push holds");

	// The settings are judged first, and a list that runs is not touched by them.
	const auto stays = [&](lists::Settings settings, std::vector<Item> items) {
		return !device.write(listFile, 0, image(settings, items), true) && push.active() &&
		       push.crc() == lists::hold(7, 0, whole).crc();
	};
	auto other = each;
	other.periodMs = 9;
	CHECK(stays(other, {{speedField, 0, 4}}), "a period under the device's");
	other = each;
	other.leaseMs = 60001;
	CHECK(stays(other, {{speedField, 0, 4}}), "a lease over the device's");
	other = each;
	other.number = 1;
	CHECK(stays(other, {{speedField, 0, 4}}), "a second list");
	other = each;
	other.mode = lists::Mode::Changed;
	other.heartbeatMs = 50;
	CHECK(stays(other, {{speedField, 0, 4}}), "a heartbeat shorter than the period");
	CHECK(stays(each, std::vector<Item>(9, {speedField, 0, 4})), "more items than it has room for");

	// Pieces.
	const std::array three{Item{speedField, 0, 4}, Item{modeField, 0, 1}, Item{pointField, 1, 4}};
	const auto list = image(each, three);
	const auto piece = [&](std::size_t from, std::size_t to, bool final) {
		return device.write(listFile, from, Input(list).subspan(from, to - from), final);
	};
	CHECK(piece(0, 32, false) && !push.active() && piece(32, 44, false) && !push.active() &&
	          piece(44, 56, true) && push.active(),
	      "three pieces");
	CHECK(piece(0, 20, false) && piece(20, 56, true) && push.active(), "the head alone first");
	CHECK(piece(0, 32, false) && piece(32, 44, false) && piece(32, 44, false) &&
	          piece(44, 56, true) && piece(44, 56, true) && push.active(),
	      "a piece and the last one once more, for their answers were lost");
	CHECK(push.crc() == lists::hold(7, 0, three).crc(), "and it is the same list");
	CHECK(!device.write(listFile, 44, image(each, whole), true), "another last one");
	CHECK(push.active(), "changes nothing");
	CHECK(piece(0, 32, false) && !piece(44, 56, true) && !piece(32, 50, false) &&
	          !piece(31, 43, false) && piece(32, 44, false),
	      "a gap, a part of an item, a piece beside its place");
	// Within the head: 8 and whole items behind it is where the next piece would begin.
	CHECK(!device.write(listFile, 8, Bytes(36), false) &&
	          !device.write(listFile, 1, Bytes(12), false),
	      "a piece that begins within the head");
	CHECK(!piece(44, 56, false) || !push.active(), "the last one that does not say so");
	CHECK(piece(0, 32, false) && !device.write(listFile, 32, Bytes(48), true) && !push.active(),
	      "more items than were said");

	// The lease, and the end.
	CHECK(piece(0, 56, true), "the list again");
	(void)device.after(0);
	std::array<std::byte, lists::renewalBytes> again{};
	lists::writeRenewal(again, 0, push.crc());
	(void)device.after(4000);
	CHECK(device.write(listFile, 0, again, true), "its lease again");
	(void)device.after(4000);
	CHECK(push.active(), "lasts from then on");
	lists::writeRenewal(again, 0, push.crc() ^ 1);
	CHECK(!device.write(listFile, 0, again, true), "the lease of another list");
	(void)device.after(5000);
	CHECK(!push.active(), "over when nobody renews it");
	lists::writeRenewal(again, 0, push.crc());
	CHECK(!device.write(listFile, 0, again, true), "and is not to be renewed");
	CHECK(piece(0, 56, true) && device.write(listFile, 0, image({}, {}), true) && !push.active(),
	      "the end");
	CHECK(piece(0, 56, true) && device.session(8) && !push.active(),
	      "the next session has no list");
}

// ---- Its pushes ----
void pushes()
{
	Device<{.pushFields = 8, .pushBytes = 200, .partOfModel = true, .partBytes = 4096}> device;
	CHECK(device.session(7), "the session");
	for (std::uint32_t i = 0; i < wave.size(); ++i)
		wave[i] = i * 11;
	sensor.bind([]() noexcept {
		return std::uint32_t{77};
	});
	const std::vector<Item> items{{speedField, 0, 4},   {pointField, 1, 4},
	                              {pointField, 5, 4},   {pointField, 11, 4},
	                              {waveField, 4092, 4}, {waveField, 800, 12},
	                              {sensorField, 0, 4},  {pointField, 0, pointBytes}};
	const auto held = lists::hold(7, 0, items);
	CHECK(device.write(listFile, 0, image(each, items), true), "parts of a struct and an array");
	const auto frame = device.after(0);
	const auto push = lists::readPush(frame, held);
	CHECK(push && push.sequence == 1 && push.deviceMs == device.now && push.form == 0 &&
	          frame.size() == lists::pushHeaderBytes + held.valueBytes,
	      "the first push, at once, whole and without a word about states");
	std::map<std::size_t, Bytes> values;
	for (const auto item : lists::PushItems(push, held))
		values[item.index] = {item.bytes.begin(), item.bytes.end()};
	const auto x = at<float>(values[1]);
	CHECK(values.size() == 8 && at<float>(values[0]) == 1.5f, "every item");
	CHECK(at<float>(values[2]) == x + 0.5f &&
	          at<Two>(values[3]) == Two({std::uint16_t(x + 1), std::uint16_t(x + 2)}),
	      "parts that stand together are of one reading");
	CHECK(at<std::uint32_t>(values[4]) == 1023 * 11 &&
	          at<Three>(values[5]) == Three({200 * 11, 201 * 11, 202 * 11}),
	      "elements of an array larger than any reply");

	// Only what proves to be of this list is taken.
	CHECK(lists::readPush(frame, lists::hold(8, 0, items)).taken == lists::Taken::OtherSession,
	      "another session's");
	auto moved = items;
	std::swap(moved[0], moved[6]);
	CHECK(lists::readPush(frame, lists::hold(7, 0, moved)).taken == lists::Taken::Stamp,
	      "another list of the same length");
	bool any = false;
	for (std::size_t i = 0; i < frame.size(); ++i)
		for (const int bit : {0, 3, 7}) {
			auto damaged = frame;
			damaged[i] ^= std::byte(1 << bit);
			any = any || lists::readPush(damaged, held);
		}
	CHECK(!any, "one bit changed anywhere");

	// A Field behind which there is nobody.
	sensor.reset();
	const auto later = device.after(100); // a push borrows its frame
	const auto without = lists::readPush(later, held);
	CHECK(without && without.form == lists::withStates, "states come when one is not well");
	std::size_t unavailable = 0;
	bool zeros = true;
	for (const auto item : lists::PushItems(without, held))
		if (item.state != lists::State::Ok) {
			unavailable += item.index == 6 && item.state == lists::State::Unavailable;
			zeros = zeros && at<std::uint32_t>(item.bytes) == 0;
		}
	CHECK(unavailable == 1 && zeros, "and say which, with zeros in its place");
	CHECK(device.after(50).empty() && !device.after(50).empty(), "each period, and not before");

	// Busy for a while.
	(void)device.server.outgoing(device.now += 100, false);
	(void)device.server.outgoing(device.now += 40, false);
	CHECK(lists::readPush(device.after(0), held).sequence == without.sequence + 2,
	      "one that was due waits and is the next");
	(void)device.server.outgoing(device.now += 350, false);
	CHECK(lists::readPush(device.after(0), held).sequence == without.sequence + 5,
	      "whole periods that the line was busy are counted");
}

void onlyWhatChanged()
{
	Device<{.pushFields = 20, .pushBytes = 300, .partOfModel = true}> device;
	CHECK(device.session(7), "the session");
	sensor.bind([]() noexcept {
		return std::uint32_t{5};
	});
	std::vector<Item> items{{speedField, 0, 4}, {modeField, 0, 1}, {sensorField, 0, 4}};
	const auto held = lists::hold(7, 0, items);
	lists::Settings changed{0, lists::Mode::Changed, 0, 100, 1000, 60000};
	CHECK(device.write(listFile, 0, image(changed, items), true), "only what changed");
	auto push = lists::readPush(device.after(0), held);
	CHECK(push && push.there == 3 && push.form == 0, "first all of it");
	CHECK(device.after(100).empty() && device.after(100).empty(), "nothing, and nothing is sent");
	mode = 4;
	auto frame = device.after(100);
	push = lists::readPush(frame, held);
	CHECK(push && push.there == 1 && push.form == lists::withPresence &&
	          (*lists::PushItems(push, held).begin()).index == 1 &&
	          (*lists::PushItems(push, held).begin()).bytes[0] == std::byte{4} &&
	          frame.size() == lists::pushHeaderBytes + 1 + 1,
	      "one of them");
	sensor.reset();
	frame = device.after(100);
	push = lists::readPush(frame, held);
	CHECK(push && push.there == 1 && push.form == (lists::withPresence | lists::withStates) &&
	          (*lists::PushItems(push, held).begin()).state == lists::State::Unavailable,
	      "a state is news, too");
	CHECK(device.after(500).empty(), "still, until");
	push = lists::readPush(device.after(100), held);
	CHECK(push && push.there == 3 && push.form == lists::withStates,
	      "a heartbeat's time after the last that had all of it all comes again");
	// Also where another value changes all the time: what was lost is right again after it.
	std::uint8_t shown = 0;
	unsigned wrongFor = 0;
	for (unsigned i = 0; i < 20; ++i) {
		speed = float(i);
		mode = i < 5 ? 4 : 5;
		const auto next = device.after(100);
		push = lists::readPush(next, held);
		if (i != 5)
			for (const auto item : lists::PushItems(push, held))
				if (item.index == 1)
					shown = std::to_integer<std::uint8_t>(item.bytes[0]);
		wrongFor += i >= 5 && shown != 5;
	}
	CHECK(shown == 5 && wrongFor > 1 && wrongFor <= 10, "a value whose push was lost");
	speed = 1.5f;
	mode = 4;

	// One item alone never says that it is there.
	const std::vector<Item> one{{speedField, 0, 4}};
	const auto alone = lists::hold(7, 0, one);
	CHECK(device.write(listFile, 0, image(changed, one), true) &&
	          lists::readPush(device.after(0), alone).form == 0 && device.after(100).empty(),
	      "a single one");
	speed = 2.5f;
	frame = device.after(100);
	CHECK(lists::readPush(frame, alone).there == 1 && frame.size() == lists::pushHeaderBytes + 4,
	      "a single one that changed");
	speed = 1.5f;
}

// A buffer that held one Field with the form before holds it with this one.
void smallest()
{
	Device<{.rxBytes = 42, .txBytes = 46, .pushFields = 2, .pushBytes = 46, .partOfModel = true}>
	    device;
	CHECK(device.server.fault() == tcp::DeviceServerFault::None && device.session(7),
	      "the smallest device");
	lists::Settings changed{0, lists::Mode::Changed, 0, 100, 1000, 60000};
	const std::vector<Item> one{{speedField, 0, 4}};
	const auto list = image(changed, one);
	CHECK(device.write(listFile, 0, Input(list).first(20), false) &&
	          device.write(listFile, 20, Input(list).subspan(20), true) &&
	          lists::readPush(device.after(0), lists::hold(7, 0, one)),
	      "one number in 46 bytes");
	CHECK(device.server.push().capability().partBytes == 46, "parts of what a reply holds");
}

// ---- The SDK's host class ----
template<class Subscriber, class Server>
bool settle(Subscriber& subscriber, Server& device)
{
	for (int i = 0; i < 100; ++i) {
		const auto packet = subscriber.due(device.now);
		if (packet.empty())
			return subscriber.agreed();
		const Bytes copy(packet.begin(), packet.end());
		subscriber.sent(device.now);
		const auto reply = rc::parseWrite(
		    device.ask(copy), copy.size() - resource::protocol::wire::writeRequestHeaderSize);
		if (reply && reply.response.status == resource::Status::Ok)
			subscriber.accepted();
		else
			subscriber.refused();
	}
	return false;
}

void subscriber()
{
	Device<{
	    .rxBytes = 80, .pushFields = 40, .pushBytes = 300, .partOfModel = true, .partBytes = 4096}>
	    device;
	CHECK(device.session(7), "the session");
	const auto offered = device.server.push().capability();
	CHECK(offered.pieceBytes == 64, "a piece is what one request holds");
	encoded::BasicListSubscriber<64> host;
	std::vector<Item> items;
	for (std::uint32_t i = 0; i < 30; ++i)
		items.push_back({waveField, i * 8, 4});
	auto second = each;
	second.number = 1;
	auto two = offered;
	two.lists = 2;
	CHECK(!host.start(second, items, 7, listFile, two), "the second list of a later device");
	CHECK(!host.start(each, items, 0, listFile, offered) &&
	          !host.start(each, {}, 7, listFile, offered) &&
	          !host.start(each, std::vector<Item>(41, {speedField, 0, 4}), 7, listFile, offered) &&
	          !host.start(each, std::vector<Item>(30, {waveField, 0, 12}), 7, listFile, offered) &&
	          !host.running(),
	      "no session, no items, too many, more than a push holds");
	CHECK(host.start(each, items, 7, listFile, offered) && host.running() && !host.agreed(),
	      "a list of thirty");
	CHECK(settle(host, device) && device.server.push().crc() == host.held().crc(),
	      "in seven pieces, and both hold the same");
	auto event = host.onPush(device.after(100));
	CHECK(event.status == encoded::PushStatus::Ok && event.missed == 0 && event.push.there == 30,
	      "its push");
	const auto frame = device.after(100);
	(void)device.after(100);
	event = host.onPush(device.after(100));
	CHECK(event.status == encoded::PushStatus::Ok && event.missed == 2, "two that were lost");
	CHECK(host.onPush(frame).status == encoded::PushStatus::Stale, "one of them, late");
	CHECK(host.due(device.now).empty(), "nothing to say");

	// The lease at its half, in twelve bytes.
	device.now += 2500;
	const auto renewal = host.due(device.now);
	CHECK(renewal.size() == resource::protocol::wire::writeRequestHeaderSize + lists::renewalBytes,
	      "the lease again is short");
	CHECK(settle(host, device), "and taken");

	// The device forgets the list: the renewal is refused, and it is written again by itself.
	CHECK(device.write(listFile, 0, image({}, {}), true) && !device.server.push().active(),
	      "a program of its own ends it");
	device.now += 2500;
	CHECK(settle(host, device) && device.server.push().active() &&
	          host.onPush(device.after(100)).status == encoded::PushStatus::Ok,
	      "a list that the device has forgotten");

	// The device has another list than this side believes.
	std::swap(items[0], items[1]);
	CHECK(device.write(listFile, 0, Input(image(each, items)).first(56), false), "another's list");
	for (std::size_t cursor = 56; cursor < lists::listBytes(items.size());) {
		const auto length = lists::pieceOf(items.size(), cursor, 64);
		(void)device.write(listFile, cursor, Input(image(each, items)).subspan(cursor, length),
		                   cursor + length == lists::listBytes(items.size()));
		cursor += length;
	}
	CHECK(device.server.push().active() && device.server.push().crc() != host.held().crc(),
	      "is there in its place");
	unsigned shown = 0;
	for (int i = 0; i < 3; ++i)
		shown += host.onPush(device.after(100)).status == encoded::PushStatus::Ok;
	CHECK(shown == 0 && !host.agreed() && settle(host, device) &&
	          host.onPush(device.after(100)).status == encoded::PushStatus::Ok,
	      "nothing of it is shown, and after three pushes the list is written again");

	// Two damaged ones between good ones are two that were lost.
	auto damaged = device.after(100);
	damaged[60] ^= std::byte{1};
	CHECK(host.onPush(damaged).status == encoded::PushStatus::Malformed &&
	          host.onPush(device.after(100)).missed == 1 && host.agreed(),
	      "one that was damaged");

	// The device begins anew and gets its old session again: it counts from 1, and is believed.
	for (int i = 0; i < 20; ++i)
		(void)host.onPush(device.after(100));
	const auto ofBefore = device.after(100);
	Device<{
	    .rxBytes = 80, .pushFields = 40, .pushBytes = 300, .partOfModel = true, .partBytes = 4096}>
	    again;
	again.now = device.now + 2500;
	CHECK(again.session(7) && settle(host, again), "a restart under the same session");
	// One of before that comes only now, as it can where a line keeps no order: it is taken, the next
	// are old beside it, and after three of them the list is written again.
	unsigned old = host.onPush(ofBefore).status == encoded::PushStatus::Ok;
	for (int i = 0; i < 3; ++i)
		old += host.onPush(again.after(100)).status == encoded::PushStatus::Stale;
	CHECK(old == 4 && !host.agreed() && settle(host, again), "a push of before, out of its order");
	event = host.onPush(again.after(100));
	CHECK(event.status == encoded::PushStatus::Ok && event.push.sequence == 4 &&
	          event.missed == 0 && host.onPush(again.after(100)).status == encoded::PushStatus::Ok,
	      "the device that began anew is believed");
	CHECK(settle(host, device), "and back");

	host.stop();
	CHECK(!host.running() && !settle(host, device) && !device.server.push().active(), "the end");
	CHECK(host.onPush(frame).status == encoded::PushStatus::NotOurs, "after it nothing is taken");

	// What the device refuses stays refused.
	CHECK(host.start(each, std::array{Item{99, 0, 4}}, 7, listFile, offered) &&
	          !settle(host, device) && !host.running() && host.due(device.now).empty(),
	      "a list that the device does not take");
}

// A client's queue, as submitDue() sees it: it gives a request to the device at once, and the
// answer when it is told to, or never.
template<class Server>
struct Queue {
	Server& device;
	bool answersAtOnce = true, refuses = false;
	unsigned submitted = 0;
	std::function<void()> waiting = {};

	struct Result {
		Bytes payload;
		bool answered = true;

		bool succeeded() const
		{
			return answered;
		}
	};

	template<class F>
	bool submitResource(Input packet, std::uint32_t, F&& callback, std::uint32_t)
	{
		if (refuses)
			return false;
		++submitted;
		auto answer = [callback, result = Result{device.ask(packet)}] {
			callback(result);
		};
		if (answersAtOnce)
			answer();
		else
			waiting = std::move(answer);
		return true;
	}

	void answer()
	{
		std::exchange(waiting, {})();
	}
};

// What a device made later may say in a push. A state without a name here is of that one value.
// A flag without one may have moved them all: that push is not read, and as it proves to be of this
// list, the list is not written again for it.
void madeLater()
{
	const std::vector<Item> items{{speedField, 0, 4}, {modeField, 0, 1}, {sensorField, 0, 4}};
	const auto held = lists::hold(7, 0, items);
	std::uint32_t sequence = 0;
	const auto pushOf = [&](std::uint8_t form) {
		Bytes frame(lists::pushHeaderBytes + 1 + 9);
		for (std::size_t i = lists::pushHeaderBytes; i < frame.size(); ++i)
			frame[i] = std::byte(i);
		frame[lists::pushHeaderBytes] = std::byte{0b001100};
		lists::sealPush(frame, 7, 0, held.list, ++sequence, 0, form);
		return frame;
	};
	encoded::BasicListSubscriber<4> host;
	CHECK(host.start(each, items, 7, listFile, {1, 1, 4, 10, 500, 60000, 100, 64, 0}) &&
	          !host.due(0).empty(),
	      "a list of three");
	host.sent(0);
	host.accepted();
	const auto frame = pushOf(lists::withStates);
	const auto event = host.onPush(frame);
	std::vector<unsigned> states;
	std::vector<std::size_t> begins;
	for (const auto item : lists::PushItems(event.push, host.held())) {
		states.push_back(unsigned(item.state));
		begins.push_back(std::size_t(item.bytes.data() - frame.data()));
	}
	const std::vector<unsigned> known{0, 3, 0};
	const std::vector<std::size_t> places{42, 46, 47};
	CHECK(event.status == encoded::PushStatus::Ok && states == known && begins == places,
	      "one value with a state that has no name, and the two beside it");
	unsigned unread = 0;
	for (const std::uint8_t form : {4, 8, 5, 12, 4, 4, 4})
		unread += host.onPush(pushOf(form)).status == encoded::PushStatus::Malformed;
	CHECK(unread == 7 && host.agreed() && host.due(1).empty(), "flags that have no name");
	CHECK(host.onPush(pushOf(lists::withStates)).missed == 7, "and the next that is known");
}

void queues()
{
	Device<{.rxBytes = 80, .pushFields = 40, .pushBytes = 300, .partOfModel = true}> device;
	CHECK(device.session(7), "the session");
	const auto offered = device.server.push().capability();
	encoded::BasicListSubscriber<8> host;
	// As a static client names them: the Fields of the Model that both sides have.
	const std::array items{
	    Item{ts::idOf<model, "m/Speed">(), 0, 4}, Item{ts::idOf<model, "m/Mode">(), 0, 1},
	    Item{ts::idOf<model, "m/Point">(), 9, 6}, Item{ts::idOf<model, "m/Sensor">(), 0, 4}};
	const auto turn = [&](auto& queue, unsigned times) {
		unsigned sent = 0;
		for (unsigned i = 0; i < times; ++i)
			sent += encoded::submitDue(host, queue, device.now);
		return sent;
	};
	Queue<decltype(device)> queue{device};
	CHECK(host.start(each, items, 7, listFile, offered) && turn(queue, 5) == 2 && host.agreed(),
	      "two pieces through a queue that answers at once, and no more");
	queue.refuses = true;
	device.now += 2500;
	CHECK(turn(queue, 2) == 0 && host.pending(), "a queue that is full leaves the lease due");
	queue.refuses = false;
	CHECK(turn(queue, 3) == 1 && host.agreed(), "until it takes it");

	// One that answers later: never a second write before, and no answer is taken for another's.
	queue.answersAtOnce = false;
	device.now += 2500;
	CHECK(turn(queue, 3) == 1, "one write at a time");
	host.stop();
	CHECK(!host.running() && turn(queue, 1) == 0, "the stop waits for it");
	queue.answer();
	CHECK(turn(queue, 2) == 1 && !device.server.push().active(), "and goes then");
	CHECK(host.start(each, items, 7, listFile, offered) && turn(queue, 1) == 0,
	      "a list begun before the stop is answered waits, too");
	queue.answer();
	CHECK(turn(queue, 2) == 1 && !host.agreed(), "its first piece");
	queue.answer();
	CHECK(turn(queue, 2) == 1, "its second");
	queue.answer();
	CHECK(host.agreed() && device.server.push().active() &&
	          host.onPush(device.after(100)).status == encoded::PushStatus::Ok,
	      "and it runs");
	device.now += 2500;
	CHECK(turn(queue, 1) == 1, "its lease");
	host.drop();
	auto late = std::exchange(queue.waiting, {});
	CHECK(!host.running() && turn(queue, 2) == 0 && !host.pending(), "the end on this side alone");
	// A list begun then is not hit by what comes of the write before, good or bad.
	CHECK(host.start(each, items, 7, listFile, offered) && turn(queue, 1) == 1, "a list after it");
	late();
	CHECK(host.running() && turn(queue, 1) == 0, "waits for its own answer");
	queue.answer();
	CHECK(turn(queue, 1) == 1, "and goes on with it");
}
} // namespace

int main()
{
	wire();
	taken();
	pushes();
	onlyWhatChanged();
	smallest();
	subscriber();
	madeLater();
	queues();
	std::printf("Lists: %u checks, %u failures\n", checks, failures);
	return failures != 0;
}
