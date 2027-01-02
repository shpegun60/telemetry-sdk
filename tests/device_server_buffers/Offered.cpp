// subscribe.bin offers what the device has room for, and says in which pieces its receive
// buffer takes a list; the SDK's own host class keeps to both, and refuses more before it
// is sent. The device is a DeviceServer that would push 160 Fields, fed the class's own
// writes. MIT.
#include <integration/encoded/ListSubscriber.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <resource/protocol/Packets.hpp>
#include <telemetry/Telemetry.hpp>
#include <wire/ListWire.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <utility>

namespace ts = telemetry;
namespace tcp = telemetry::integration::tcp;
namespace encoded = telemetry::integration::encoded;
namespace lists = telemetry::protocol::encoded::lists;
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
constexpr resource::FileIndex sessionFile = 1, listFile = 4;
constexpr lists::Settings every{.mode = lists::Mode::Every, .periodMs = 100, .leaseMs = 2000};

constexpr auto items = [] {
	std::array<lists::Item, fieldCount> result{};
	for (std::uint32_t i = 0; i < fieldCount; ++i)
		result[i] = {std::uint32_t((i / groupSize) << 16 | (i % groupSize)), 0, 1};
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

	lists::Capability capability()
	{
		std::array<std::byte, resource::protocol::wire::readRequestSize> request{};
		(void)rc::makeRead(request, listFile, 0);
		if (server.receive(request).status != tcp::Status::Ready)
			return {};
		const auto reply = rc::parseRead(server.outgoing(0));
		lists::Capability result{};
		if (!reply || !lists::readCapability(reply.response.data, result))
			result = {};
		server.sent();
		return result;
	}
};

using Subscriber = encoded::BasicListSubscriber<fieldCount + 1>;

// A list of all 160, in so many pieces.
template<std::size_t RxBytes>
void offered(unsigned pieces)
{
	static Device<RxBytes> device;
	static Subscriber subscriber;
	const auto some = [](std::size_t count) {
		return std::span<const lists::Item>(items).first(count);
	};
	const auto capability = device.capability();
	check(capability.maxItems == fieldCount && capability.pieceBytes == RxBytes - 16, RxBytes,
	      "the capability says how many, and how long a piece may be");
	check(subscriber.start(every, items, session, listFile, capability), RxBytes,
	      "all of them are asked for");
	unsigned sent = 0;
	for (auto packet = subscriber.due(0); !packet.empty() && sent < 200;
	     packet = subscriber.due(0)) {
		if (packet.size() > RxBytes ||
		    !device.written(packet,
		                    packet.size() - resource::protocol::wire::writeRequestHeaderSize))
			break;
		subscriber.sent(0);
		subscriber.accepted();
		++sent;
	}
	check(subscriber.agreed() && sent == pieces, RxBytes, "in pieces that the buffer takes");
	const auto push = device.server.outgoing(0);
	check(subscriber.onPush(push).status == encoded::PushStatus::Ok &&
	          push.size() == lists::pushHeaderBytes + fieldCount,
	      RxBytes, "and one push carries them all");
	device.server.sent();
	std::array<lists::Item, fieldCount + 1> more{};
	for (std::size_t i = 0; i < more.size(); ++i)
		more[i] = items[i % items.size()];
	check(!subscriber.start(every, more, session, listFile, capability) &&
	          subscriber.held().items.size() == fieldCount,
	      RxBytes, "one value more is refused by the host, and the list stays");
	auto quick = every, brief = every, eternal = every;
	quick.periodMs = 5;
	brief.leaseMs = 100;
	eternal.leaseMs = 60001;
	check(!subscriber.start(quick, some(1), session, listFile, capability) &&
	          !subscriber.start(brief, some(1), session, listFile, capability) &&
	          !subscriber.start(eternal, some(1), session, listFile, capability),
	      RxBytes, "so is a period or a lease out of its bounds");
}
} // namespace

int main()
{
	offered<2048>(2);
	offered<512>(4);
	offered<128>(18);
	offered<44>(81);
	static Device<512, 8> few;
	check(few.capability().maxItems == 8, 512, "fewer pushFields are said as they are");
	std::printf("Offered: %u checks, %u failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
