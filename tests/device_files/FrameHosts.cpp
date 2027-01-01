// A frame link (a UART) has no connection to accept, so the DeviceServer tells
// one host from the next by its requests. Here a device pushes values while its
// host lists the files again, and while another host opens the line after one
// that never said goodbye: the list leaves the session alone and quiets the
// pushes for about a second, the write of session.bin starts over. Every
// failure is printed, so a run on another version says what differs. MIT.
#include <integration/tcp/DeviceServer.hpp>
#include <resource/protocol/Packets.hpp>
#include <telemetry/Telemetry.hpp>
#include <wire/SubscribeWire.hpp>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <span>
#include <vector>

namespace tcp = telemetry::integration::tcp;
namespace rc = resource::protocol::client;
namespace ew = telemetry::protocol::encoded;
namespace sw = telemetry::protocol::encoded::subscribe;
using Status = tcp::Status;
using Frame = std::vector<std::byte>;

namespace {
unsigned checks = 0, failures = 0;

void check(bool ok, const char* what, int line)
{
	++checks;
	if (!ok) {
		++failures;
		std::printf("Frame hosts: FAILED at line %d: %s\n", line, what);
	}
}

#define CHECK(what, ...) check(bool(__VA_ARGS__), what, __LINE__)

std::uint32_t value = 42;
constexpr telemetry::Model model{telemetry::group("test", telemetry::field("Value", value))};
constexpr auto valueId = telemetry::idOf<model, "test/Value">();

// A file a host writes in pieces: it keeps what came, from cursor 0 anew.
struct Settings {
	std::array<std::byte, 16> bytes{};
	std::uint32_t used = 0;
	bool whole = false;

	resource::FileSize size() const noexcept
	{
		return used;
	}

	resource::WriteResult write(resource::Cursor cursor, resource::Input piece, bool final) noexcept
	{
		if (cursor == 0)
			used = 0;
		if (cursor != used || piece.size() > bytes.size() - used)
			return {resource::Status::InvalidData, cursor};
		std::copy(piece.begin(), piece.end(), bytes.begin() + used);
		const auto size = static_cast<std::uint32_t>(piece.size());
		used += size;
		whole = final;
		return {resource::Status::Ok, size, used, final};
	}
};

constexpr std::uint32_t period = 50, lease = 60000;
constexpr resource::FileIndex sessionFile = 1, subscribeFile = 4, settingsFile = 5;
using Served = tcp::DeviceServer<model, {.files = 1, .pushFields = 4}>;

struct Device {
	Settings settings;
	Served server{resource::file("/settings.bin", settings)};
	std::uint32_t now = 0;

	// A frame, and its reply when it has one.
	Frame ask(const Frame& frame)
	{
		if (server.receiveFrame(frame).status != Status::Ready)
			return {};
		const auto out = server.outgoing(now);
		if (sw::isPush(out)) {
			CHECK("a reply goes before a push", false);
			server.sent();
			return {};
		}
		Frame reply(out.begin(), out.end());
		server.sent();
		return reply;
	}

	// The pushes that go out in the next milliseconds, their sequences.
	struct Pushes {
		unsigned count = 0;
		std::uint32_t first = 0, last = 0, session = 0, firstAt = 0;
	};

	Pushes run(std::uint32_t milliseconds, bool writable = true)
	{
		Pushes seen;
		for (std::uint32_t end = now + milliseconds; now != end; ++now) {
			const auto out = server.outgoing(now, writable);
			if (out.empty())
				continue;
			const auto parsed = sw::parsePush(out);
			CHECK("only pushes go out unasked", parsed);
			if (seen.count++ == 0) {
				seen.first = parsed.push.sequence;
				seen.firstAt = now;
			}
			seen.last = parsed.push.sequence;
			seen.session = parsed.push.session;
			server.sent();
		}
		return seen;
	}
};

Frame list(resource::Cursor cursor = 0)
{
	Frame frame(resource::protocol::wire::listRequestSize);
	(void)rc::makeList(frame, cursor);
	return frame;
}

Frame stat(resource::FileIndex file)
{
	Frame frame(resource::protocol::wire::statRequestSize);
	(void)rc::makeStat(frame, file);
	return frame;
}

Frame read(resource::FileIndex file)
{
	Frame frame(resource::protocol::wire::readRequestSize);
	(void)rc::makeRead(frame, file, 0);
	return frame;
}

Frame write(resource::FileIndex file, std::span<const std::byte> bytes, resource::Cursor cursor = 0,
            bool final = true)
{
	Frame frame(resource::protocol::wire::writeRequestHeaderSize + bytes.size());
	(void)rc::makeWrite(frame, file, cursor, bytes, final);
	return frame;
}

std::array<std::byte, 4> number(std::uint32_t session)
{
	std::array<std::byte, 4> bytes{};
	for (std::size_t i = 0; i < bytes.size(); ++i)
		bytes[i] = std::byte((session >> (8 * i)) & 0xffu);
	return bytes;
}

Frame session(std::uint32_t number_)
{
	return write(sessionFile, number(number_));
}

Frame watch(std::uint32_t leaseMs = lease)
{
	const std::array<std::uint32_t, 1> ids{valueId};
	std::array<std::byte, sw::subscriptionBytes(1)> bytes{};
	const auto written = sw::writeSubscription(bytes, {sw::Mode::Every, period, 0, leaseMs}, ids);
	CHECK("the subscription is written", written);
	return write(subscribeFile, bytes);
}

Frame fieldRead(std::uint32_t session, std::uint32_t requestId)
{
	Frame frame(ew::headerBytes);
	ew::Header header{};
	header.operation = ew::Operation::FieldRead;
	header.session = session;
	header.requestId = requestId;
	header.endpoint = valueId;
	header.expectedResponseBytes = 4;
	(void)ew::writeHeader(frame, header);
	return frame;
}

bool wrote(const Frame& reply, std::uint32_t bytes)
{
	const auto parsed = rc::parseWrite(reply, bytes);
	return parsed && parsed.response.status == resource::Status::Ok;
}

bool answers(Device& device, std::uint32_t session, std::uint32_t requestId)
{
	const auto reply = device.ask(fieldRead(session, requestId));
	const auto parsed = ew::parse(reply);
	return parsed && parsed.header.reply && parsed.header.session == session &&
	       parsed.header.requestId == requestId && parsed.payload.size() == 4;
}

// A host's opening up to its session, as every SDK host makes it.
bool open(Device& device, std::uint32_t number_)
{
	return !device.ask(list()).empty() && !device.ask(stat(0)).empty() &&
	       !device.ask(read(0)).empty() && wrote(device.ask(session(number_)), 4) &&
	       device.server.session() == number_;
}

// The files read again while the session runs: its requests and its pushes go on.
void refresh()
{
	Device device;
	CHECK("a host opens", open(device, 7) && answers(device, 7, 1));
	CHECK("it subscribes", wrote(device.ask(watch()), sw::subscriptionBytes(1)));
	auto pushes = device.run(500);
	CHECK("ten pushes in 500 ms", pushes.count == 10 && pushes.session == 7);
	const auto before = pushes.last;

	CHECK("the files are listed again", !device.ask(list()).empty());
	CHECK("the session stays", device.server.session() == 7);
	const auto quietFrom = device.now;
	pushes = device.run(3000);
	CHECK("the pushes come back", pushes.count != 0 && pushes.session == 7);
	CHECK("after about a second without a file request",
	      pushes.firstAt - quietFrom >= 1000 && pushes.firstAt - quietFrom < 1000 + 2 * period);
	// The last of those twenty waited, and is the one that comes.
	CHECK("and count the ones they left out", pushes.first == before + 1000 / period);
	CHECK("the session reads on", answers(device, 7, 2));

	// A request of the session says the host is the same: no waiting.
	(void)device.run(10);
	CHECK("listed once more", !device.ask(list()).empty());
	CHECK("no push after it", device.run(200).count == 0);
	CHECK("a read of the session", answers(device, 7, 3));
	CHECK("brings the pushes back at once", device.run(200).count >= 3);
	CHECK("listed a third time", !device.ask(list()).empty());
	CHECK("again no push", device.run(200).count == 0);
	CHECK("the watch renewed", wrote(device.ask(watch()), sw::subscriptionBytes(1)));
	CHECK("does the same", device.run(200).count >= 3);

	// The second runs from the last file request, and only while the line is free.
	CHECK("listed a fourth time", !device.ask(list()).empty());
	CHECK("quiet for 900 ms", device.run(900).count == 0);
	CHECK("another file request", !device.ask(stat(0)).empty());
	CHECK("starts the second again", device.run(900).count == 0);
	CHECK("a line that takes nothing", device.run(2000, false).count == 0);
	CHECK("does not use it up", device.run(900).count == 0);
	CHECK("then the pushes go on", device.run(300).count >= 3 && answers(device, 7, 4));

	// A list from further on is no new host's: nothing pauses.
	(void)device.server.receiveFrame(list(1));
	(void)device.server.outgoing(device.now);
	device.server.sent();
	CHECK("a list from the second file on leaves the pushes alone", device.run(200).count >= 3);
}

// Another host after one that never said goodbye.
void takeOver()
{
	Device device;
	CHECK("the first host opens", open(device, 7) && answers(device, 7, 1));
	CHECK("and subscribes", wrote(device.ask(watch()), sw::subscriptionBytes(1)));
	CHECK("its pushes run", device.run(500).count == 10);
	const std::array piece{std::byte{1}, std::byte{2}};
	CHECK("it writes the first piece of a file",
	      wrote(device.ask(write(settingsFile, piece, 0, false)), 2));

	// The next one meets no push from its list to its session, slow as it is.
	CHECK("the next host lists", !device.ask(list()).empty());
	CHECK("no push before its next request", device.run(400).count == 0);
	CHECK("it reads the descriptor", !device.ask(stat(0)).empty());
	CHECK("no push meanwhile", device.run(400).count == 0);
	CHECK("in two requests", !device.ask(read(0)).empty());
	CHECK("no push at all", device.run(400).count == 0);
	CHECK("the first session still stands", device.server.session() == 7);
	CHECK("it writes a session of its own", wrote(device.ask(session(9)), 4));
	CHECK("which is the device's now", device.server.session() == 9);
	CHECK("the subscription of the first is gone", device.run(3000).count == 0);

	CHECK("a request of the first host is refused",
	      device.server.receiveFrame(fieldRead(7, 2)).status == Status::Invalid &&
	          device.server.outgoing(device.now).empty() && !device.server.closed());
	CHECK("the new one reads, its ids from 1", answers(device, 9, 1));
	CHECK("it subscribes", wrote(device.ask(watch()), sw::subscriptionBytes(1)));
	const auto pushes = device.run(500);
	CHECK("and gets pushes of its session", pushes.count == 10 && pushes.session == 9);
	const std::array whole{std::byte{3}, std::byte{4}, std::byte{5}};
	CHECK("a file the first left half written is written from the start",
	      wrote(device.ask(write(settingsFile, whole)), 3) && device.settings.whole &&
	          device.settings.used == whole.size() &&
	          std::equal(whole.begin(), whole.end(), device.settings.bytes.begin()));

	// The same number again is a new host too: two hosts may choose the same.
	CHECK("a host with the same number", open(device, 9));
	CHECK("starts over", device.run(3000).count == 0 && answers(device, 9, 1));
}

// Only a write that would be a connection's first starts over.
void refusals()
{
	Device device;
	CHECK("a host opens", open(device, 7) && answers(device, 7, 1));
	CHECK("and subscribes", wrote(device.ask(watch()), sw::subscriptionBytes(1)));
	const auto bytes = number(9);
	const std::array<std::byte, 5> five{std::byte{9}};
	const auto kept = [&device](const char* what, const Frame& frame) {
		CHECK(what, !wrote(device.ask(frame), 4) && device.server.session() == 7);
	};
	kept("a session of zero", session(0));
	kept("three bytes", write(sessionFile, std::span{bytes}.first(3)));
	kept("five bytes", write(sessionFile, five));
	kept("a write that is not the whole file", write(sessionFile, bytes, 0, false));
	kept("a write from further on", write(sessionFile, bytes, 4));
	auto longer = session(9);
	longer.push_back(std::byte{0});
	kept("a frame longer than its request", longer);
	auto shorter = session(9);
	shorter.pop_back();
	kept("a frame cut short", shorter);
	CHECK("the session reads on", answers(device, 7, 2));
	CHECK("and its pushes run", device.run(500).count == 10);

	// Four bytes to another file are that file's.
	CHECK("the same bytes to a file of the device's",
	      wrote(device.ask(write(settingsFile, bytes)), 4) && device.server.session() == 7);
}

// While a reply or a push waits to be sent, neither a list nor a new host is taken.
void waiting()
{
	Device device;
	CHECK("a host opens", open(device, 7) && answers(device, 7, 1));
	CHECK("and subscribes", wrote(device.ask(watch()), sw::subscriptionBytes(1)));
	const auto held = [&device](const Frame& frame) {
		const auto fed = device.server.receiveFrame(frame);
		return fed.status == Status::Blocked && fed.consumed == 0 && device.server.session() == 7;
	};
	const auto push = device.server.outgoing(device.now);
	CHECK("a push waits", sw::isPush(push));
	const Frame before(push.begin(), push.end());
	CHECK("a list is held back", held(list()));
	CHECK("a new session too", held(session(9)));
	const auto after = device.server.outgoing(device.now);
	CHECK("the push is still the same",
	      after.size() == before.size() &&
	          std::memcmp(after.data(), before.data(), before.size()) == 0);
	device.server.sent();

	CHECK("a reply waits", device.server.receiveFrame(fieldRead(7, 2)).status == Status::Ready);
	CHECK("a list is held back by it", held(list()));
	CHECK("a new session is held back by it", held(session(9)));
	(void)device.server.outgoing(device.now);
	device.server.sent();
	CHECK("once it is sent the new host is taken",
	      wrote(device.ask(session(9)), 4) && device.server.session() == 9);
}

// A closed server opens at a list from the start, and at nothing else.
void closed()
{
	Device device;
	CHECK("a host opens", open(device, 7));
	device.server.close();
	CHECK("closed, it takes no session",
	      device.server.receiveFrame(session(9)).status == Status::Closed &&
	          device.server.closed());
	CHECK("a list opens it", !device.ask(list()).empty() && !device.server.closed());
	CHECK("with no session", device.server.session() == 0);
	CHECK("for the next host", wrote(device.ask(session(9)), 4) && answers(device, 9, 1));
}

// The byte stream has accept(): there a second session is refused, and a list
// quiets nothing.
void stream()
{
	Device device;
	device.server.accept();
	const auto ask = [&device](const Frame& frame) {
		const auto fed = device.server.receive(frame);
		if (fed.status != Status::Ready)
			return Frame{};
		const auto out = device.server.outgoing(device.now);
		Frame reply(out.begin(), out.end());
		device.server.sent();
		return reply;
	};
	CHECK("a session over TCP", wrote(ask(session(7)), 4));
	CHECK("a second one is refused", !wrote(ask(session(9)), 4) && device.server.session() == 7);
	CHECK("a subscription over TCP", wrote(ask(watch()), sw::subscriptionBytes(1)));
	CHECK("its pushes", device.run(500).count == 10);
	CHECK("a list over TCP", !ask(list()).empty() && device.server.session() == 7);
	CHECK("stops none of them", device.run(500).count == 10);
}
} // namespace

int main()
{
	CHECK("the device is built right", Device{}.server.fault() == tcp::DeviceServerFault::None);
	refresh();
	takeOver();
	refusals();
	waiting();
	closed();
	stream();
	std::printf("Frame hosts: %u checks, %u failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
