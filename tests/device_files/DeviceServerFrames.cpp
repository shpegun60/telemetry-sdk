// One DeviceServer fed whole frames, as a COBS UART link delivers them: the
// host's discovery begins with a LIST at cursor 0, its write of session.bin
// begins its connection (there is no accept() on a serial link), Field reads
// are answered, and every frame that is not exactly one acceptable request
// gets no reply while the link stays open. A reply that still waits holds the
// next frame back, a new discovery included. FrameHosts.cpp has the same with
// pushes, one host after another. MIT.
#include <integration/tcp/DeviceServer.hpp>
#include <resource/BytesFile.hpp>
#include <resource/protocol/Packets.hpp>
#include <telemetry/Telemetry.hpp>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <vector>

namespace tcp = telemetry::integration::tcp;
namespace rc = resource::protocol::client;
namespace ew = telemetry::protocol::encoded;
namespace rm = telemetry::protocol::encoded::read_many;
namespace bw = telemetry::protocol::encoded::batch;
using Status = tcp::Status;

namespace {
unsigned checks = 0;

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "DeviceServer frames check %u failed at line %d\n", checks, line);
		std::exit(1);
	}
}

#define CHECK(...) check(bool(__VA_ARGS__), __LINE__)

std::uint32_t value = 42;
std::uint16_t count = 7;
constexpr telemetry::Model model{
    telemetry::group("test", telemetry::field("Value", value), telemetry::field("Count", count))};
constexpr auto valueId = telemetry::idOf<model, "test/Value">();

constexpr std::array<std::byte, 3> eventBytes{std::byte{'o'}, std::byte{'k'}, std::byte{'\n'}};
const resource::BytesFile events{eventBytes};

constexpr tcp::DeviceServerOptions options{.files = 1};
using Served = tcp::DeviceServer<model, options>;
Served server{resource::file("/logs/events.csv", events)};

using Frame = std::vector<std::byte>;

Frame listFrame(resource::Cursor cursor)
{
	Frame frame(resource::protocol::wire::listRequestSize);
	CHECK(rc::makeList(frame, cursor).status == rc::BuildStatus::Ok);
	return frame;
}

Frame statFrame(resource::FileIndex index)
{
	Frame frame(resource::protocol::wire::statRequestSize);
	CHECK(rc::makeStat(frame, index).status == rc::BuildStatus::Ok);
	return frame;
}

Frame readFrame(resource::FileIndex index)
{
	Frame frame(resource::protocol::wire::readRequestSize);
	CHECK(rc::makeRead(frame, index, 0).status == rc::BuildStatus::Ok);
	return frame;
}

Frame writeSession(std::uint32_t session)
{
	std::array<std::byte, 4> bytes{};
	for (std::size_t i = 0; i < bytes.size(); ++i)
		bytes[i] = std::byte((session >> (8 * i)) & 0xffu);
	Frame frame(resource::protocol::wire::writeRequestHeaderSize + bytes.size());
	CHECK(rc::makeWrite(frame, 1, 0, bytes, true).status == rc::BuildStatus::Ok);
	return frame;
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
	CHECK(ew::writeHeader(frame, header) == ew::Status::Ok);
	return frame;
}

// A frame answered: Ready, the whole frame taken, and the reply - copied, as
// a COBS link copies it into its own message - handed back with sent().
Frame answered(const Frame& frame)
{
	const auto fed = server.receiveFrame(frame);
	CHECK(fed.status == Status::Ready && fed.consumed == frame.size());
	const auto out = server.outgoing(0);
	CHECK(!out.empty());
	Frame reply(out.begin(), out.end());
	server.sent();
	CHECK(server.outgoing(0).empty());
	return reply;
}

// A frame refused: no reply, and the link stays open for the next frame.
void refused(const Frame& frame, Status expected = Status::Invalid)
{
	const auto fed = server.receiveFrame(frame);
	CHECK(fed.status == expected && fed.consumed == frame.size());
	CHECK(server.outgoing(0).empty() && !server.closed());
}

std::uint32_t readValue(std::uint32_t session, std::uint32_t requestId)
{
	const auto reply = answered(fieldRead(session, requestId));
	const auto parsed = ew::parse(reply);
	CHECK(parsed && parsed.header.reply && parsed.header.session == session &&
	      parsed.header.requestId == requestId && parsed.payload.size() == 4);
	std::uint32_t result = 0;
	std::memcpy(&result, parsed.payload.data(), 4);
	return result;
}

// The host's discovery, as the Qt serial bootstrap makes it: LIST from 0,
// STAT and READ of the descriptor, session.bin written, read-many.bin read.
void discover(std::uint32_t session)
{
	const auto before = server.closed() ? 0 : server.session();
	const auto names = answered(listFrame(0));
	const auto listed = rc::parseList(names);
	CHECK(listed && listed.response.status == resource::Status::Ok);
	std::vector<std::string_view> paths;
	for (const auto path : listed.response.paths)
		paths.push_back(path);
	CHECK(paths.size() == 5 && paths[0] == "/telemetry/descriptor.bin" &&
	      paths[1] == "/telemetry/session.bin" && paths[2] == "/telemetry/read-many.bin" &&
	      paths[3] == "/telemetry/batch.bin" && paths[4] == "/logs/events.csv");
	// Listing the files is not a new connection: the session before still stands.
	CHECK(server.session() == before);
	const auto size = rc::parseStat(answered(statFrame(0)));
	CHECK(size && size.response.size == Served::packedDescriptor.size());
	const auto descriptor = answered(readFrame(0));
	const auto chunk = rc::parseRead(descriptor);
	CHECK(chunk && chunk.response.data.size() != 0 &&
	      std::memcmp(chunk.response.data.data(), Served::packedDescriptor.data(),
	                  chunk.response.data.size()) == 0);
	const auto written = rc::parseWrite(answered(writeSession(session)), 4);
	CHECK(written && written.response.status == resource::Status::Ok);
	CHECK(server.session() == session);
	const auto capability = answered(readFrame(2));
	const auto chunkOfCapability = rc::parseRead(capability);
	CHECK(chunkOfCapability && chunkOfCapability.response.data.size() == rm::capabilityBytes);
	const auto parsed = rm::parseCapability(chunkOfCapability.response.data);
	CHECK(parsed && parsed.value.session == session &&
	      parsed.value.fingerprint == Served::descriptor.fingerprint());
	// A link of whole frames announces the same buffers: here the default ones.
	CHECK(parsed.value.requestLimit == rm::maxRequestPayload &&
	      parsed.value.replyLimit == rm::maxReplyPayload);
	const auto batch = answered(readFrame(3));
	const auto chunkOfBatch = rc::parseRead(batch);
	CHECK(chunkOfBatch && chunkOfBatch.response.data.size() == bw::capabilityBytes);
	const auto mixed = bw::parseCapability(chunkOfBatch.response.data);
	CHECK(mixed && mixed.value.session == session &&
	      mixed.value.requestLimit == options.rxBytes - ew::headerBytes &&
	      mixed.value.replyLimit == options.txBytes - ew::headerBytes);
}
} // namespace

int main()
{
	CHECK(server.fault() == tcp::DeviceServerFault::None && !server.closed());

	// A frame before any discovery: no session bound, so a Field read is refused.
	refused(fieldRead(7, 1));

	discover(7);
	CHECK(readValue(7, 1) == 42);

	// Frames that are not exactly one acceptable request: no reply, link open.
	refused({});                                 // empty
	refused({std::byte{0x54}, std::byte{0x45}}); // a header cut short
	auto cut = fieldRead(7, 2);                  // the last byte missing
	cut.pop_back();
	refused(cut);
	auto two = statFrame(0); // two requests in one frame
	const auto second = statFrame(1);
	two.insert(two.end(), second.begin(), second.end());
	refused(two);
	refused({std::byte{0xee}, std::byte{0}, std::byte{0}, std::byte{0}, std::byte{0}});
	refused(fieldRead(8, 2)); // another session
	refused(fieldRead(7, 1)); // a request id seen already
	{
		// A request of one byte more than the receive buffer.
		const auto larger = static_cast<std::uint32_t>(options.rxBytes - ew::headerBytes + 1);
		Frame large(ew::headerBytes + larger);
		ew::Header header{};
		header.operation = ew::Operation::FieldWrite;
		header.session = 7;
		header.requestId = 2;
		header.endpoint = valueId;
		header.payloadBytes = larger;
		CHECK(ew::writeHeader(large, header) == ew::Status::Ok);
		refused(large, Status::TooLarge);
	}
	// No session is zero: answered, with the refusal in the reply.
	const auto again = rc::parseWrite(answered(writeSession(0)), 4);
	CHECK(again && again.response.status == resource::Status::InvalidData);
	CHECK(server.session() == 7);
	// After all of that the session goes on.
	value = 43;
	CHECK(readValue(7, 2) == 43);

	// The list read again, from the start: the session and its ids go on.
	CHECK(rc::parseList(answered(listFrame(0))));
	CHECK(server.session() == 7);
	refused(fieldRead(7, 2)); // still seen
	// A LIST from another cursor is a listing too.
	{
		const auto fed = server.receiveFrame(listFrame(1));
		CHECK(fed.consumed == resource::protocol::wire::listRequestSize);
		if (fed.status == Status::Ready) {
			CHECK(!server.outgoing(0).empty());
			server.sent();
		}
		CHECK(server.session() == 7);
	}

	// A reply that still waits holds the next frame back, a discovery too.
	{
		const auto fed = server.receiveFrame(fieldRead(7, 3));
		CHECK(fed.status == Status::Ready);
		CHECK(server.receiveFrame(listFrame(0)).status == Status::Blocked);
		CHECK(server.receiveFrame(listFrame(0)).consumed == 0);
		CHECK(server.receiveFrame(statFrame(0)).status == Status::Blocked);
		CHECK(server.session() == 7);
		const auto out = server.outgoing(0);
		const auto parsed = ew::parse(out);
		CHECK(parsed && parsed.header.requestId == 3);
		server.sent();
	}

	// A second write of session.bin is the next host: the old session is gone
	// and request ids begin again.
	discover(9);
	refused(fieldRead(7, 4));
	CHECK(readValue(9, 1) == 43);

	// close() ends the service; the next discovery opens it again.
	server.close();
	CHECK(server.closed());
	CHECK(server.receiveFrame(fieldRead(9, 2)).status == Status::Closed);
	discover(10);
	CHECK(!server.closed() && readValue(10, 1) == 43);

	// The byte stream keeps its own rule: a malformed request closes it.
	server.accept();
	const std::array<std::byte, 5> junk{std::byte{0xee}, std::byte{0}, std::byte{0}, std::byte{0},
	                                    std::byte{0}};
	(void)server.receive(junk);
	CHECK(server.closed());

	std::printf("DeviceServer frames: %u checks, 0 failures\n", checks);
	return 0;
}
