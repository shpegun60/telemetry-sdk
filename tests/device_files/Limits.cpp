// What a device announces is what its buffers take. DeviceServers of small and
// default buffers, read over TCP by the Qt ConnectionSession: read-many.bin and
// batch.bin say rxBytes and txBytes less the frame's header, at most the
// protocol's maximum; a request or a reply of exactly that is carried out, one
// byte more is refused by the host and never sent; a watch and a Batch longer
// than the buffers go whole in several requests, each item once; and the
// connection stays open through all of it. Every failure is printed, so a run
// on another version says what differs. MIT.
#include "LimitsDevice.hpp"
#include <integration/files/Client.hpp>
#include <integration/qt/ConnectionSession.hpp>
#include <integration/qt/DeviceListener.hpp>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>
#include <algorithm>
#include <array>
#include <cstdio>
#include <functional>
#include <memory>
#include <vector>
namespace cl = telemetry::client;
namespace qt = telemetry::integration::qt;
namespace tcp = telemetry::integration::tcp;
namespace files = telemetry::integration::files;
namespace ew = telemetry::protocol::encoded;
namespace rm = telemetry::protocol::encoded::read_many;
namespace bw = telemetry::protocol::encoded::batch;
namespace dev = limits_device;

namespace {
unsigned checks = 0, failures = 0;
std::size_t rxNow = 0, txNow = 0;

void check(bool ok, const char* what)
{
	++checks;
	if (!ok) {
		++failures;
		std::printf("Limits %zu/%zu: FAILED: %s\n", rxNow, txNow, what);
	}
}

bool await(const std::function<bool()>& done, int milliseconds = 5000)
{
	QElapsedTimer deadline;
	deadline.start();
	while (!done() && deadline.elapsed() < milliseconds) {
		QCoreApplication::processEvents();
		QThread::msleep(1);
	}
	return done();
}

using Request = qt::ConnectionSession::BatchRequest;

// One device of these buffers and one connection to it.
template<std::size_t RxBytes, std::size_t TxBytes>
struct Bench {
	// Large buffers: not on the stack.
	std::unique_ptr<dev::Device<RxBytes, TxBytes>> device =
	    std::make_unique<dev::Device<RxBytes, TxBytes>>();
	qt::DeviceListener listener{*device};
	qt::ConnectionSession session;

	Bench()
	{
		rxNow = RxBytes;
		txNow = TxBytes;
		dev::restart();
		const auto open = device->server.fault() == tcp::DeviceServerFault::None &&
		                  listener.listen() &&
		                  session.connectTcpReference(QStringLiteral("127.0.0.1"), listener.port());
		check(open && await([&] {
			      return session.ready() || !session.lastError().isEmpty();
		      }) &&
		          session.ready() && !session.filesOnly(),
		      "the connection opens with its telemetry");
		// The discovery's own replies fill the buffer: the edges are the
		// requests' that follow.
		device->largestRequest = device->largestReply = 0;
	}

	// The same connection, never opened again.
	bool open() const
	{
		return session.ready() && listener.connected() && device->accepted == 1;
	}

	struct Answer {
		cl::Status submitted = cl::Status::Closed;
		bool done = false, ok = false;
		std::vector<std::uint32_t> ids;
	};

	Answer readMany(const std::vector<std::uint32_t>& ids)
	{
		const auto answer = std::make_shared<Answer>();
		const auto submitted = session.readMany(
		    ids,
		    [answer](const telemetry::integration::read_many::ReadManyResult& result) noexcept {
			    answer->ok = result.operation.succeeded() &&
			                 result.valueStatus == telemetry::integration::dynamic::ValueStatus::Ok;
			    for (std::size_t i = 0; answer->ok && i < result.count; ++i) {
				    answer->ids.push_back(result.items[i].id);
				    answer->ok = result.items[i].hasValue();
			    }
			    answer->done = true;
		    });
		answer->submitted = submitted.status;
		if (submitted)
			(void)await([&] {
				return answer->done;
			});
		return *answer;
	}

	Answer batch(const std::vector<Request>& requests)
	{
		const auto answer = std::make_shared<Answer>();
		const auto submitted = session.batch(
		    requests, [answer](const telemetry::integration::batch::BatchResult& result) noexcept {
			    answer->ok = result.operation.succeeded() && result.count != 0;
			    for (std::size_t i = 0; answer->ok && i < result.count; ++i) {
				    answer->ids.push_back(result.items[i].id);
				    answer->ok = result.items[i].operation.succeeded();
			    }
			    answer->done = true;
		    });
		answer->submitted = submitted.status;
		if (submitted)
			(void)await([&] {
				return answer->done;
			});
		return *answer;
	}

	// Carried out whole, on the connection it began on.
	void passes(const Answer& answer, std::size_t items, const char* what)
	{
		check(answer.submitted == cl::Status::Ok && answer.done && answer.ok &&
		          answer.ids.size() == items && open(),
		      what);
	}

	// Refused by the host: nothing reached the device, and the connection stays.
	template<class Submit>
	void refused(Submit&& submit, const char* what)
	{
		const auto requests = device->requests;
		const auto steps = dev::steps.count;
		const Answer answer = submit();
		check(answer.submitted == cl::Status::BufferTooSmall && device->requests == requests &&
		          dev::steps.count == steps && open(),
		      what);
	}
};

std::vector<std::uint32_t> flags(std::size_t count)
{
	std::vector<std::uint32_t> ids;
	for (std::size_t i = 0; i < count; ++i)
		ids.push_back(static_cast<std::uint32_t>(0x10000 + i));
	return ids;
}

std::vector<std::uint32_t> words(std::size_t count)
{
	std::vector<std::uint32_t> ids;
	for (std::size_t i = 0; i < count; ++i)
		ids.push_back(static_cast<std::uint32_t>(i));
	return ids;
}

constexpr std::uint32_t half = 0x20000, whole = 0x30000, ten = 0x30001, eleven = 0x30002,
                        block = 0x30003, go = 0x40000, large = 0x40002, six = 0x40003,
                        seven = 0x40004;
// The arguments of the Commands above, all zeroes unless a check numbers them.
constexpr std::array<std::byte, 8> zeroes{};

std::vector<Request> repeat(std::size_t count, cl::Operation operation, std::uint32_t id,
                            std::size_t bytes = 0)
{
	return std::vector<Request>(count, {operation, id, cl::Input{zeroes}.first(bytes)});
}

std::vector<Request> joined(std::vector<Request> first, const std::vector<Request>& second)
{
	first.insert(first.end(), second.begin(), second.end());
	return first;
}

const auto command = cl::Operation::Command;
const auto read = cl::Operation::FieldRead;

// Both files as the host parsed them, against the device's own buffers.
template<std::size_t RxBytes, std::size_t TxBytes>
void announced(std::uint16_t readRequest, std::uint16_t readReply, std::uint16_t batchRequest,
               std::uint16_t batchReply)
{
	Bench<RxBytes, TxBytes> bench;
	const auto many = bench.session.readManyCapability();
	check(many && many->itemLimit == rm::maxItems && many->requestLimit == readRequest &&
	          many->replyLimit == readReply,
	      "read-many.bin announces the buffers less the header");
	const auto batch = bench.session.batchCapability();
	check(batch && batch->itemLimit == bw::maxItems && batch->requestLimit == batchRequest &&
	          batch->replyLimit == batchReply,
	      "batch.bin announces the buffers less the header");
}

// A Batch whose request, then whose reply, is exactly the device's buffer, and
// one byte more of each. larges and blocks make up the bulk of them.
template<std::size_t RxBytes, std::size_t TxBytes>
void batchEdge(std::size_t larges, std::size_t blocks)
{
	{
		Bench<RxBytes, TxBytes> bench;
		const auto bulk = repeat(larges, command, large, 8);
		bench.passes(bench.batch(joined(bulk, repeat(1, command, six, 6))), larges + 1,
		             "a Batch request of exactly rxBytes is carried out");
		check(bench.device->largestRequest == RxBytes && dev::steps.count == larges + 1,
		      "it filled the receive buffer, and each Command ran once");
		bench.refused(
		    [&] {
			    return bench.batch(joined(bulk, repeat(1, command, seven, 7)));
		    },
		    "a Batch request of one byte more is not sent");
	}
	{
		Bench<RxBytes, TxBytes> bench;
		const auto bulk = joined(repeat(blocks, read, block), repeat(10, read, 0));
		bench.passes(bench.batch(joined(bulk, repeat(1, read, ten))), blocks + 11,
		             "a Batch reply of exactly txBytes is given");
		check(bench.device->largestReply == TxBytes, "it filled the reply buffer");
		bench.refused(
		    [&] {
			    return bench.batch(joined(bulk, repeat(1, read, eleven)));
		    },
		    "a Batch whose reply takes one byte more is not sent");
	}
}

// The most Fields one request of these buffers names, and one Field more.
template<std::size_t RxBytes, std::size_t TxBytes>
void readManyRequestEdge(std::size_t most)
{
	Bench<RxBytes, TxBytes> bench;
	bench.passes(bench.readMany(flags(most)), most, "a ReadMany the receive buffer holds is read");
	check(bench.device->largestRequest == ew::headerBytes + 2 + 4 * most &&
	          bench.device->largestRequest + 4 > RxBytes,
	      "one Field more would not fit it");
	auto more = flags(most);
	more.push_back(half);
	bench.refused(
	    [&] {
		    return bench.readMany(more);
	    },
	    "a ReadMany of one Field more is not sent");
}

// Replies of exactly 256 bytes and of 257, over a reply buffer of 256.
void readManyReplyEdge()
{
	Bench<128, 256> bench;
	auto exact = words(12);
	exact.insert(exact.end(), {half, half + 1, half + 2});
	bench.passes(bench.readMany(exact), 15, "a ReadMany reply of exactly txBytes is given");
	check(bench.device->largestReply == 256, "it filled the reply buffer");
	auto more = words(12);
	more.insert(more.end(), {whole, half, 0x10000});
	bench.refused(
	    [&] {
		    return bench.readMany(more);
	    },
	    "a ReadMany whose reply takes one byte more is not sent");
}

// The default buffers hold the largest ReadMany of the protocol.
void readManyWhole()
{
	Bench<512, 2048> bench;
	bench.passes(bench.readMany(words(32)), 32, "32 Fields of 8 bytes in one ReadMany");
	check(bench.device->largestRequest == ew::headerBytes + rm::maxRequestPayload &&
	          bench.device->largestReply == ew::headerBytes + rm::maxReplyPayload,
	      "the protocol's largest ReadMany");
}

// Every Field of the device in turn, as a Watchlist reads them: as many in one
// request as the device says it takes.
template<std::size_t RxBytes, std::size_t TxBytes>
void longWatch()
{
	Bench<RxBytes, TxBytes> bench;

	struct Row {
		std::uint32_t id;
		std::size_t bytes;
	};

	std::vector<Row> rows;
	for (const auto id : words(32))
		rows.push_back({id, 8});
	for (const auto id : flags(24))
		rows.push_back({id, 1});
	for (std::uint32_t i = 0; i < 3; ++i)
		rows.push_back({half + i, 2});
	rows.push_back({whole, 4});
	const auto capability = bench.session.readManyCapability();
	if (!capability)
		return check(false, "a device with ReadMany");
	const auto before = bench.device->requests;
	bool whole = true;
	unsigned portions = 0;
	for (std::size_t at = 0; at < rows.size() && whole;) {
		std::vector<std::uint32_t> ids;
		std::size_t reply = 2;
		while (at + ids.size() < rows.size() && ids.size() < capability->itemLimit &&
		       2 + 4 * (ids.size() + 1) <= capability->requestLimit &&
		       reply + 8 + rows[at + ids.size()].bytes <= capability->replyLimit) {
			reply += 8 + rows[at + ids.size()].bytes;
			ids.push_back(rows[at + ids.size()].id);
		}
		const auto answer = bench.readMany(ids);
		whole = !ids.empty() && answer.ok && answer.ids == ids;
		at += ids.size();
		++portions;
	}
	const auto once = [](const auto& row) {
		return row.reads == 1;
	};
	check(whole && std::ranges::all_of(dev::words, once) && std::ranges::all_of(dev::flags, once) &&
	          std::ranges::all_of(dev::halves, once) && once(dev::whole),
	      "a watch of 60 Fields is read whole, each Field once");
	check(bench.open() && portions > 1 && bench.device->requests == before + portions,
	      "in several requests, on one connection");
}

// 100 numbered Commands in one list, sent in as many Batches as the device's
// announced bytes ask for.
template<std::size_t RxBytes, std::size_t TxBytes>
void longBatch()
{
	Bench<RxBytes, TxBytes> bench;
	constexpr std::size_t count = 100;
	std::array<std::array<std::byte, 8>, count> arguments{};
	for (std::size_t i = 0; i < count; ++i)
		arguments[i][0] = std::byte(i + 1);
	const auto capability = bench.session.batchCapability();
	if (!capability)
		return check(false, "a device with Batch");
	const auto before = bench.device->requests;
	bool whole = true;
	unsigned portions = 0;
	for (std::size_t at = 0; at < count && whole;) {
		std::vector<Request> requests;
		while (at + requests.size() < count && requests.size() < capability->itemLimit &&
		       2 + 16 * (requests.size() + 1) <= capability->requestLimit &&
		       2 + 12 * (requests.size() + 1) <= capability->replyLimit)
			requests.push_back({command, large, arguments[at + requests.size()]});
		const auto answer = bench.batch(requests);
		whole = !requests.empty() && answer.ok && answer.ids.size() == requests.size();
		at += requests.size();
		++portions;
	}
	bool ordered = dev::steps.count == count;
	for (std::size_t i = 0; i < count && ordered; ++i)
		ordered = dev::steps.number[i] == i + 1;
	check(whole && ordered, "a Batch of 100 Commands runs whole, each Command once and in order");
	check(bench.open() && portions > 1 && bench.device->requests == before + portions,
	      "in several requests, on one connection");
}

// A file written in the largest pieces the device takes: the frame batch.bin
// admits, less a WRITE's own header.
template<std::size_t RxBytes, std::size_t TxBytes>
void filePieces()
{
	Bench<RxBytes, TxBytes> bench;
	const auto capability = bench.session.batchCapability();
	if (!capability)
		return check(false, "a device with Batch");
	const auto piece = capability->requestLimit + ew::headerBytes -
	                   resource::protocol::wire::writeRequestHeaderSize;
	std::array<std::byte, 2000> bytes{};
	for (std::size_t i = 0; i < bytes.size(); ++i)
		bytes[i] = std::byte(i * 7 % 251);
	files::FileWriter<qt::ConnectionSession> writer{bench.session};
	(void)writer.start(4, bytes, piece);
	(void)await([&] {
		(void)writer.poll();
		return writer.finished();
	});
	check(writer.state() == files::WriteState::Complete && dev::settings.bytes == bytes &&
	          bench.device->largestRequest == RxBytes && bench.open(),
	      "a file goes in pieces that fill the receive buffer");
	writer.cancel();
	(void)await([&] {
		return !writer.inFlight();
	});
}

// The smallest buffers a Batch fits, one item without bytes, and buffers under
// the smallest exchange the capabilities can announce: the connection opens and
// reads Field by Field as it always did, and what does not fit is refused by the
// host.
void tooSmall()
{
	{
		Bench<42, 46> bench;
		bench.passes(bench.batch(repeat(1, command, go)), 1,
		             "the smallest Batch fits the smallest buffers for one");
		check(bench.device->largestRequest == 42 && bench.device->largestReply == 46 &&
		          dev::steps.count == 1,
		      "it filled both");
		bench.refused(
		    [&] {
			    return bench.batch(repeat(2, command, go));
		    },
		    "two such Commands are not sent");
	}
	{
		Bench<37, 41> bench;
		bench.refused(
		    [&] {
			    return bench.readMany(flags(1));
		    },
		    "no ReadMany is sent to a device whose buffers hold none");
		bench.refused(
		    [&] {
			    return bench.batch(repeat(1, read, 0x10000));
		    },
		    "nor a read in a Batch");
	}
	Bench<37, 41> bench;
	bool done = false, right = false;
	const auto submitted = bench.session.readFieldValue(
	    0x10000, [&](const telemetry::integration::dynamic::DynamicResult& result) noexcept {
		    const auto value = result.value.get<std::uint8_t>();
		    right = result.operation.succeeded() && value && value.value == 100;
		    done = true;
	    });
	check(submitted && await([&] {
		      return done;
	      }) &&
	          right && bench.open(),
	      "a Field of its own is still read");
}

// The announced numbers alone, for buffers no connection is made with.
template<std::size_t RxBytes, std::size_t TxBytes>
void numbers(std::uint16_t readRequest, std::uint16_t readReply, std::uint16_t batchRequest,
             std::uint16_t batchReply)
{
	rxNow = RxBytes;
	txNow = TxBytes;
	const auto device = std::make_unique<dev::Device<RxBytes, TxBytes>>();
	const std::array session{std::byte{7}, std::byte{0}, std::byte{0}, std::byte{0}};
	const auto written = device->server.profile().files().write(1, 0, session, true);
	const auto& many = device->server.profile().readManyCapability();
	const auto& batch = device->server.profile().batchCapability();
	check(written.status == resource::Status::Ok && rm::valid(many) && bw::valid(batch),
	      "both capabilities are valid");
	check(many.requestLimit == readRequest && many.replyLimit == readReply &&
	          batch.requestLimit == batchRequest && batch.replyLimit == batchReply,
	      "the numbers");
}

// A profile built by hand announces what it is told, and what it always did
// when it is told nothing.
void byHand()
{
	rxNow = txNow = 0;
	const auto descriptor =
	    std::span<const std::byte>(dev::Device<128, 256>::Server::packedDescriptor);
	const tcp::EncodedProfile plain{descriptor, 1};
	check(plain.batchCapability() == bw::Capability{0, 1, 32, 65535, 65535} &&
	          plain.readManyCapability() == rm::Capability{0, 1, 32, 130, 514},
	      "a profile without limits announces the protocol's");
	const tcp::EncodedProfile batched{descriptor, 1, 8, 96, 224};
	check(batched.batchCapability() == bw::Capability{0, 1, 8, 96, 224} &&
	          batched.readManyCapability() == rm::Capability{0, 1, 32, 130, 514},
	      "the Batch's limits alone leave ReadMany's");
	const tcp::EncodedProfile limited{descriptor, 1, 8, 96, 224, 5, 22, 82};
	check(limited.batchCapability() == bw::Capability{0, 1, 8, 96, 224} &&
	          limited.readManyCapability() == rm::Capability{0, 1, 5, 22, 82},
	      "and ReadMany's own are announced");
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	byHand();
	announced<128, 256>(96, 224, 96, 224);
	announced<512, 2048>(130, 514, 480, 2016);
	announced<65567, 65567>(130, 514, 65535, 65535);
	batchEdge<128, 256>(5, 0);
	batchEdge<512, 2048>(29, 16);
	readManyRequestEdge<128, 256>(23);
	readManyRequestEdge<129, 256>(23);
	readManyReplyEdge();
	readManyWhole();
	longWatch<128, 256>();
	longWatch<512, 2048>();
	longBatch<128, 256>();
	longBatch<512, 2048>();
	filePieces<128, 256>();
	filePieces<512, 2048>();
	tooSmall();
	// The smallest buffers each capability is true for, one byte less of either
	// and the largest a frame's lengths can name.
	numbers<42, 46>(10, 14, 10, 14);
	numbers<41, 2048>(9, 514, 10, 14);
	numbers<2048, 45>(130, 13, 10, 14);
	numbers<38, 42>(6, 10, 10, 14);
	numbers<37, 2048>(6, 10, 10, 14);
	numbers<2048, 41>(6, 10, 10, 14);
	numbers<1, 1>(6, 10, 10, 14);
	numbers<65568, 65568>(130, 514, 65535, 65535);
	numbers<100000, 100000>(130, 514, 65535, 65535);
	std::printf("Limits: %u checks, %u failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
