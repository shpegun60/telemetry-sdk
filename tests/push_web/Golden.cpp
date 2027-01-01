/*
 * @file Golden.cpp
 * @brief The bytes the web runtime's push module is held to: a real device's capability and pushes.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * A device Model with a SubscriptionEndpoint writes, into the folder given:
 * its subscribe.bin capability; the Resource WRITE packets of an Every and a
 * Changed subscription and of the stop, as SubscribeWire and the Resource
 * client make them; and the pushes of both subscriptions - one missed
 * behind a busy transmitter included - with expect.txt naming each push's
 * session, sequence and items (id and value bytes in hex). Two DeviceServers
 * of more Fields than their receive buffers take in one subscription, 512 and
 * 128 bytes, write what their subscribe.bin says.
 */

#include <integration/encoded/Subscription.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <resource/protocol/Packets.hpp>
#include <telemetry/Telemetry.hpp>

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace ts = telemetry;
namespace sw = telemetry::protocol::encoded::subscribe;

namespace bench {
inline float voltage = 230.0f;
inline std::uint32_t count = 7;
inline bool flag = false;
inline constexpr ts::Model model{ts::group("bench", ts::field("Voltage", voltage),
                                           ts::field("Count", count), ts::field("Flag", flag))};
} // namespace bench

// More Fields than ReadMany's 32: a device whose endpoint takes 40.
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
} // namespace wide

// 160 Fields to push, over a receive buffer of so many bytes.
namespace many {
template<std::size_t... I>
constexpr auto fields(const char* name, std::index_sequence<I...>)
{
	return ts::group(name, ts::field(wide::names[I], wide::values[I])...);
}

inline constexpr auto each = std::make_index_sequence<40>{};
inline constexpr ts::Model model{fields("a", each), fields("b", each), fields("c", each),
                                 fields("d", each)};
template<std::size_t RxBytes>
inline telemetry::integration::tcp::DeviceServer<
    model, {.rxBytes = RxBytes, .pushFields = 160, .pushBytes = 2048}>
    server;
} // namespace many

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
	for (const auto item : items)
		std::fprintf(expect, " %u:%s", item.id, hex(item.payload).c_str());
	std::fprintf(expect, "\n");
}

static void write(const char* name, const sw::Subscription& subscription,
                  std::span<const std::uint32_t> ids)
{
	std::vector<std::byte> body(sw::subscriptionBytes(ids.size()));
	const auto bytes = sw::writeSubscription(body, subscription, ids);
	std::vector<std::byte> packet(16 + body.size());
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
	std::array<std::byte, sw::defaultPushBytes> buffer{};
	telemetry::integration::encoded::SubscriptionEndpoint endpoint{
	    bench::model.view(),
	    buffer,
	    workspace,
	    {10, 500, 60000, sw::defaultMaxItems, sw::modeEvery | sw::modeChanged}};
	auto table = ::resource::filesystem(endpoint.file());
	std::array<std::byte, sw::capabilityBytes> capability{};
	(void)table.view().read(0, 0, capability);
	save("capability.bin", capability);
	endpoint.bind(0x51);

	const sw::Subscription every{.mode = sw::Mode::Every, .periodMs = 100, .leaseMs = 2000};
	const std::array<std::uint32_t, 2> everyIds{voltage, count};
	write("every-write.bin", every, everyIds);
	const sw::Subscription changed{sw::Mode::Changed, 50, 200, 5000};
	const std::array<std::uint32_t, 3> changedIds{voltage, count, flag};
	write("changed-write.bin", changed, changedIds);
	write("stop-write.bin", sw::Subscription{}, {});

	const auto toFile = [](auto& files, const sw::Subscription& subscription,
	                       std::span<const std::uint32_t> ids) {
		std::vector<std::byte> body(sw::subscriptionBytes(ids.size()));
		const auto bytes = sw::writeSubscription(body, subscription, ids);
		return files.view()
		           .write(0, 0, std::span<const std::byte>{body}.first(bytes.written), true)
		           .status == ::resource::Status::Ok;
	};
	if (!toFile(table, every, everyIds))
		return 1;
	push("every-1.bin", endpoint.pump(1000, true), everyIds, sw::Mode::Every);
	bench::count = 8;
	push("every-2.bin", endpoint.pump(1100, true), everyIds, sw::Mode::Every);
	(void)endpoint.pump(1200, false); // the transmitter is busy for the whole period
	(void)endpoint.pump(1300, false);
	bench::voltage = 231.25f;
	push("every-4.bin", endpoint.pump(1300, true), everyIds, sw::Mode::Every);

	if (!toFile(table, changed, changedIds))
		return 1;
	push("changed-1.bin", endpoint.pump(2000, true), changedIds, sw::Mode::Changed);
	bench::flag = true;
	push("changed-2.bin", endpoint.pump(2050, true), changedIds, sw::Mode::Changed);
	push("changed-heartbeat.bin", endpoint.pump(2300, true), changedIds, sw::Mode::Changed);

	// 40 Fields in one subscription: a capability of the endpoint's own, and
	// one push read across ReadMany's batch of 32.
	std::array<std::uint32_t, 40> wideIds{};
	for (std::size_t i = 0; i < wideIds.size(); ++i) {
		wideIds[i] = ts::idOf<wide::model, "wide/w00">() + static_cast<std::uint32_t>(i);
		wide::values[i] = static_cast<std::uint16_t>(0x0100 + i);
	}
	std::array<std::byte, 64> wideScratch{};
	ts::Workspace wideWorkspace{wideScratch};
	std::array<std::byte, 32 + 2 + 40 * 10> wideBuffer{};
	telemetry::integration::encoded::BasicSubscriptionEndpoint<40> wideEndpoint{
	    wide::model.view(), wideBuffer, wideWorkspace};
	auto wideTable = ::resource::filesystem(wideEndpoint.file());
	(void)wideTable.view().read(0, 0, capability);
	save("wide-capability.bin", capability);
	wideEndpoint.bind(0x51);
	write("wide-write.bin", every, wideIds);
	if (!toFile(wideTable, every, wideIds))
		return 1;
	push("wide-1.bin", wideEndpoint.pump(1000, true), wideIds, sw::Mode::Every);
	std::fclose(expect);
	(void)many::server<512>.files().read(4, 0, capability);
	save("capability-512.bin", capability);
	(void)many::server<128>.files().read(4, 0, capability);
	save("capability-128.bin", capability);
	std::printf("Push web golden: written\n");
	return 0;
}
