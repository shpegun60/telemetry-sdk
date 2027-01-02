// A DeviceServer whose buffers cannot serve its Model does not compile. One
// Model per case, whose largest frame is known to the byte; run.py compiles it
// with exactly the bytes needed, with one byte less, and with one byte less and
// .partOfModel = true. What compiles is run: the largest request goes in as one
// frame, and SERVED says whether its reply must come back. MIT.
#include <integration/tcp/DeviceServer.hpp>
#include <resource/protocol/Packets.hpp>
#include <telemetry/Telemetry.hpp>
#include <wire/BatchWire.hpp>
#include <wire/EncodedWire.hpp>
#include <wire/ListWire.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <span>

namespace ts = telemetry;
namespace tcp = telemetry::integration::tcp;
namespace ew = telemetry::protocol::encoded;
namespace rc = resource::protocol::client;

namespace {
using Block = std::array<std::uint8_t, 260>;

struct Table {
	std::array<std::uint8_t, 200> rows;
};

// A Service takes and returns structs.
struct One {
	std::uint8_t byte;
};

[[maybe_unused]] Block block{};
[[maybe_unused]] std::uint8_t level = 5;

struct Device {
	unsigned done = 0;

	void go() noexcept
	{
		++done;
	}

	void load(const Table&) noexcept
	{
		++done;
	}

	One take(const Table&) noexcept
	{
		++done;
		return {1};
	}

	Table give(const One&) noexcept
	{
		++done;
		return {};
	}
} device [[maybe_unused]];

constexpr std::uint32_t session = 7;

#if BUFFERS_CASE == 1
// A Field of 260 bytes, written and read.
constexpr ts::Model model{ts::group("d", ts::field("Block", block))};
constexpr auto operation = ew::Operation::FieldWrite;
constexpr std::uint32_t sent = 260, returned = 0;
#elif BUFFERS_CASE == 2
// The same Field, only read: the receive buffer owes it nothing.
constexpr ts::Model model{ts::group("d", ts::field("Block", std::cref(block)))};
constexpr auto operation = ew::Operation::FieldRead;
constexpr std::uint32_t sent = 0, returned = 260;
#elif BUFFERS_CASE == 3
constexpr ts::Model model{ts::group("d", ts::command<&Device::load>("Load", device))};
constexpr auto operation = ew::Operation::Command;
constexpr std::uint32_t sent = 200, returned = 0;
#elif BUFFERS_CASE == 4
constexpr ts::Model model{ts::group("d", ts::service<&Device::take>("Take", device))};
constexpr auto operation = ew::Operation::Service;
constexpr std::uint32_t sent = 200, returned = 1;
#elif BUFFERS_CASE == 5
constexpr ts::Model model{ts::group("d", ts::service<&Device::give>("Give", device))};
constexpr auto operation = ew::Operation::Service;
constexpr std::uint32_t sent = 1, returned = 200;
#elif BUFFERS_CASE == 6
// Nothing large: the smallest Batch a host may send, one Command.
constexpr ts::Model model{ts::group("d", ts::command<&Device::go>("Go", device))};
constexpr auto operation = ew::Operation::Batch;
constexpr std::uint32_t sent = 10, returned = 14;
#else
// Pushes: the head of a list, in its first piece.
constexpr ts::Model model{ts::group("d", ts::field("Level", level))};
constexpr auto operation = ew::Operation::FieldRead;
constexpr std::uint32_t sent = 0, returned = 1;
#endif

#if defined(BUFFERS_PART)
// The option the refusal names, for a link that is meant to be small.
using Server = tcp::DeviceServer<model, {.rxBytes = BUFFERS_RX,
                                         .txBytes = BUFFERS_TX,
                                         .pushFields = BUFFERS_CASE == 7 ? 4 : 0,
                                         .partOfModel = true}>;
#else
using Server = tcp::DeviceServer<
    model, {.rxBytes = BUFFERS_RX, .txBytes = BUFFERS_TX, .pushFields = BUFFERS_CASE == 7 ? 4 : 0}>;
#endif
Server server;

std::array<std::byte, 512> frame{};

// The frame goes in whole; the reply's size, or zero when there is none.
std::size_t answered(std::size_t bytes)
{
	const auto fed = server.receiveFrame(std::span(frame).first(bytes));
	const auto out = server.outgoing(0);
	const auto size = fed.status == tcp::Status::Ready ? out.size() : 0;
	server.sent();
	return size;
}

bool writes(resource::FileIndex index, std::span<const std::byte> bytes,
            resource::Cursor cursor = 0, bool final = true)
{
	const auto built = rc::makeWrite(frame, index, cursor, bytes, final);
	if (built.status != rc::BuildStatus::Ok ||
	    server.receiveFrame(std::span(frame).first(built.written)).status != tcp::Status::Ready)
		return false;
	const auto reply = rc::parseWrite(server.outgoing(0), static_cast<std::uint32_t>(bytes.size()));
	const bool ok = reply && reply.response.status == resource::Status::Ok;
	server.sent();
	return ok;
}

// The Model's largest request, carried out: a whole reply without an error.
bool largestServed()
{
	if constexpr (BUFFERS_CASE == 7) {
		const std::array<ew::lists::Item, 1> items{{{0, 0, 1}}};
		const ew::lists::Settings wanted{
		    .mode = ew::lists::Mode::Every, .items = 1, .periodMs = 100, .leaseMs = 1000};
		std::array<std::byte, ew::lists::listHeaderBytes> head{};
		std::array<std::byte, ew::lists::itemBytes> item{};
		ew::lists::writePiece(head, wanted, items, 0);
		ew::lists::writePiece(item, wanted, items, head.size());
		return writes(4, head, 0, false) && writes(4, item, head.size(), true);
	}
	ew::Header header{};
	header.operation = operation;
	header.session = session;
	header.requestId = 1;
	header.payloadBytes = sent;
	header.expectedResponseBytes = returned;
	if (ew::writeHeader(frame, header) != ew::Status::Ok)
		return false;
	if constexpr (BUFFERS_CASE == 6) {
		const std::array<ew::batch::RequestItem, 1> go{{{ew::Operation::Command, 0, {}}}};
		if (!ew::batch::writeRequest(std::span(frame).subspan(ew::headerBytes), go))
			return false;
	}
	if (server.receiveFrame(std::span(frame).first(ew::headerBytes + sent)).status !=
	    tcp::Status::Ready)
		return false;
	const auto reply = ew::parse(server.outgoing(0));
	const bool ok = reply && reply.header.dispatch == 0 && reply.payload.size() == returned;
	server.sent();
	return ok;
}
} // namespace

int main()
{
	const std::array<std::byte, 4> chosen{std::byte{session}, std::byte{0}, std::byte{0},
	                                      std::byte{0}};
	server.accept();
	if (server.fault() != tcp::DeviceServerFault::None || !writes(1, chosen) ||
	    server.session() != session) {
		std::puts("Buffers: the session does not open");
		return 1;
	}
	if (largestServed() != bool(BUFFERS_SERVED)) {
		std::printf("Buffers: case %d with %d/%d: the largest request was %s\n", BUFFERS_CASE,
		            BUFFERS_RX, BUFFERS_TX, BUFFERS_SERVED ? "not served" : "served");
		return 1;
	}
	// What fits is served either way: the link did not close.
	(void)rc::makeStat(frame, 0);
	if (answered(resource::protocol::wire::statRequestSize) == 0) {
		std::puts("Buffers: the link does not answer any more");
		return 1;
	}
	std::printf("Buffers: case %d with %d/%d as it should be\n", BUFFERS_CASE, BUFFERS_RX,
	            BUFFERS_TX);
	return 0;
}
