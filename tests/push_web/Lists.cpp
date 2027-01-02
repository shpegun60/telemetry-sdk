/*
 * @file Lists.cpp
 * @brief A list of pushed values in both languages: the same bytes, written here and read there, and back.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * lists <folder>: a DeviceServer, and the SDK's BasicListSubscriber over it, write into the folder
 * the device's description and what it offers; each Resource WRITE of two lists, one in pieces,
 * of the lease and of the end; and the pushes, with lists.txt saying of each its sequence, the
 * device's milliseconds and its items (place, status as ReadMany has it, bytes in hex).
 * lists <folder> back: what Lists.mjs wrote there, its writes and a push that it made itself, go
 * into such a device and through readPush().
 */
#include <integration/encoded/ListSubscriber.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <resource/protocol/Packets.hpp>
#include <telemetry/Telemetry.hpp>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {
namespace ts = telemetry;
namespace tcp = telemetry::integration::tcp;
namespace encoded = telemetry::integration::encoded;
namespace lists = telemetry::protocol::encoded::lists;
namespace sw = telemetry::protocol::encoded::subscribe;
namespace rc = resource::protocol::client;
using Input = std::span<const std::byte>;
using Bytes = std::vector<std::byte>;

enum class Mode : std::uint8_t {
	Idle,
	Running
};

struct Frame {
	std::uint32_t Number;
	float Volt;
	std::array<std::uint16_t, 8> Raw;
};

float speed = 1.5f;
Mode mode = Mode::Running;
Frame frame{7, 230.5f, {1, 2, 3, 4, 5, 6, 7, 8}};
std::array<std::uint32_t, 300> many{};
ts::FunctionSlot<std::uint32_t() noexcept> sensor;

constexpr ts::Model model{
    ts::group("m", ts::field("Speed", std::cref(speed)), ts::field("Mode", std::cref(mode)),
              ts::field("Frame", std::cref(frame)), ts::field("Many", std::cref(many)),
              ts::field("Sensor", sensor), ts::command("Start", []() noexcept {
              }))};
using Server =
    tcp::DeviceServer<model,
                      {.rxBytes = 128, .pushFields = 40, .pushBytes = 400, .partOfModel = true}>;
constexpr resource::FileIndex sessionFile = 1, listFile = 4;
constexpr std::uint32_t session = 0x51;

// Ends here: bytes after a surprise are worth nothing.
void need(bool good, const char* what)
{
	if (!good) {
		std::printf("Lists of push.js: NOT: %s\n", what);
		std::exit(1);
	}
}

struct Device {
	Server server{};
	std::uint32_t now = 1000;

	Device()
	{
		server.accept();
		const std::array<std::byte, 4> number{std::byte{session}};
		std::array<std::byte, 20> packet{};
		(void)rc::makeWrite(packet, sessionFile, 0, number, true);
		need(write(packet), "the session");
	}

	bool write(Input packet)
	{
		const auto bytes = packet.size() - resource::protocol::wire::writeRequestHeaderSize;
		if (server.receiveFrame(packet).status != tcp::Status::Ready)
			return false;
		const auto reply = rc::parseWrite(server.outgoing(now), bytes);
		const bool good = reply && reply.response.status == resource::Status::Ok;
		server.sent();
		return good;
	}

	Bytes pushAt(std::uint32_t ms)
	{
		now = ms;
		const auto out = server.outgoing(now);
		const Bytes bytes(out.begin(), out.end());
		server.sent();
		return bytes;
	}
};

std::string folder;

void save(const std::string& name, Input bytes)
{
	FILE* out = std::fopen((folder + "/" + name).c_str(), "wb");
	need(out && std::fwrite(bytes.data(), 1, bytes.size(), out) == bytes.size() &&
	         std::fclose(out) == 0,
	     "a file is written");
}

Bytes load(const std::string& name)
{
	Bytes bytes(70000);
	FILE* in = std::fopen((folder + "/" + name).c_str(), "rb");
	need(in != nullptr, name.c_str());
	bytes.resize(std::fread(bytes.data(), 1, bytes.size(), in));
	std::fclose(in);
	return bytes;
}

constexpr auto speedField = ts::idOf<model, "m/Speed">(), modeField = ts::idOf<model, "m/Mode">(),
               frameField = ts::idOf<model, "m/Frame">(), manyField = ts::idOf<model, "m/Many">(),
               sensorField = ts::idOf<model, "m/Sensor">();
// m/Speed, m/Frame.Volt, m/Frame.Raw[3], m/Many[299], m/Mode, m/Sensor
constexpr std::array<lists::Item, 6> mixed{{{speedField, 0, 4},
                                            {frameField, 4, 4},
                                            {frameField, 14, 2},
                                            {manyField, 1196, 4},
                                            {modeField, 0, 1},
                                            {sensorField, 0, 4}}};
// The first 40 of m/Many: more than one write of 128 bytes holds.
constexpr auto row = [] {
	std::array<lists::Item, 40> items{};
	for (std::uint32_t i = 0; i < items.size(); ++i)
		items[i] = {manyField, i * 4, 4};
	return items;
}();
constexpr lists::Settings every{.mode = lists::Mode::Every, .periodMs = 100, .leaseMs = 2000};
constexpr lists::Settings changed{
    .mode = lists::Mode::Changed, .periodMs = 50, .heartbeatMs = 1000, .leaseMs = 5000};

FILE* said = nullptr;

// A push that the C++ host takes, and what it holds.
void push(const std::string& name, encoded::BasicListSubscriber<40>& host, const Bytes& bytes)
{
	const auto event = host.onPush(bytes);
	need(event.status == encoded::PushStatus::Ok, name.c_str());
	save(name, bytes);
	std::fprintf(said, "%s %u %u", name.c_str(), event.push.sequence, event.push.deviceMs);
	for (const auto item : lists::PushItems(event.push, host.held())) {
		std::fprintf(said, " %zu:%d:", item.index,
		             item.state == lists::State::Ok            ? 0
		             : item.state == lists::State::Unavailable ? 3
		                                                       : 4);
		if (item.state == lists::State::Ok)
			for (const auto byte : item.bytes)
				std::fprintf(said, "%02x", static_cast<unsigned>(byte));
	}
	std::fprintf(said, "\n");
}

// Every write that is due, one file each; how many.
unsigned writes(const std::string& name, encoded::BasicListSubscriber<40>& host, Device& device)
{
	unsigned count = 0;
	for (auto packet = host.due(device.now); !packet.empty(); packet = host.due(device.now)) {
		save(name + "-" + std::to_string(count++) + ".bin", packet);
		host.sent(device.now);
		device.write(packet) ? host.accepted() : host.refused();
	}
	return count;
}

void there()
{
	said = std::fopen((folder + "/lists.txt").c_str(), "w");
	need(said != nullptr, "lists.txt is written");
	save("lists-descriptor.bin", Server::packedDescriptor);
	Device device;
	std::array<std::byte, 64> offered{};
	save("lists-capability.bin",
	     Input{offered}.first(device.server.files().read(listFile, 0, offered).written));
	sensor.bind([]() noexcept {
		return std::uint32_t{77};
	});
	encoded::BasicListSubscriber<40> host;
	const auto& capability = device.server.push().capability();
	need(host.start(every, mixed, session, listFile, capability) &&
	         writes("mixed", host, device) == 1,
	     "six values in one write");
	push("mixed-push-1.bin", host, device.pushAt(1000));
	sensor.reset(); // nobody is behind it now
	push("mixed-push-2.bin", host, device.pushAt(1100));
	(void)device.server.outgoing(device.now = 1420, false); // the line was busy for two periods
	push("mixed-push-5.bin", host, device.pushAt(1420));
	device.now = 2000;
	need(writes("lease", host, device) == 1, "the lease");
	host.stop();
	need(writes("stop", host, device) == 1 && !device.server.push().active(), "the end");

	device.now = 3000;
	need(host.start(changed, row, session, listFile, capability) &&
	         writes("row", host, device) == 5,
	     "forty values in five writes");
	push("row-push-1.bin", host, device.pushAt(3000));
	many[3] = 0x01020304;
	many[39] = 9;
	push("row-push-2.bin", host, device.pushAt(3050));
	need(device.pushAt(3100).empty(), "nothing when nothing changed");
	push("row-push-3.bin", host, device.pushAt(4050)); // all of them, after the heartbeat's time
	std::fclose(said);
	std::printf("Lists of push.js: written\n");
}

void back()
{
	Device device;
	for (unsigned i = 0; i < 5; ++i)
		need(device.write(load("js-row-" + std::to_string(i) + ".bin")),
		     "a piece of the page's list");
	const auto held = lists::hold(session, 0, row);
	need(device.server.push().active() && device.server.push().name() == held.name(),
	     "the device holds the page's list");
	(void)device.pushAt(1000);
	device.now = 5000;
	need(device.write(load("js-lease.bin")), "the page renews its lease");
	(void)device.pushAt(9000);
	need(device.server.push().active(), "and it lasts");
	need(device.write(load("js-stop.bin")) && !device.server.push().active(), "the page ends it");
	// A push that the page made, with a CRC-32 of its own.
	const auto made = load("js-push.bin");
	const auto its = lists::hold(session, 0, mixed);
	const auto push = lists::readPush(made, its);
	need(push && push.sequence == 9 && push.deviceMs == 123456 && push.there == 2 &&
	         push.form == (lists::withPresence | lists::withStates),
	     "a push made by the page proves to be of its list");
	unsigned right = 0;
	for (const auto item : lists::PushItems(push, its))
		right += (item.index == 2 && item.state == lists::State::Ok && item.bytes.size() == 2 &&
		          item.bytes[0] == std::byte{0xcd} && item.bytes[1] == std::byte{0xab}) ||
		         (item.index == 5 && item.state == lists::State::Unavailable);
	need(right == 2, "and has the page's values");
	std::printf("Lists of push.js: the page's writes and its push are right\n");
}
} // namespace

int main(int argc, char** argv)
{
	if (argc < 2)
		return 2;
	folder = argv[1];
	argc == 2 ? there() : back();
	return 0;
}
