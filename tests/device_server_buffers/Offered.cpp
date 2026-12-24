// subscribe.bin offers no more Fields than the device's receive buffer takes in
// one request, and a Subscriber given that capability refuses more before it is
// sent. The device is a DeviceServer that would push 160 Fields, fed the
// Subscriber's own writes. MIT.
#include <integration/encoded/Subscriber.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <resource/protocol/Packets.hpp>
#include <telemetry/Telemetry.hpp>
#include <wire/SubscribeWire.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <utility>

namespace ts = telemetry;
namespace tcp = telemetry::integration::tcp;
namespace sw = telemetry::protocol::encoded::subscribe;
namespace rc = resource::protocol::client;

namespace {
unsigned checks = 0, failures = 0;

void check(bool ok, std::size_t rx, const char* what)
{
	++checks;
	if (!ok) {
		++failures;
		std::printf("Offered %zu: FAILED: %s\n", rx, what);
	}
}

constexpr std::size_t groupSize = 32, fieldCount = 160;
std::array<std::uint8_t, groupSize> row{};
constexpr std::array<const char*, groupSize> names{
    "0",  "1",  "2",  "3",  "4",  "5",  "6",  "7",  "8",  "9",  "10", "11", "12", "13", "14", "15",
    "16", "17", "18", "19", "20", "21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31"};

template<std::size_t... I>
constexpr auto rows(const char* name, std::index_sequence<I...>) noexcept
{
	return ts::group(name, ts::field(names[I], row[I])...);
}

constexpr auto each = std::make_index_sequence<groupSize>{};
constexpr ts::Model model{rows("a", each), rows("b", each), rows("c", each), rows("d", each),
                          rows("e", each)};
constexpr std::uint32_t session = 0x51;
constexpr resource::FileIndex sessionFile = 1, subscribeFile = 4;
constexpr sw::Subscription every{.mode = sw::Mode::Every, .periodMs = 100, .leaseMs = 2000};

constexpr auto ids = [] {
	std::array<std::uint32_t, fieldCount> result{};
	for (std::uint32_t i = 0; i < fieldCount; ++i)
		result[i] = (i / groupSize) << 16 | (i % groupSize);
	return result;
}();

template<std::size_t RxBytes, std::size_t PushFields = fieldCount>
struct Device {
	tcp::DeviceServer<model, {.rxBytes = RxBytes, .pushFields = PushFields, .pushBytes = 2048}>
	    server;

	Device()
	{
		server.accept();
		const std::array<std::byte, 4> bytes{std::byte{session}, std::byte{0}, std::byte{0},
		                                     std::byte{0}};
		std::array<std::byte, 20> packet{};
		(void)rc::makeWrite(packet, sessionFile, 0, bytes, true);
		check(written(packet, 4) && server.session() == session, RxBytes, "the session opens");
	}

	// One WRITE through the stream; whether the device answered Ok.
	bool written(std::span<const std::byte> packet, std::size_t bytes)
	{
		if (server.receive(packet).status != tcp::Status::Ready)
			return false;
		const auto reply = rc::parseWrite(server.outgoing(0), static_cast<std::uint32_t>(bytes));
		const bool ok = reply && reply.response.status == resource::Status::Ok;
		server.sent();
		return ok;
	}

	sw::Capability capability()
	{
		std::array<std::byte, resource::protocol::wire::readRequestSize> request{};
		(void)rc::makeRead(request, subscribeFile, 0);
		if (server.receive(request).status != tcp::Status::Ready)
			return {};
		const auto reply = rc::parseRead(server.outgoing(0));
		const auto parsed =
		    reply ? sw::parseCapability(reply.response.data) : sw::CapabilityResult{};
		const auto result = parsed ? parsed.capability : sw::Capability{};
		server.sent();
		return result;
	}
};

using Subscriber = telemetry::integration::encoded::BasicSubscriber<fieldCount>;

template<std::size_t RxBytes>
void offered(std::uint16_t most)
{
	const auto subscribe = [](Device<RxBytes>& device, Subscriber& subscriber) {
		const auto packet = subscriber.due(0);
		return !packet.empty() &&
		       device.written(packet,
		                      packet.size() - resource::protocol::wire::writeRequestHeaderSize);
	};
	const auto some = [](std::size_t count) {
		return std::span<const std::uint32_t>(ids).first(count);
	};
	static Device<RxBytes> device;
	static Subscriber subscriber;
	const auto capability = device.capability();
	check(capability.maxItems == most, RxBytes, "the capability says what one request names");
	check(subscriber.start(every, some(most), session, subscribeFile, capability) &&
	          subscribe(device, subscriber),
	      RxBytes, "exactly that many are subscribed to");
	const auto push = device.server.outgoing(0);
	check(sw::isPush(push) && push.size() == 32 + 2 + most * std::size_t{9}, RxBytes,
	      "and one push carries them all");
	device.server.sent();
	check(!subscriber.start(every, some(most + 1u), session, subscribeFile, capability) &&
	          subscriber.items().size() == most,
	      RxBytes, "one Field more is refused by the host, and the subscription stays");
	check(!subscriber.start({.mode = sw::Mode::Every, .periodMs = 5, .leaseMs = 2000}, some(1),
	                        session, subscribeFile, capability) &&
	          !subscriber.start({.mode = sw::Mode::Every, .periodMs = 100, .leaseMs = 100}, some(1),
	                            session, subscribeFile, capability) &&
	          !subscriber.start({.mode = sw::Mode::Every, .periodMs = 100, .leaseMs = 60001},
	                            some(1), session, subscribeFile, capability),
	      RxBytes, "so is a period or a lease out of its bounds");
	// What the refusal saves: the same write without the capability.
	check(subscriber.start(every, some(most + 1u), session, subscribeFile) &&
	          !subscribe(device, subscriber) && device.server.closed(),
	      RxBytes, "sent all the same, it ends the connection");
}
} // namespace

int main()
{
	offered<512>(118);
	offered<128>(22);
	offered<44>(1);
	static Device<512, 8> few;
	check(few.capability().maxItems == 8, 512, "fewer pushFields than fit are said as they are");
	std::printf("Offered: %u checks, %u failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
