// Device-pushed values over the real TCP transport and the native server: a
// subscription written through subscribe.bin, then pushes between replies,
// just before an Encoded and a Resource reply, joined after a Resource reply,
// and one still arriving when the host sends its next Resource request. Every
// push reaches pushReceived() and the Subscriber; none reaches the request
// backend, and every request still completes. MIT.
#include <integration/encoded/Backend.hpp>
#include <integration/encoded/Subscriber.hpp>
#include <integration/encoded/Subscription.hpp>
#include <integration/qt/TcpTransport.hpp>
#include <integration/tcp/Server.hpp>
#include <resource/BytesFile.hpp>
#include <resource/protocol/Packets.hpp>
#include <telemetry/Telemetry.hpp>
#include <telemetry/descriptor/Descriptor.hpp>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <vector>
namespace qt = telemetry::integration::qt;
namespace tcp = telemetry::integration::tcp;
namespace en = telemetry::integration::encoded;
namespace sw = telemetry::protocol::encoded::subscribe;
namespace cl = telemetry::client;
namespace rc = resource::protocol::client;

namespace {
unsigned checks = 0;

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Push check %u failed at line %d\n", checks, line);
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

void settle(int milliseconds)
{
	(void)await(
	    [] {
		    return false;
	    },
	    milliseconds);
}

std::uint32_t value = 42;
constexpr telemetry::Model model{telemetry::group("test", telemetry::field("Value", value))};
constexpr telemetry::descriptor::Descriptor descriptor{model};
constexpr auto packed = telemetry::descriptor::packDescriptor<descriptor>();
constexpr auto valueId = telemetry::idOf<model, "test/Value">();
const resource::BytesFile descriptorFile{packed};

QByteArray bytesOf(std::span<const std::byte> bytes)
{
	return {reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size())};
}

std::span<const std::byte> spanOf(const QByteArray& bytes)
{
	return {reinterpret_cast<const std::byte*>(bytes.constData()),
	        static_cast<std::size_t>(bytes.size())};
}

// The device: the Server with subscribe.bin in its files and the push endpoint
// beside it. A push goes out when the test asks, and the next reply can carry
// one just before or just after it.
class Peer {
public:
	enum class Around : std::uint8_t {
		Plain,      // the reply alone
		PushBefore, // a push, then the reply, in one write
		PushAfter,  // the reply, then a push, in one write
		RestFirst   // the rest of a push already half sent, then the reply
	};

	QTcpServer listener;
	QPointer<QTcpSocket> socket;
	alignas(32) std::array<std::byte, model.maxScratch()> scratch{};
	telemetry::Workspace workspace{scratch};
	std::array<std::byte, sw::defaultPushBytes> pushBuffer{};
	alignas(32) std::array<std::byte, 256> pushScratch{};
	telemetry::Workspace pushWorkspace{pushScratch};
	en::SubscriptionEndpoint endpoint{model.view(), pushBuffer, pushWorkspace};
	decltype(resource::filesystem(resource::file("/telemetry/descriptor.bin", descriptorFile),
	                              endpoint.file())) files =
	    resource::filesystem(resource::file("/telemetry/descriptor.bin", descriptorFile),
	                         endpoint.file());
	std::unique_ptr<tcp::Server> server;
	std::array<std::byte, 8192> rx{}, tx{};
	QByteArray pending, rest;
	Around around = Around::Plain;
	std::uint32_t clock = 0;
	unsigned sent = 0;

	Peer()
	{
		CHECK(endpoint.valid());
		CHECK(listener.listen(QHostAddress::LocalHost, 0));
		QObject::connect(&listener, &QTcpServer::newConnection, &listener, [this] {
			auto* candidate = listener.nextPendingConnection();
			socket = candidate;
			server = std::make_unique<tcp::Server>(model.view(), workspace, files.view(), rx, tx);
			QObject::connect(candidate, &QTcpSocket::readyRead, &listener, [this] {
				read();
			});
		});
	}

	~Peer()
	{
		if (socket) {
			QObject::disconnect(socket, nullptr, &listener, nullptr);
			socket->abort();
		}
	}

	// The push due now, as the application's loop would send it; the device's
	// clock moves past the period each time.
	QByteArray push()
	{
		endpoint.bind(server->session());
		clock += 100;
		const auto frame = bytesOf(endpoint.pump(clock, true));
		if (!frame.isEmpty())
			++sent;
		return frame;
	}

	void sendPush()
	{
		const auto frame = push();
		CHECK(!frame.isEmpty());
		socket->write(frame);
	}

	// The first half of a push now; the rest goes ahead of the next reply.
	void sendHalfPush()
	{
		const auto frame = push();
		CHECK(frame.size() > 2);
		const auto half = frame.size() / 2;
		socket->write(frame.left(half));
		rest = frame.mid(half);
		around = Around::RestFirst;
	}

	void read()
	{
		pending += socket->readAll();
		while (!pending.isEmpty()) {
			// A subscription belongs to the session its write arrives on.
			endpoint.bind(server->session());
			const auto result = server->receive(spanOf(pending));
			pending.remove(0, static_cast<qsizetype>(result.consumed));
			if (result.status == tcp::Status::NeedMore)
				break;
			CHECK(result.status == tcp::Status::Ready);
			auto out = bytesOf(server->reply());
			server->releaseReply();
			switch (around) {
				case Around::Plain:
					break;
				case Around::PushBefore:
					out.prepend(push());
					break;
				case Around::PushAfter:
					out.append(push());
					break;
				case Around::RestFirst:
					out.prepend(rest);
					rest.clear();
					break;
			}
			around = Around::Plain;
			socket->write(out);
		}
	}
};

QElapsedTimer clockSource;

std::uint32_t now(void*) noexcept
{
	return static_cast<std::uint32_t>(clockSource.elapsed());
}

// The owner loop of a port, as in Resource.cpp, with a Subscriber on the
// transport's pushes. A push given to the backend would end the request it
// waits for, so any that reached packetReceived() is counted as a fault.
class Owner {
public:
	qt::TcpTransport transport;
	std::array<std::byte, 65568> txStorage{}, rxStorage{};
	cl::Clock clock{nullptr, &now};
	en::EncodedBackend backend{txStorage, rxStorage, clock, 5000, false, false, true};
	en::Subscriber subscriber;
	bool discovered = false;
	QString error;
	unsigned pushes = 0, taken = 0, misrouted = 0, unstamped = 0;
	std::uint32_t lastValue = 0, lastSequence = 0, missed = 0;

	Owner()
	{
		QObject::connect(&transport, &qt::DeviceTransport::descriptorReceived, &transport,
		                 [this](const QByteArray&) {
			                 discovered = true;
		                 });
		QObject::connect(&transport, &qt::DeviceTransport::packetAccepted, &transport,
		                 [this](quint32 session, quint32 id) {
			                 (void)backend.onSendAccepted(session, id);
		                 });
		QObject::connect(&transport, &qt::DeviceTransport::packetReceived, &transport,
		                 [this](const QByteArray& bytes, quint32 session, quint32 id) {
			                 if (en::Subscriber::isPush(spanOf(bytes)))
				                 ++misrouted;
			                 (void)backend.onReply(spanOf(bytes), session, id);
		                 });
		QObject::connect(&transport, &qt::DeviceTransport::pushReceived, &transport,
		                 [this](const QByteArray& bytes, qint64 arrivalNs) {
			                 ++pushes;
			                 if (arrivalNs <= 0)
				                 ++unstamped;
			                 const auto event = subscriber.onPush(spanOf(bytes));
			                 if (event.status != en::PushStatus::Ok || event.items.count != 1)
				                 return;
			                 const auto item = *event.items.begin();
			                 if (item.id != valueId || item.payload.size() != 4)
				                 return;
			                 std::memcpy(&lastValue, item.payload.data(), 4);
			                 lastSequence = event.sequence;
			                 missed += event.missed;
			                 ++taken;
		                 });
		QObject::connect(&transport, &qt::DeviceTransport::transportError, &transport,
		                 [this](const QString& text) {
			                 error = text;
		                 });
	}

	void pump()
	{
		backend.process(now(nullptr));
		const auto packet = backend.nextPacket();
		if (packet && transport.canStage() && transport.stage(packet)) {
			if (backend.prepareHandoff(packet.session, packet.requestId))
				CHECK(transport.sendStaged());
			else
				transport.discardStaged();
		}
	}

	std::optional<std::vector<std::byte>> run(cl::RequestView request)
	{
		if (backend.start(request, now(nullptr)) != cl::Status::Ok)
			return std::nullopt;
		CHECK(await([&] {
			pump();
			return backend.completed();
		}));
		const auto result = backend.result();
		std::optional<std::vector<std::byte>> bytes;
		if (result.status == cl::Status::Ok)
			bytes.emplace(result.payload.begin(), result.payload.end());
		backend.releaseResult();
		return bytes;
	}

	std::uint32_t fieldRead()
	{
		const auto bytes = run({cl::Operation::FieldRead, 0, {}, 4});
		CHECK(bytes && bytes->size() == 4);
		std::uint32_t read = 0;
		if (bytes && bytes->size() == 4)
			std::memcpy(&read, bytes->data(), 4);
		return read;
	}

	bool stat(resource::FileIndex index)
	{
		std::array<std::byte, resource::protocol::wire::statRequestSize> request{};
		CHECK(rc::makeStat(request, index).status == rc::BuildStatus::Ok);
		const auto reply =
		    run({cl::Operation::Resource, 0, request,
		         static_cast<std::uint32_t>(resource::protocol::wire::statReplySize)});
		const auto parsed = rc::parseStat(reply ? std::span<const std::byte>{*reply}
		                                        : std::span<const std::byte>{});
		return parsed && parsed.response.status == resource::Status::Ok;
	}

	// The subscription's write due now, through the backend as any Resource
	// request; what the Subscriber is told follows the device's reply.
	bool writeDue(std::uint32_t at)
	{
		const auto packet = subscriber.due(at);
		if (packet.empty())
			return false;
		const auto bytes = packet.size() - resource::protocol::wire::writeRequestHeaderSize;
		const auto reply =
		    run({cl::Operation::Resource, 0, packet,
		         static_cast<std::uint32_t>(resource::protocol::wire::writeReplySize)});
		const auto parsed = rc::parseWrite(
		    reply ? std::span<const std::byte>{*reply} : std::span<const std::byte>{}, bytes);
		if (!parsed || parsed.response.status != resource::Status::Ok) {
			subscriber.refused();
			return false;
		}
		subscriber.sent(at);
		return true;
	}
};

void stream()
{
	Peer peer;
	Owner owner;
	owner.transport.setTarget(QStringLiteral("127.0.0.1"), peer.listener.serverPort());
	owner.transport.open(qt::Opening::descriptorOnly());
	CHECK(await([&] {
		return owner.discovered || !owner.error.isEmpty();
	}));
	CHECK(owner.discovered && owner.transport.ready());
	CHECK(owner.backend.openSession(1));
	// An Encoded request first gives the server the connection's session.
	CHECK(owner.fieldRead() == 42);

	// subscribe.bin is the second file; Every 10 ms, a lease of 10 s.
	const std::array<std::uint32_t, 1> ids{valueId};
	CHECK(owner.subscriber.start({.mode = sw::Mode::Every, .periodMs = 10, .leaseMs = 10000}, ids,
	                             1, 1));
	CHECK(owner.writeDue(0));
	CHECK(peer.endpoint.active() && owner.subscriber.running());

	// Between replies.
	peer.sendPush();
	CHECK(await([&] {
		return owner.taken == 1;
	}));
	CHECK(owner.lastValue == 42 && owner.lastSequence == 1);

	// Just before an Encoded reply: the request still completes with its own.
	value = 43;
	peer.around = Peer::Around::PushBefore;
	CHECK(owner.fieldRead() == 43);
	CHECK(await([&] {
		return owner.taken == 2;
	}));
	CHECK(owner.lastValue == 43);

	// Just before a Resource reply: the push is framed while a Resource reply
	// is awaited, and the reply after it still answers the request.
	peer.around = Peer::Around::PushBefore;
	CHECK(owner.stat(0));
	CHECK(await([&] {
		return owner.taken == 3;
	}));

	// Joined after a Resource reply: what follows the reply is framed as Encoded.
	peer.around = Peer::Around::PushAfter;
	CHECK(owner.stat(1));
	CHECK(await([&] {
		return owner.taken == 4;
	}));
	CHECK(owner.fieldRead() == 43); // and the framer is back on Encoded replies

	// Half a push in the framer when the renewal is sent: the switch to the
	// Resource reply waits for the push's end instead of breaking the stream.
	peer.sendHalfPush();
	settle(100);
	CHECK(owner.taken == 4 && owner.error.isEmpty());
	CHECK(owner.writeDue(5000)); // half the lease: the renewal is due
	CHECK(await([&] {
		return owner.taken == 5;
	}));
	CHECK(peer.endpoint.active() && owner.fieldRead() == 43);

	// Several pushes in one write, then a reply: each one is taken in order.
	value = 44;
	QByteArray burst;
	for (int i = 0; i < 3; ++i)
		burst += peer.push();
	peer.socket->write(burst);
	CHECK(owner.fieldRead() == 44);
	CHECK(await([&] {
		return owner.taken == 8;
	}));
	CHECK(owner.lastValue == 44 && owner.lastSequence == 8 && owner.missed == 0);

	// One whose whole period of 10 ms the device's transmitter was busy shows as missed.
	(void)peer.endpoint.pump(peer.clock += 20, false);
	peer.sendPush();
	CHECK(await([&] {
		return owner.taken == 9;
	}));
	CHECK(owner.missed == 1 && owner.lastSequence == 10);

	// The stop: mode 0 ends the subscription on the device; nothing more is due.
	owner.subscriber.stop();
	CHECK(owner.writeDue(6000));
	CHECK(!peer.endpoint.active() && peer.push().isEmpty());

	CHECK(owner.pushes == peer.sent && owner.taken == 9);
	CHECK(owner.misrouted == 0 && owner.unstamped == 0);
	CHECK(owner.error.isEmpty() && owner.transport.ready());
	owner.transport.close();
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	clockSource.start();
	stream();
	std::printf("Push routing: %u checks, 0 failures\n", checks);
	return 0;
}
