// The TCP profile framer through the medium-neutral Framer interface, without
// Qt: encoding, split and joined frames, boundaries, latching and reset, and a
// device's pushes under either reply. MIT.
#include <integration/tcp/ProfileFramer.hpp>
#include <wire/EncodedWire.hpp>
#include <wire/SubscribeWire.hpp>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <vector>
namespace lk = telemetry::integration::link;
namespace ew = telemetry::protocol::encoded;
namespace sw = telemetry::protocol::encoded::subscribe;

namespace {
unsigned checks = 0;

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Framer check %u failed at line %d\n", checks, line);
		std::exit(1);
	}
}

#define CHECK(...) check(bool(__VA_ARGS__), __LINE__)

std::vector<std::byte> reply(std::uint32_t requestId, std::size_t payloadBytes)
{
	std::vector<std::byte> payload(payloadBytes);
	for (std::size_t index = 0; index < payload.size(); ++index)
		payload[index] = std::byte(index * 7 + requestId);
	ew::Header header;
	header.reply = true;
	header.operation = ew::Operation::FieldRead;
	header.session = 3;
	header.requestId = requestId;
	header.expectedResponseBytes =
	    static_cast<std::uint32_t>(payloadBytes); // A read reply carries it whole.
	std::vector<std::byte> frame(ew::headerBytes + payloadBytes);
	const auto built = ew::write(frame, header, payload);
	CHECK(built && built.written == frame.size());
	return frame;
}

// A push of one 4-byte Field: the ReadMany reply body behind a flags-2 header.
std::vector<std::byte> push(std::uint32_t sequence, std::uint32_t session = 3)
{
	std::vector<std::byte> frame(ew::headerBytes + 14);
	const std::array<std::byte, 14> body{std::byte{1}, std::byte{0}, std::byte{5},  std::byte{0},
	                                     std::byte{0}, std::byte{0}, std::byte{0},  std::byte{0},
	                                     std::byte{4}, std::byte{0}, std::byte{42}, std::byte{0},
	                                     std::byte{0}, std::byte{0}};
	const auto header = sw::writePushHeader(frame, session, sequence, 14);
	CHECK(header && header.written == frame.size());
	std::copy(body.begin(), body.end(), frame.begin() + ew::headerBytes);
	return frame;
}

bool same(lk::Input left, const std::vector<std::byte>& right)
{
	return left.size() == right.size() && std::equal(left.begin(), left.end(), right.begin());
}

void encoding(lk::Framer& framer)
{
	CHECK(framer.maxFrameBytes() == telemetry::integration::tcp::ProfileFramer::frameBytes);
	const std::vector<std::byte> empty;
	CHECK(framer.maxEncodedBytes(0) == 0);
	CHECK(framer.maxEncodedBytes(framer.maxFrameBytes()) == framer.maxFrameBytes());
	CHECK(framer.maxEncodedBytes(framer.maxFrameBytes() + 1) == 0);
	const auto packet = reply(1, 5);
	// A bound larger than needed is fine; encode reports what it wrote.
	std::vector<std::byte> out(framer.maxEncodedBytes(packet.size()) + 3, std::byte{0xee});
	CHECK(framer.encode(packet, out) == packet.size() &&
	      std::equal(packet.begin(), packet.end(), out.begin())); // No wire bytes added.
	CHECK(out[packet.size()] == std::byte{0xee});
	std::vector<std::byte> shortOut(packet.size() - 1);
	CHECK(framer.encode(packet, shortOut) == 0);
	CHECK(framer.encode(empty, out) == 0);
	const std::vector<std::byte> oversized(framer.maxFrameBytes() + 1, std::byte{0x11});
	std::vector<std::byte> oversizedOut(oversized.size());
	CHECK(framer.encode(oversized, oversizedOut) == 0);
}

void frames(lk::Framer& framer)
{
	framer.reset();
	CHECK(framer.expect(lk::Expect::EncodedReply, resource::protocol::Op::Read));
	const auto first = reply(7, 4), second = reply(8, 0);
	// One byte at a time: NeedMore until the last byte, which completes it.
	for (std::size_t index = 0; index + 1 < first.size(); ++index) {
		const auto fed = framer.feed(lk::Input{first}.subspan(index, 1));
		CHECK(fed.status == lk::Status::NeedMore && fed.consumed == 1);
	}
	// Mid-way through a TEQ1 frame the change waits for its end (pushes()).
	CHECK(framer.expect(lk::Expect::EncodedReply, resource::protocol::Op::Read));
	auto fed = framer.feed(lk::Input{first}.last(1));
	CHECK(fed.status == lk::Status::Ready && fed.consumed == 1 && same(framer.frame(), first));
	framer.release();
	// Two frames joined: the first feed stops exactly at the first frame's end.
	std::vector<std::byte> joined(first);
	joined.insert(joined.end(), second.begin(), second.end());
	fed = framer.feed(joined);
	CHECK(fed.status == lk::Status::Ready && fed.consumed == first.size() &&
	      same(framer.frame(), first));
	framer.release();
	fed = framer.feed(lk::Input{joined}.subspan(first.size()));
	CHECK(fed.status == lk::Status::Ready && fed.consumed == second.size() &&
	      same(framer.frame(), second));
	framer.release();
	CHECK(framer.expect(lk::Expect::ResourceReply, resource::protocol::Op::List)); // At a boundary.
}

void pushes(lk::Framer& framer)
{
	const auto written = std::vector<std::byte>(resource::protocol::wire::writeReplySize);
	// Under an Encoded reply, a push is framed whole and is recognisably one.
	framer.reset();
	CHECK(framer.expect(lk::Expect::EncodedReply, resource::protocol::Op::Read));
	const auto first = push(1);
	auto fed = framer.feed(first);
	CHECK(fed.status == lk::Status::Ready && fed.consumed == first.size() &&
	      same(framer.frame(), first) && sw::isPush(framer.frame()));
	framer.release();
	// Under a Resource reply too: a Resource reply starts with its status, never
	// with the TEQ1 magic. Joined with the reply, the feed stops at the push.
	CHECK(framer.expect(lk::Expect::ResourceReply, resource::protocol::Op::Write));
	std::vector<std::byte> joined = push(2);
	joined.insert(joined.end(), written.begin(), written.end());
	fed = framer.feed(joined);
	CHECK(fed.status == lk::Status::Ready && fed.consumed == joined.size() - written.size() &&
	      sw::isPush(framer.frame()));
	framer.release();
	fed = framer.feed(lk::Input{joined}.last(written.size()));
	CHECK(fed.status == lk::Status::Ready && same(framer.frame(), written) &&
	      !sw::isPush(framer.frame()));
	framer.release();
	// A push half arrived when the host asks for a Resource reply: the push is
	// read as it began, and the Resource reply is framed after it.
	CHECK(framer.expect(lk::Expect::EncodedReply, resource::protocol::Op::Read));
	const auto third = push(3);
	fed = framer.feed(lk::Input{third}.first(10));
	CHECK(fed.status == lk::Status::NeedMore && fed.consumed == 10);
	CHECK(framer.expect(lk::Expect::ResourceReply, resource::protocol::Op::Write));
	fed = framer.feed(lk::Input{third}.subspan(10));
	CHECK(fed.status == lk::Status::Ready && same(framer.frame(), third));
	framer.release();
	fed = framer.feed(written);
	CHECK(fed.status == lk::Status::Ready && same(framer.frame(), written));
	framer.release();
	// And the other way: a push half arrived under a Resource reply, then the
	// host waits for Encoded again; an Encoded reply follows the push.
	CHECK(framer.expect(lk::Expect::ResourceReply, resource::protocol::Op::Read));
	const auto fourth = push(4);
	CHECK(framer.feed(lk::Input{fourth}.first(1)).status == lk::Status::NeedMore);
	CHECK(framer.expect(lk::Expect::EncodedReply, resource::protocol::Op::Read));
	CHECK(framer.feed(lk::Input{fourth}.subspan(1)).status == lk::Status::Ready);
	framer.release();
	const auto answer = reply(11, 4);
	CHECK(framer.feed(answer).status == lk::Status::Ready && same(framer.frame(), answer));
	framer.release();
	// A Resource reply in progress keeps the old rule: no change mid-frame.
	CHECK(framer.expect(lk::Expect::ResourceReply, resource::protocol::Op::Write));
	CHECK(framer.feed(lk::Input{written}.first(1)).status == lk::Status::NeedMore);
	CHECK(!framer.expect(lk::Expect::EncodedReply, resource::protocol::Op::Read));
	CHECK(framer.feed(lk::Input{written}.subspan(1)).status == lk::Status::Ready);
	framer.release();
	// A frame that only looks like a push fails: a reserved byte set, session 0,
	// an empty body.
	auto reserved = push(5);
	reserved[30] = std::byte{1};
	framer.reset();
	CHECK(framer.expect(lk::Expect::EncodedReply, resource::protocol::Op::Read));
	CHECK(framer.feed(reserved).status == lk::Status::Invalid);
	auto sessionless = push(6);
	sessionless[8] = std::byte{0};
	sessionless[9] = std::byte{0};
	framer.reset();
	CHECK(framer.expect(lk::Expect::ResourceReply, resource::protocol::Op::Read));
	CHECK(framer.feed(sessionless).status == lk::Status::Invalid);
	auto bodiless = push(7);
	bodiless[20] = std::byte{0};
	framer.reset();
	CHECK(framer.expect(lk::Expect::EncodedReply, resource::protocol::Op::Read));
	CHECK(framer.feed(lk::Input{bodiless}.first(ew::headerBytes)).status == lk::Status::Invalid);
}

void failures(lk::Framer& framer)
{
	// Bytes that are not a frame latch Invalid until a new connection boundary.
	framer.reset();
	CHECK(framer.expect(lk::Expect::EncodedReply, resource::protocol::Op::Read));
	const std::vector<std::byte> garbage(48, std::byte{0x5a});
	CHECK(framer.feed(garbage).status == lk::Status::Invalid);
	const auto good = reply(9, 2);
	CHECK(framer.feed(good).status == lk::Status::Invalid);
	CHECK(!framer.expect(lk::Expect::EncodedReply, resource::protocol::Op::Read));
	framer.reset();
	CHECK(framer.expect(lk::Expect::EncodedReply, resource::protocol::Op::Read));
	CHECK(framer.feed(good).status == lk::Status::Ready && same(framer.frame(), good));
	framer.release();
	// A header announcing more than the framer holds is refused from the header.
	ew::Header header;
	header.reply = true;
	header.session = 3;
	header.requestId = 10;
	header.payloadBytes = static_cast<std::uint32_t>(framer.maxFrameBytes());
	header.expectedResponseBytes = header.payloadBytes;
	std::array<std::byte, ew::headerBytes> large{};
	CHECK(ew::writeHeader(large, header) == ew::Status::Ok);
	CHECK(framer.feed(large).status == lk::Status::Invalid);
	// close() latches as well, and reset() opens the next connection.
	framer.reset();
	CHECK(framer.expect(lk::Expect::EncodedReply, resource::protocol::Op::Read));
	framer.close();
	CHECK(framer.feed(good).status == lk::Status::Invalid);
	framer.reset();
	CHECK(framer.expect(lk::Expect::EncodedReply, resource::protocol::Op::Read) &&
	      framer.feed(good).status == lk::Status::Ready);
}
} // namespace

int main()
{
	telemetry::integration::tcp::ProfileFramer framer;
	encoding(framer);
	frames(framer);
	pushes(framer);
	failures(framer);
	std::printf("Link framer: %u checks, 0 failures\n", checks);
	return 0;
}
