// A program with a loop of its own on the transport, as doc/client/QtTransport.md shows it,
// that gives a packet again under the number it had. The device refuses such a number, and
// that alone keeps a write from being done twice. MIT.
#include "Bench.hpp"
#include "Device.hpp"

#include <integration/encoded/RetryingBackend.hpp>
#include <wire/BatchWire.hpp>
#include <QtCore/QCoreApplication>
#include <array>
#include <cstring>
#include <optional>
#include <random>

namespace lost_answers {
namespace {
namespace en = telemetry::integration::encoded;
namespace ew = telemetry::protocol::encoded;
using Bytes = std::vector<std::byte>;

// Their places in the Model of Device.cpp.
constexpr std::uint32_t readingField = 0, levelField = 3, startCommand = 0, askService = 0;

Bytes request(ew::Operation operation, std::uint32_t session, std::uint32_t number,
              std::uint32_t endpoint, std::uint32_t expects, cl::Input payload = {})
{
	Bytes bytes(ew::headerBytes + payload.size());
	ew::Header header{};
	header.operation = operation;
	header.session = session;
	header.requestId = number;
	header.endpoint = endpoint;
	header.expectedResponseBytes = expects;
	const auto built = ew::write(bytes, header, payload);
	if (!built)
		qFatal("The request could not be built");
	return bytes;
}

std::array<std::byte, 4> number4(std::uint32_t value)
{
	std::array<std::byte, 4> bytes{};
	for (unsigned i = 0; i < 4; ++i)
		bytes[i] = std::byte(value >> (8 * i));
	return bytes;
}

struct Change {
	const char* name;
	std::function<Bytes(std::uint32_t session, std::uint32_t number)> build;
	std::function<unsigned(const Done&)> done;
};

std::vector<Change> changesByHand()
{
	return {{"a write",
	         [](std::uint32_t session, std::uint32_t number) {
		         return request(ew::Operation::FieldWrite, session, number, levelField, 0,
		                        number4(0x3f800000));
	         },
	         [](const Done& done) {
		         return done.writes.load();
	         }},
	        {"a Command",
	         [](std::uint32_t session, std::uint32_t number) {
		         return request(ew::Operation::Command, session, number, startCommand, 0);
	         },
	         [](const Done& done) {
		         return done.commands.load();
	         }},
	        {"a Service",
	         [](std::uint32_t session, std::uint32_t number) {
		         return request(ew::Operation::Service, session, number, askService, 4, number4(1));
	         },
	         [](const Done& done) {
		         return done.services.load();
	         }},
	        {"a reading",
	         [](std::uint32_t session, std::uint32_t number) {
		         return request(ew::Operation::FieldRead, session, number, readingField, 4);
	         },
	         [](const Done& done) {
		         return done.reads.load();
	         }}};
}

// The transport, and what came of it.
struct Program {
	explicit Program(Line& line, int timeoutMs) : transport(line.transport())
	{
		transport->setTimeout(timeoutMs);
		QObject::connect(transport.get(), &qt::DeviceTransport::descriptorReceived, [this] {
			open = true;
		});
		QObject::connect(transport.get(), &qt::DeviceTransport::packetReceived,
		                 [this](const QByteArray& bytes, quint32 session, quint32 number, qint64) {
			                 came = number;
			                 if (onReply)
				                 onReply(bytes, session, number);
		                 });
		QObject::connect(transport.get(), &qt::DeviceTransport::packetAccepted,
		                 [this](quint32 session, quint32 number) {
			                 if (onAccepted)
				                 onAccepted(session, number);
		                 });
		QObject::connect(transport.get(), &qt::DeviceTransport::transportError,
		                 [this](const QString&) {
			                 open = false;
			                 ended = true;
		                 });
	}

	bool begin(std::uint32_t with)
	{
		session = with;
		open = ended = false;
		transport->open(qt::Opening::encoded(with));
		return await([this] {
			       return open || ended;
		       }) &&
		       open;
	}

	// Whether the answer to this number came.
	bool give(const Bytes& bytes, std::uint32_t number, int waitMs)
	{
		came = 0;
		cl::Packet packet{bytes, session, number};
		if (!await([this] {
			    return transport->canStage();
		    }) ||
		    !transport->stage(packet) || !transport->sendStaged())
			return false;
		return await(
		           [&] {
			           return came == number || ended;
		           },
		           waitMs) &&
		       came == number;
	}

	std::unique_ptr<qt::SessionTransport> transport;
	std::function<void(const QByteArray&, quint32, quint32)> onReply;
	std::function<void(quint32, quint32)> onAccepted;
	std::uint32_t session = 0, came = 0;
	bool open = false, ended = false;
};

void checkTwice(bool tcp, bool afterALoss, const Change& change)
{
	const auto what = std::string(change.name) + " given twice" + (tcp ? " over TCP" : "") +
	                  (afterALoss ? ", behind a lost answer" : "");
	const auto line = tcp ? makeTcpLine() : makeSerialLine();
	Program loop(*line, 2000);
	CHECK(loop.begin(7), what + ": opened");
	std::uint32_t number = 0;
	if (afterALoss) {
		// A probe and a repeat take numbers of their own, so the next one goes out under another.
		line->play({[n = 0](const Frame& f) mutable {
			            return !f.toDevice && !f.probe && n++ == 0 ? Fate::Lost : Fate::Passes;
		            },
		            {}});
		++number;
		CHECK(
		    loop.give(request(ew::Operation::FieldRead, 7, number, readingField, 4), number, 5000),
		    what + ": the reading before");
	}
	const auto before = change.done(line->done());
	const auto first = ++number;
	CHECK(loop.give(change.build(7, first), first, 2000) && change.done(line->done()) == before + 1,
	      what + ": the first time");
	const bool answered = loop.give(change.build(7, first), first, 400);
	const auto times = change.done(line->done()) - before;
	CHECK(!answered && times == 1, what + ": done " + std::to_string(times) + " times");
}

// An older one than the last, and the last one behind it.
void checkOlder(const Change& change)
{
	const auto line = makeSerialLine();
	Program loop(*line, 2000);
	CHECK(loop.begin(7), "opened");
	line->play({[n = 0](const Frame& f) mutable {
		            return !f.toDevice && !f.probe && n++ == 0 ? Fate::Lost : Fate::Passes;
	            },
	            {}});
	CHECK(loop.give(request(ew::Operation::FieldRead, 7, 1, readingField, 4), 1, 5000),
	      "the reading before");
	const auto before = change.done(line->done());
	CHECK(loop.give(change.build(7, 2), 2, 2000) && loop.give(change.build(7, 3), 3, 2000) &&
	          change.done(line->done()) == before + 2,
	      std::string(change.name) + ": two of them");
	const bool answered = loop.give(change.build(7, 2), 2, 200);
	const auto times = change.done(line->done()) - before;
	CHECK(!answered && times == 2, std::string(change.name) + ": an older one again was done " +
	                                   std::to_string(times) + " times in all");
}

// Bytes with another number than the one they are given under are the program's own doing: they
// go out as they are, and the device judges them.
void checkForeign()
{
	const auto line = makeSerialLine();
	Program loop(*line, 2000);
	CHECK(loop.begin(7), "opened");
	line->play({[n = 0](const Frame& f) mutable {
		            return !f.toDevice && !f.probe && n++ == 0 ? Fate::Lost : Fate::Passes;
	            },
	            {}});
	CHECK(loop.give(request(ew::Operation::FieldRead, 7, 1, readingField, 4), 1, 5000),
	      "the reading before");
	std::vector<std::uint32_t> went;
	line->play({[&went](const Frame& f) {
		            if (f.toDevice)
			            went.push_back(f.number);
		            return Fate::Passes;
	            },
	            {}});
	(void)loop.give(request(ew::Operation::FieldRead, 7, 40, readingField, 4), 2, 200);
	CHECK(went == std::vector<std::uint32_t>{40}, "bytes with a number of their own went out as " +
	                                                  std::to_string(went.empty() ? 0 : went[0]));
}

// The SDK's own backend that sends a packet again when no answer came in time. Its answers come
// about when it does so, and some are lost.
void checkRetrying(bool tcp)
{
	constexpr unsigned wanted = 200;
	const auto line = tcp ? makeTcpLine() : makeSerialLine();
	Program loop(*line, 300);
	QElapsedTimer since;
	since.start();
	std::array<std::byte, 256> tx{}, rx{};
	en::RetryingEncodedBackend backend{
	    tx,
	    rx,
	    cl::Clock{&since,
	              +[](void* clock) noexcept {
		              return std::uint32_t(static_cast<QElapsedTimer*>(clock)->elapsed());
	              }},
	    {.replyTimeoutMs = 20, .maxRetries = 3}};
	loop.onAccepted = [&](quint32 session, quint32 number) {
		(void)backend.onSendAccepted(session, number);
	};
	loop.onReply = [&](const QByteArray& bytes, quint32 session, quint32 number) {
		(void)backend.onReply(
		    {reinterpret_cast<const std::byte*>(bytes.constData()), std::size_t(bytes.size())},
		    session, number);
	};
	const auto pump = [&] {
		backend.process(std::uint32_t(since.elapsed()));
		const auto packet = backend.nextPacket();
		if (!packet || !loop.transport->canStage() || !loop.transport->stage(packet))
			return;
		if (!backend.prepareHandoff(packet.session, packet.requestId) ||
		    !loop.transport->sendStaged())
			loop.transport->discardStaged();
	};
	std::uint32_t session = 1;
	const auto begin = [&] {
		line->play({});
		const bool opened = loop.begin(session) && backend.openSession(session);
		// From here on, for the opening asks nothing again.
		line->play({[random = std::minstd_rand{session}](const Frame& f) mutable {
			            return !f.toDevice && random() % 40 == 0 ? Fate::Lost : Fate::Passes;
		            },
		            [random = std::minstd_rand{session + 99}](const Frame&) mutable {
			            return 12 + int(random() % 16);
		            }});
		return opened;
	};
	CHECK(begin(), "the retrying backend's connection");
	unsigned asked = 0, good = 0, connections = 1;
	for (; asked < wanted; ++asked) {
		// Each another value, so that the device knows one that it has already.
		const auto value = float(asked + 1);
		std::array<std::byte, 4> payload{};
		std::memcpy(payload.data(), &value, 4);
		if (backend.start({cl::Operation::FieldWrite, levelField, payload, 0},
		                  std::uint32_t(since.elapsed())) != cl::Status::Ok) {
			CHECK(false, "a write was not taken");
			break;
		}
		(void)await(
		    [&] {
			    // Once in each turn behind what came, as a program's own timer may fall.
			    QMetaObject::invokeMethod(loop.transport.get(), pump, Qt::QueuedConnection);
			    return backend.completed() || loop.ended;
		    },
		    5000, lost_answers::Loop::Runs);
		if (!backend.completed())
			backend.cancel(cl::Status::TransportError);
		good += backend.completed() && backend.result().succeeded();
		backend.releaseResult();
		if (!loop.ended && backend.ready())
			continue;
		loop.transport->close();
		(void)backend.confirmSessionClosed(session);
		++session;
		++connections;
		if (!begin()) {
			CHECK(false, "the next connection");
			break;
		}
	}
	const auto& done = line->done();
	const auto what = std::string("RetryingEncodedBackend") + (tcp ? " over TCP: " : ": ") +
	                  std::to_string(asked) + " writes asked for, " + std::to_string(done.writes) +
	                  " done, " + std::to_string(done.writtenAgain) + " of them again, " +
	                  std::to_string(good) + " good, " + std::to_string(connections) +
	                  " connections";
	CHECK(done.writtenAgain == 0 && done.writes <= asked && done.writes >= good, what);
	CHECK(good > wanted / 4, what + ": too few to say anything");
}
} // namespace

void checkRetries()
{
	for (const auto& change : changesByHand()) {
		checkTwice(false, false, change);
		checkTwice(false, true, change);
		checkTwice(true, false, change);
		checkOlder(change);
	}
	checkForeign();
	checkRetrying(false);
	checkRetrying(true);
}
} // namespace lost_answers
