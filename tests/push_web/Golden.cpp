/*
 * @file Golden.cpp
 * @brief The bytes the web runtime's push module is held to: a real device's capability and pushes.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * A device Model with a SubscriptionEndpoint writes, into the folder given:
 * its subscribe.bin capability; the Resource WRITE packets of an Every and a
 * Changed subscription and of the stop, as SubscribeWire and the Resource
 * client make them; and the pushes of both subscriptions - a push skipped
 * for a busy transmitter included - with expect.txt naming each push's
 * session, sequence and items (id and value bytes in hex).
 */

#include <integration/encoded/Subscription.hpp>
#include <resource/protocol/Packets.hpp>
#include <telemetry/Telemetry.hpp>

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

namespace ts = telemetry;
namespace sw = telemetry::protocol::encoded::subscribe;

namespace bench {
inline float voltage = 230.0f;
inline std::uint32_t count = 7;
inline bool flag = false;
inline constexpr ts::Model model{ts::group("bench", ts::field("Voltage", voltage),
                                           ts::field("Count", count), ts::field("Flag", flag))};
} // namespace bench

static std::string folder;
static FILE* expect = nullptr;

static void save(const char* name, std::span<const std::byte> bytes)
{
	if (FILE* out = std::fopen((folder + "/" + name).c_str(), "wb")) {
		std::fwrite(bytes.data(), 1, bytes.size(), out);
		std::fclose(out);
	}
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

// A pushed frame, and what it carries, for the JS check.
static void push(const char* name, std::span<const std::byte> frame,
                 std::span<const std::uint32_t> ids, sw::Mode mode)
{
	save(name, frame);
	const auto parsed = sw::parsePush(frame);
	const auto items = sw::parseItems(parsed.push.body, ids, mode);
	std::fprintf(expect, "%s %u %u %u", name, parsed.push.session, parsed.push.sequence,
	             items.count);
	for (std::size_t i = 0; i < items.count; ++i)
		std::fprintf(expect, " %u:%s", items.items[i].id, hex(items.items[i].payload).c_str());
	std::fprintf(expect, "\n");
}

static void write(const char* name, const sw::Subscription& subscription)
{
	std::array<std::byte, sw::maxSubscriptionBytes> body{};
	const auto bytes = sw::writeSubscription(body, subscription);
	std::array<std::byte, 16 + sw::maxSubscriptionBytes> packet{};
	const auto built = ::resource::protocol::client::makeWrite(
	    packet, 0, 0, std::span<const std::byte>{body}.first(bytes.written), true);
	save(name, std::span<const std::byte>{packet}.first(built.written));
}

int main(int argc, char** argv)
{
	if (argc < 2)
		return 2;
	folder = argv[1];
	expect = std::fopen((folder + "/expect.txt").c_str(), "wb");
	constexpr auto voltage = ts::idOf<bench::model, "bench/Voltage">();
	constexpr auto count = ts::idOf<bench::model, "bench/Count">();
	constexpr auto flag = ts::idOf<bench::model, "bench/Flag">();

	std::array<std::byte, 64> scratch{};
	ts::Workspace workspace{scratch};
	std::array<std::byte, sw::maxPushBytes> buffer{};
	telemetry::integration::encoded::SubscriptionEndpoint endpoint{
	    bench::model.view(),
	    buffer,
	    workspace,
	    {10, 500, 60000, sw::maxItems, sw::modeEvery | sw::modeChanged}};
	auto table = ::resource::filesystem(endpoint.file());
	std::array<std::byte, sw::capabilityBytes> capability{};
	(void)table.view().read(0, 0, capability);
	save("capability.bin", capability);
	endpoint.bind(0x51);

	sw::Subscription every;
	every.mode = sw::Mode::Every;
	every.periodMs = 100;
	every.leaseMs = 2000;
	every.ids[0] = voltage;
	every.ids[1] = count;
	every.count = 2;
	write("every-write.bin", every);
	sw::Subscription changed;
	changed.mode = sw::Mode::Changed;
	changed.periodMs = 50;
	changed.heartbeatMs = 200;
	changed.leaseMs = 5000;
	changed.ids[0] = voltage;
	changed.ids[1] = count;
	changed.ids[2] = flag;
	changed.count = 3;
	write("changed-write.bin", changed);
	write("stop-write.bin", sw::Subscription{});

	std::array<std::byte, sw::maxSubscriptionBytes> body{};
	const auto toFile = [&](const sw::Subscription& subscription) {
		const auto bytes = sw::writeSubscription(body, subscription);
		return table.view()
		           .write(0, 0, std::span<const std::byte>{body}.first(bytes.written), true)
		           .status == ::resource::Status::Ok;
	};
	if (!toFile(every))
		return 1;
	push("every-1.bin", endpoint.pump(1000, true), every.items(), sw::Mode::Every);
	bench::count = 8;
	push("every-2.bin", endpoint.pump(1100, true), every.items(), sw::Mode::Every);
	(void)endpoint.pump(1200, false); // skipped: the transmitter is busy
	bench::voltage = 231.25f;
	push("every-4.bin", endpoint.pump(1300, true), every.items(), sw::Mode::Every);

	if (!toFile(changed))
		return 1;
	push("changed-1.bin", endpoint.pump(2000, true), changed.items(), sw::Mode::Changed);
	bench::flag = true;
	push("changed-2.bin", endpoint.pump(2050, true), changed.items(), sw::Mode::Changed);
	push("changed-heartbeat.bin", endpoint.pump(2300, true), changed.items(), sw::Mode::Changed);
	std::fclose(expect);
	std::printf("Push web golden: written\n");
	return 0;
}
