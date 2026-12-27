// LinkTransport over a link that is not a socket: an in-memory device answered
// by the native TCP profile server. Proves discovery, loss, broken frames,
// deadlines and the medium's name in errors do not depend on TCP. MIT.
#include <integration/qt/ConnectionSession.hpp>
#include <integration/qt/LinkTransport.hpp>
#include <integration/qt/TcpLink.hpp>
#include <integration/tcp/ProfileFramer.hpp>
#include <integration/tcp/Server.hpp>
#include <telemetry/descriptor/Descriptor.hpp>
#include <wire/EncodedWire.hpp>
#include <wire/ReadManyWire.hpp>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QIODevice>
#include <QStringList>
#include <QThread>
#include <atomic>
#include <QTimer>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <vector>
namespace qt = telemetry::integration::qt;
namespace tcp = telemetry::integration::tcp;
namespace ew = telemetry::protocol::encoded;

namespace {
unsigned checks = 0;

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Link channel check %u failed at line %d\n", checks, line);
		std::exit(1);
	}
}

#define CHECK(...) check(bool(__VA_ARGS__), __LINE__)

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

struct Device {
	std::uint32_t read() noexcept
	{
		return 42;
	}
} device;

constexpr telemetry::Model model{
    telemetry::group("test", telemetry::field<&Device::read>("Value", device))};
constexpr telemetry::descriptor::Descriptor descriptor{model};
constexpr auto packed = telemetry::descriptor::packDescriptor<descriptor>();
constexpr std::uint32_t valueId = telemetry::idOf<model, "test/Value">();

// Bytes the transport writes collect in `written`; bytes pushed in are read.
class MemoryDevice final : public QIODevice {
public:
	QByteArray incoming, written;
	unsigned writes = 0;

	bool isSequential() const override
	{
		return true;
	}

	qint64 bytesAvailable() const override
	{
		return incoming.size() + QIODevice::bytesAvailable();
	}

	void push(const QByteArray& bytes)
	{
		incoming += bytes;
		Q_EMIT readyRead();
	}

protected:
	qint64 readData(char* data, qint64 maximum) override
	{
		const auto count = std::min<qint64>(maximum, incoming.size());
		std::memcpy(data, incoming.constData(), static_cast<std::size_t>(count));
		incoming.remove(0, static_cast<qsizetype>(count));
		return count;
	}

	qint64 writeData(const char* data, qint64 bytes) override
	{
		written.append(data, static_cast<qsizetype>(bytes));
		++writes;
		QTimer::singleShot(0, this, [this, bytes] {
			Q_EMIT bytesWritten(bytes);
		});
		return bytes;
	}
};

class FakeLink final : public qt::Link {
public:
	MemoryDevice memory;
	unsigned opens = 0, closes = 0;

	QIODevice& device() noexcept override
	{
		return memory;
	}

	void open() override
	{
		++opens;
		memory.open(QIODevice::ReadWrite | QIODevice::Unbuffered);
		QTimer::singleShot(0, this, [this] {
			if (memory.isOpen())
				Q_EMIT opened();
		});
	}

	void close() override
	{
		++closes;
		memory.close();
		memory.incoming.clear();
		memory.written.clear();
	}

	bool quiescent() const noexcept override
	{
		return !memory.isOpen();
	}

	QString peer() const override
	{
		return memory.isOpen() ? QStringLiteral("memory:1") : QString{};
	}
};

class FakeTransport : public qt::LinkTransport {
public:
	FakeLink* fake;
	QStringList errors;
	QByteArray descriptorBytes;
	// What the session set as the exchange timeout, in order.
	std::vector<int> timeouts;
	// A medium that cannot carry a packet: stage() refuses and refusal() says so.
	bool carries = true;
	// Reports the device's own session, one the session did not ask for.
	bool epoch = false;

	FakeTransport()
	    : qt::LinkTransport(std::make_unique<FakeLink>(), std::make_unique<tcp::ProfileFramer>(),
	                        Options{60000, QStringLiteral("MEMORY")}),
	      fake(static_cast<FakeLink*>(&link()))
	{
		QObject::connect(this, &DeviceTransport::transportError, this,
		                 [this](const QString& message) {
			                 errors << message;
		                 });
		QObject::connect(this, &DeviceTransport::descriptorReceived, this,
		                 [this](const QByteArray& bytes) {
			                 descriptorBytes = bytes;
		                 });
	}

	void say(Texts texts)
	{
		Options options{60000, QStringLiteral("MEMORY")};
		options.texts = std::move(texts);
		setOptions(std::move(options));
	}

	// Where a session would connect it: the memory link, discovered under its ID.
	QString target() const override
	{
		return QStringLiteral("memory:1");
	}

	void open(qt::Opening opening) override
	{
		discover(opening);
	}

	bool epochSession() const noexcept override
	{
		return epoch;
	}

	QByteArray readManyCapability() const override
	{
		auto bytes = LinkTransport::readManyCapability();
		if (!epoch || bytes.isEmpty())
			return bytes;
		auto parsed = telemetry::protocol::encoded::read_many::parseCapability(
		    {reinterpret_cast<const std::byte*>(bytes.constData()),
		     static_cast<std::size_t>(bytes.size())});
		parsed.value.session += 40;
		const auto built = telemetry::protocol::encoded::read_many::writeCapability(
		    {reinterpret_cast<std::byte*>(bytes.data()), static_cast<std::size_t>(bytes.size())},
		    parsed.value);
		CHECK(built.status == telemetry::protocol::encoded::Status::Ok);
		return bytes;
	}

	void setTimeout(int milliseconds) noexcept override
	{
		timeouts.push_back(milliseconds);
		LinkTransport::setTimeout(milliseconds);
	}

protected:
	int packetTimeoutMs(const telemetry::client::Packet&) const noexcept override
	{
		return carries ? -1 : 0;
	}
};

// The device end: answers whatever the transport wrote with the native server.
class Peer {
public:
	std::unique_ptr<tcp::ReadManyProfile> profile;
	std::unique_ptr<tcp::Server> server;
	alignas(32) std::array<std::byte, model.maxScratch()> scratch{};
	telemetry::Workspace workspace{scratch};
	std::array<std::byte, 8192> rx{}, tx{};
	bool silent = false;
	QByteArray pending;

	Peer()
	{
		profile = std::make_unique<tcp::ReadManyProfile>(packed, descriptor.fingerprint());
		server = std::make_unique<tcp::Server>(model.view(), workspace, *profile, rx, tx);
	}

	void serve(MemoryDevice& memory)
	{
		pending += memory.written;
		memory.written.clear();
		QByteArray replies;
		while (!pending.isEmpty()) {
			const auto result =
			    server->receive({reinterpret_cast<const std::byte*>(pending.constData()),
			                     static_cast<std::size_t>(pending.size())});
			pending.remove(0, static_cast<qsizetype>(result.consumed));
			if (result.status == tcp::Status::NeedMore)
				break;
			const auto bytes = server->reply();
			if (!silent)
				replies.append(reinterpret_cast<const char*>(bytes.data()),
				               static_cast<qsizetype>(bytes.size()));
			server->releaseReply();
		}
		if (!replies.isEmpty())
			memory.push(replies);
	}
};

bool discovered(FakeTransport& transport, Peer& peer)
{
	return await([&] {
		if (transport.fake->memory.isOpen())
			peer.serve(transport.fake->memory);
		return transport.ready() || !transport.errors.isEmpty();
	});
}

void discovery()
{
	FakeTransport transport;
	Peer peer;
	CHECK(transport.locallyQuiescent() && transport.peerAddress().isEmpty());
	transport.setWriteChunkBytes(1);
	transport.open(qt::Opening::encoded(5));
	CHECK(!transport.ready() && transport.fake->opens == 1);
	CHECK(discovered(transport, peer));
	CHECK(transport.ready() && transport.errors.isEmpty());
	CHECK(await([&] {
		return !transport.descriptorBytes.isEmpty();
	}));
	CHECK(transport.descriptorBytes == QByteArray(reinterpret_cast<const char*>(packed.data()),
	                                              static_cast<qsizetype>(packed.size())));
	CHECK(!transport.readManyCapability().isEmpty() && transport.batchCapability().isEmpty());
	CHECK(transport.peerAddress() == QStringLiteral("memory:1"));
	// Chunked to one byte: every request went out a byte per write.
	CHECK(transport.fake->memory.writes > 3 * 8);
	CHECK(transport.canStage() && !transport.locallyQuiescent());
	transport.close();
	CHECK(!transport.ready() && transport.locallyQuiescent() && transport.fake->closes >= 2);
	CHECK(transport.readManyCapability().isEmpty());
}

void loss()
{
	FakeTransport transport;
	Peer peer;
	transport.open(qt::Opening::descriptorOnly());
	CHECK(discovered(transport, peer) && transport.ready());
	// The link reports its loss more than once; the transport reports it once.
	Q_EMIT transport.fake->lost(QStringLiteral("memory link gone"));
	Q_EMIT transport.fake->lost(QStringLiteral("memory link gone again"));
	CHECK(!transport.ready() && transport.locallyQuiescent());
	CHECK(await([&] {
		return !transport.errors.isEmpty();
	}));
	QCoreApplication::processEvents();
	CHECK(transport.errors == QStringList{QStringLiteral("memory link gone")});
}

void brokenFrame()
{
	FakeTransport transport;
	Peer peer;
	transport.open(qt::Opening::descriptorOnly());
	CHECK(discovered(transport, peer) && transport.ready());
	transport.fake->memory.push(QByteArray(48, '\x5a'));
	CHECK(await([&] {
		return !transport.errors.isEmpty();
	}));
	CHECK(transport.errors == QStringList{QStringLiteral("Malformed or oversized MEMORY frame")});
	CHECK(!transport.ready() && transport.locallyQuiescent());
}

// A medium says its failures in words of its own, which may change while it is
// connected: what it calls them can depend on what the device has said.
void ownWords()
{
	const auto fails = [](const auto& prepare, const QByteArray& bytes) {
		FakeTransport transport;
		Peer peer;
		transport.open(qt::Opening::descriptorOnly());
		CHECK(discovered(transport, peer) && transport.ready());
		prepare(transport);
		transport.fake->memory.push(bytes);
		CHECK(await([&] {
			return !transport.errors.isEmpty();
		}));
		return transport.errors.value(0);
	};
	const auto broken = fails(
	    [](FakeTransport& transport) {
		    FakeTransport::Texts texts;
		    texts.malformedFrame = QStringLiteral("cannot be read");
		    transport.say(texts);
	    },
	    QByteArray(48, '\x5a'));
	CHECK(broken == QStringLiteral("cannot be read"));
	// A whole frame for a device that is used for its files alone.
	std::array<std::byte, telemetry::protocol::encoded::headerBytes> reply{};
	telemetry::protocol::encoded::Header header;
	header.reply = true;
	header.session = 1;
	header.requestId = 1;
	CHECK(telemetry::protocol::encoded::writeHeader(reply, header) ==
	      telemetry::protocol::encoded::Status::Ok);
	const QByteArray frame(reinterpret_cast<const char*>(reply.data()), qsizetype(reply.size()));
	const auto filesOnly = [&](const QString& said) {
		return fails(
		    [&](FakeTransport& transport) {
			    CHECK(transport.restrictToFiles());
			    if (said.isEmpty())
				    return;
			    FakeTransport::Texts texts;
			    texts.unsolicitedFrame = said;
			    transport.say(texts);
		    },
		    frame);
	};
	CHECK(filesOnly({}) == QStringLiteral("Unsolicited bytes from a files-only device"));
	CHECK(filesOnly(QStringLiteral("nobody asked")) == QStringLiteral("nobody asked"));
}

void deadline()
{
	FakeTransport transport;
	Peer peer;
	peer.silent = true;
	transport.setTimeout(50);
	transport.open(qt::Opening::descriptorOnly());
	CHECK(discovered(transport, peer));
	CHECK(transport.errors == QStringList{QStringLiteral("MEMORY exchange timed out")});
	CHECK(!transport.ready() && transport.locallyQuiescent());
}

telemetry::client::Packet readRequest(std::uint32_t session, std::uint32_t id,
                                      std::array<std::byte, ew::headerBytes>& storage)
{
	ew::Header header;
	header.session = session;
	header.requestId = id;
	header.endpoint = valueId;
	header.expectedResponseBytes = 4;
	CHECK(ew::writeHeader(storage, header) == ew::Status::Ok);
	telemetry::client::Packet packet{};
	packet.bytes = storage;
	packet.session = session;
	packet.requestId = id;
	return packet;
}

// F8: an exchange waits as long as its request's own time limit, not as long as
// the exchange timeout; the exchange timeout bounds what carries no request.
void requestDeadline()
{
	std::array<std::byte, ew::headerBytes> storage{};
	{
		FakeTransport transport;
		Peer peer;
		transport.setTimeout(50);
		transport.open(qt::Opening::encoded(5));
		CHECK(discovered(transport, peer) && transport.ready());
		peer.silent = true;
		auto packet = readRequest(5, 1, storage);
		packet.timeoutMs = 700;
		CHECK(transport.stage(packet) && transport.sendStaged());
		QElapsedTimer waited;
		waited.start();
		CHECK(!await(
		    [&] {
			    return !transport.errors.isEmpty();
		    },
		    350));
		CHECK(await([&] {
			return !transport.errors.isEmpty();
		}));
		// Never before the request's own limit: a coarse timer could fire early.
		CHECK(waited.elapsed() >= 700);
		CHECK(transport.errors == QStringList{QStringLiteral("MEMORY exchange timed out")});
	}
	{
		// A request that carries no time limit keeps the exchange timeout.
		FakeTransport transport;
		Peer peer;
		transport.setTimeout(50);
		transport.open(qt::Opening::encoded(5));
		CHECK(discovered(transport, peer) && transport.ready());
		peer.silent = true;
		CHECK(transport.stage(readRequest(5, 1, storage)) && transport.sendStaged());
		QElapsedTimer waited;
		waited.start();
		CHECK(await([&] {
			return !transport.errors.isEmpty();
		}));
		CHECK(waited.elapsed() < 500);
	}
}

// F9: a medium that cannot carry a packet says so, and stage() refuses it.
void unsupportedPacket()
{
	std::array<std::byte, ew::headerBytes> storage{};
	FakeTransport transport;
	Peer peer;
	transport.open(qt::Opening::encoded(5));
	CHECK(discovered(transport, peer) && transport.ready());
	const auto packet = readRequest(5, 1, storage);
	CHECK(transport.refusal(packet).isEmpty());
	transport.carries = false;
	CHECK(!transport.refusal(packet).isEmpty());
	CHECK(!transport.stage(packet) && transport.canStage());
}

// F7 and F9 as a session meets them.
void sessionLimits()
{
	const std::array<std::uint32_t, 1> ids{0};
	auto given = std::make_unique<FakeTransport>();
	auto* transport = given.get();
	Peer peer;
	qt::ConnectionSession session;
	// Nothing set: the transport's own budget decides, as the serial line's does.
	CHECK(session.connectTransport(std::move(given)));
	CHECK(!transport->timeouts.empty() && transport->timeouts.back() == 0);
	session.setExchangeTimeout(2500);
	CHECK(transport->timeouts.back() == 2500);
	session.setExchangeTimeout(0);
	CHECK(transport->timeouts.back() == 0);
	CHECK(await([&] {
		if (transport->fake->memory.isOpen())
			peer.serve(transport->fake->memory);
		return session.ready() || !session.lastError().isEmpty();
	}));
	CHECK(session.ready());
	// A packet the medium cannot carry is refused at once, and the one behind
	// it is not held up.
	transport->carries = false;
	int refused = -1, served = -1;
	QElapsedTimer waited;
	waited.start();
	CHECK(session.readMany(
	    ids, [&](const telemetry::integration::read_many::ReadManyResult& r) noexcept {
		    refused = static_cast<int>(r.operation.status);
	    }));
	CHECK(await(
	    [&] {
		    return refused >= 0;
	    },
	    3000));
	CHECK(waited.elapsed() < 2000);
	CHECK(refused == static_cast<int>(telemetry::client::Status::Unsupported));
	CHECK(session.ready() && !session.recoveryRequired());
	transport->carries = true;
	CHECK(session.readMany(
	    ids, [&](const telemetry::integration::read_many::ReadManyResult& r) noexcept {
		    served = static_cast<int>(r.operation.status);
	    }));
	CHECK(await([&] {
		if (transport->fake->memory.isOpen())
			peer.serve(transport->fake->memory);
		return served >= 0;
	}));
	CHECK(served == static_cast<int>(telemetry::client::Status::Ok));
	session.disconnect();
}

// F11: the reader stops at its bound and the owner must wake it when it reads.
// Whichever order the reader's last fill and the owner's release come in, the
// wake-up is not lost. The model below is the owner's earlier two steps (read
// the count, then subtract) with the reader's fill injected between them: the
// order that lost it.
void readerWakeUp()
{
	constexpr qint64 bound = 100;
	{
		// The earlier code, the reader filling to the bound between its steps.
		std::atomic<qint64> unread{bound - 10};
		const bool wasFull = unread.load() >= bound;
		unread = bound; // The reader fills up and stops.
		unread -= 10;
		CHECK(!wasFull && unread == bound - 10); // Stopped below the bound, nobody woken.
	}
	{
		// The same order against the code as it is: woken.
		std::atomic<qint64> unread{bound};
		CHECK(qt::detail::releaseUnread(unread, bound, 10) && unread == bound - 10);
	}
	{
		// The reader fills after the release: it finds room itself, nobody to wake.
		std::atomic<qint64> unread{bound - 10};
		CHECK(!qt::detail::releaseUnread(unread, bound, 10) && unread == bound - 20);
	}
	{
		// An unbounded reader never stops.
		std::atomic<qint64> unread{1000};
		CHECK(!qt::detail::releaseUnread(unread, 0, 10) && unread == 990);
	}
}

// F12: the session does not open a serial device that chooses its own session,
// and says so instead of blaming the capability.
void epochProfile()
{
	auto given = std::make_unique<FakeTransport>();
	auto* transport = given.get();
	transport->epoch = true;
	Peer peer;
	qt::ConnectionSession session;
	CHECK(session.connectTransport(std::move(given)));
	CHECK(await([&] {
		if (transport->fake->memory.isOpen())
			peer.serve(transport->fake->memory);
		return session.ready() || !session.lastError().isEmpty() ||
		       !session.limitationText().isEmpty();
	}));
	const auto words = session.lastError() + session.limitationText();
	CHECK(words.contains(QStringLiteral("does not open")) &&
	      words.contains(QStringLiteral("epoch profile")));
	CHECK(!words.contains(QStringLiteral("does not match")));
	session.disconnect();
}

void refusal()
{
	FakeTransport transport;
	transport.open(qt::Opening::encoded(0)); // Refused without opening.
	CHECK(await([&] {
		return !transport.errors.isEmpty();
	}));
	CHECK(transport.errors ==
	      QStringList{QStringLiteral("Optional Encoded discovery requires a nonzero session")});
	CHECK(transport.fake->opens == 0 && transport.locallyQuiescent());
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	discovery();
	loss();
	brokenFrame();
	ownWords();
	deadline();
	requestDeadline();
	readerWakeUp();
	unsupportedPacket();
	sessionLimits();
	epochProfile();
	refusal();
	std::printf("Link channel: %u checks, 0 failures\n", checks);
	return 0;
}
