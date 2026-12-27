// The lists of a line that knows no connections: the first of a connection, and
// those asked for again, among frames that are no list. MIT.
#include "Checks.hpp"

#include <integration/serial/LineFramer.hpp>
#include <resource/protocol/Packets.hpp>
#include <wire/EncodedWire.hpp>
#include <wire/SubscribeWire.hpp>

#include <QtCore/QStringList>
#include <array>
#include <vector>

namespace {
namespace files = resource::protocol::client;
namespace encoded = telemetry::protocol::encoded;
namespace link = telemetry::integration::link;
using Bytes = std::vector<std::byte>;

Bytes encode(link::Framer& framer, const Bytes& packet)
{
	Bytes out(framer.maxEncodedBytes(packet.size()));
	out.resize(framer.encode(packet, out));
	return out;
}

void append(Bytes& bytes, const Bytes& more)
{
	bytes.insert(bytes.end(), more.begin(), more.end());
}

// Every frame that comes out of the bytes, in order.
std::vector<Bytes> read(link::Framer& framer, const Bytes& bytes)
{
	std::vector<Bytes> frames;
	link::Input rest(bytes);
	while (!rest.empty()) {
		const auto fed = framer.feed(rest);
		rest = rest.subspan(fed.consumed);
		if (fed.status != link::Status::Ready)
			continue;
		const auto frame = framer.frame();
		frames.emplace_back(frame.begin(), frame.end());
		framer.release();
	}
	return frames;
}

Bytes listRequest(std::uint64_t cursor)
{
	Bytes request(resource::protocol::wire::listRequestSize);
	(void)files::makeList(request, cursor);
	return request;
}

// The page a device answers a list with.
Bytes listReply(std::uint64_t next, bool eof, const QStringList& paths)
{
	Bytes reply(resource::protocol::wire::chunkReplyHeaderSize);
	for (const auto& path : paths) {
		const auto text = path.toUtf8();
		reply.push_back(std::byte(text.size() & 0xff));
		reply.push_back(std::byte(text.size() >> 8));
		for (const auto letter : text)
			reply.push_back(std::byte(letter));
	}
	const auto count = reply.size() - resource::protocol::wire::chunkReplyHeaderSize;
	for (int i = 0; i < 8; ++i)
		reply[1 + i] = std::byte((next >> (8 * i)) & 0xff);
	reply[9] = std::byte(eof ? 1 : 0);
	reply[10] = std::byte(count & 0xff);
	reply[11] = std::byte(count >> 8);
	return reply;
}

QStringList pathsOf(const Bytes& frame)
{
	QStringList paths;
	if (const auto list = files::parseList(frame))
		for (const auto path : list.response.paths)
			paths += QString::fromUtf8(path.data(), qsizetype(path.size()));
	return paths;
}
} // namespace

void checkFramer(Tally& check)
{
	// The device's end; the client's framer reads it and is read by it.
	telemetry::integration::serial::CobsFramer device;
	telemetry::integration::serial::LineFramer line;
	line.reset();

	Bytes push(encoded::headerBytes + 2);
	const bool pushBuilt = bool(encoded::subscribe::writePushHeader(push, 1, 1, 2));
	Bytes late(encoded::headerBytes + 4);
	const bool lateBuilt = bool(encoded::write(
	    late,
	    {.reply = true, .session = 1, .requestId = 7, .endpoint = 3, .expectedResponseBytes = 4},
	    std::array<std::byte, 4>{}));
	check(pushBuilt && lateBuilt && encoded::subscribe::isPush(push) && encoded::parse(late))
	    .says(QStringLiteral("frames of an earlier connection to try with"));
	const auto first = listReply(
	    3, true, {QStringLiteral("/a.bin"), QStringLiteral("/b.bin"), QStringLiteral("/c.bin")});

	const auto started = read(device, encode(line, listRequest(0)));
	check(started.size() == 1 && started[0] == listRequest(0))
	    .says(QStringLiteral("the first list is asked for from the start"));
	Bytes old = encode(device, push);
	for (const auto& frame : {late, push, first})
		append(old, encode(device, frame));
	const auto answered = read(line, old);
	// The transport drops the frames of the connection before; here they are not taken for the list.
	check(answered == std::vector<Bytes>{push, late, push, first})
	    .says(QStringLiteral(
	        "an earlier connection's pushes and late replies are left as they are, and the list after them"));

	const auto again = read(device, encode(line, listRequest(0)));
	check(again.size() == 1 && again[0] == listRequest(1))
	    .says(QStringLiteral(
	        "a list asked for again goes from the second file on: the device keeps its session"));
	Bytes page = encode(device, push);
	append(page, encode(device, listReply(2, false, {QStringLiteral("/b.bin")})));
	const auto merged = read(line, page);
	check(merged.size() == 2 && merged[0] == push &&
	      pathsOf(merged[1]) == QStringList{QStringLiteral("/a.bin"), QStringLiteral("/b.bin")} &&
	      files::parseList(merged[1]).response.next == 2 &&
	      !files::parseList(merged[1]).response.eof)
	    .says(QStringLiteral(
	        "and its reply holds the first file again, a push before it left as it is"));
	(void)encode(line, listRequest(2));
	const auto rest = listReply(3, true, {QStringLiteral("/c.bin")});
	const auto last = read(line, encode(device, rest));
	check(last.size() == 1 && last[0] == rest)
	    .says(QStringLiteral("the next page is left as it is"));
	(void)encode(line, listRequest(0));
	const auto refused = Bytes{std::byte(resource::Status::InternalError)};
	const auto refusal = read(line, encode(device, refused));
	check(refusal.size() == 1 && refusal[0] == refused)
	    .says(QStringLiteral("a refusal is left as it is"));

	// A device with one file, and a new connection.
	line.reset();
	(void)encode(line, listRequest(0));
	const auto only = listReply(1, true, {QStringLiteral("/only.bin")});
	(void)read(line, encode(device, only));
	(void)encode(line, listRequest(0));
	const auto one = read(line, encode(device, listReply(1, true, {})));
	check(one.size() == 1 && one[0] == only)
	    .says(QStringLiteral("a device with one file lists it again"));
	line.reset();
	check(read(device, encode(line, listRequest(0))) == std::vector<Bytes>{listRequest(0)})
	    .says(QStringLiteral("a new connection starts with the list from the start again"));
}
