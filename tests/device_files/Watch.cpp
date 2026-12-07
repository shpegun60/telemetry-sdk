// Device-pushed values through a ConnectionSession over real TCP, against the
// native server with its profile and a SubscriptionEndpoint: subscribe.bin
// read as the connection becomes ready, a watch written before any read,
// pushes beside Field reads, the renewal past the first lease, Changed with a
// heartbeat, the stop, a Field the device refuses, the connection's end, and
// a device without subscribe.bin. MIT.
#include <integration/encoded/Subscription.hpp>
#include <integration/qt/ConnectionSession.hpp>
#include <integration/tcp/EncodedProfile.hpp>
#include <integration/tcp/Server.hpp>
#include <resource/protocol/Packets.hpp>
#include <telemetry/Telemetry.hpp>
#include <telemetry/descriptor/Descriptor.hpp>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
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
namespace en = telemetry::integration::encoded;
namespace sw = telemetry::protocol::encoded::subscribe;
namespace cl = telemetry::client;

namespace {
unsigned checks = 0;

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Watch check %u failed at line %d\n", checks, line);
		std::exit(1);
	}
}

#define CHECK(...) check(bool(__VA_ARGS__), __LINE__)

bool await(const std::function<bool()>& done, int milliseconds = 10000)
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

struct Pair {
	std::uint16_t low;
	std::uint16_t high;
};

std::uint32_t value = 42;
std::uint16_t count = 0;
Pair pair{1, 2};
constexpr telemetry::Model model{telemetry::group("test", telemetry::field("Value", value),
                                                  telemetry::field("Count", count),
                                                  telemetry::field("Pair", pair))};
constexpr telemetry::descriptor::Descriptor descriptor{model};
constexpr auto packed = telemetry::descriptor::packDescriptor<descriptor>();
constexpr auto valueId = telemetry::idOf<model, "test/Value">();
constexpr auto countId = telemetry::idOf<model, "test/Count">();
constexpr auto pairId = telemetry::idOf<model, "test/Pair">();

// The device as an application builds it: the profile's files, subscribe.bin
// beside them when it pushes, the server, and a loop that pumps the endpoint
// between replies. One connection per Device.
template<bool Pushes>
class Device {
public:
	QTcpServer listener;
	QPointer<QTcpSocket> socket;
	QTimer loop;
	QElapsedTimer clock;
	alignas(32) std::array<std::byte, model.maxScratch()> scratch{};
	telemetry::Workspace workspace{scratch};
	std::array<std::byte, sw::defaultPushBytes> pushBuffer{};
	alignas(32) std::array<std::byte, 256> pushScratch{};
	telemetry::Workspace pushWorkspace{pushScratch};
	en::SubscriptionEndpoint endpoint{model.view(), pushBuffer, pushWorkspace};
	tcp::EncodedProfile profile{std::span<const std::byte>(packed), descriptor.fingerprint()};

	static auto table(tcp::EncodedProfile& profile, en::SubscriptionEndpoint& endpoint)
	{
		if constexpr (Pushes)
			return resource::filesystem(profile.systemFiles(), endpoint.file());
		else
			return resource::filesystem(profile.systemFiles());
	}

	decltype(table(profile, endpoint)) files = table(profile, endpoint);
	std::unique_ptr<tcp::Server> server;
	std::array<std::byte, 8192> rx{}, tx{};
	QByteArray pending;
	unsigned pushes = 0;

	Device()
	{
		CHECK(listener.listen(QHostAddress::LocalHost, 0));
		QObject::connect(&listener, &QTcpServer::newConnection, &listener, [this] {
			auto* candidate = listener.nextPendingConnection();
			socket = candidate;
			server = std::make_unique<tcp::Server>(model.view(), workspace, profile, files.view(),
			                                       rx, tx);
			QObject::connect(candidate, &QTcpSocket::readyRead, &listener, [this] {
				read();
			});
		});
		clock.start();
		QObject::connect(&loop, &QTimer::timeout, &listener, [this] {
			pump();
		});
		loop.start(5);
	}

	~Device()
	{
		loop.stop();
		if (socket) {
			QObject::disconnect(socket, nullptr, &listener, nullptr);
			socket->abort();
		}
	}

	void read()
	{
		pending += socket->readAll();
		while (!pending.isEmpty()) {
			// A subscription belongs to the session it is written on; with a
			// profile that is known before the first Encoded request.
			endpoint.bind(server->session());
			const auto result =
			    server->receive({reinterpret_cast<const std::byte*>(pending.constData()),
			                     static_cast<std::size_t>(pending.size())});
			pending.remove(0, static_cast<qsizetype>(result.consumed));
			if (result.status == tcp::Status::NeedMore)
				break;
			CHECK(result.status == tcp::Status::Ready);
			const auto bytes = server->reply();
			socket->write(reinterpret_cast<const char*>(bytes.data()),
			              static_cast<qint64>(bytes.size()));
			server->releaseReply();
		}
	}

	// Between replies: every reply is written as it is made, so none waits.
	void pump()
	{
		if (!server || !socket)
			return;
		if (server->closed() || socket->state() != QAbstractSocket::ConnectedState) {
			endpoint.end();
			return;
		}
		endpoint.bind(server->session());
		const auto frame = endpoint.pump(static_cast<std::uint32_t>(clock.elapsed()), true);
		if (frame.empty())
			return;
		socket->write(reinterpret_cast<const char*>(frame.data()),
		              static_cast<qint64>(frame.size()));
		++pushes;
	}
};

using State = qt::ConnectionSession::WatchState;

void connectTo(qt::ConnectionSession& session, quint16 port)
{
	CHECK(session.connectTcpReference(QStringLiteral("127.0.0.1"), port));
	CHECK(await([&] {
		return session.ready() || !session.lastError().isEmpty();
	}));
	CHECK(session.ready());
}

void watching()
{
	Device<true> device;
	qt::ConnectionSession session;
	unsigned changes = 0;
	QObject::connect(&session, &qt::ConnectionSession::watchChanged, &session, [&] {
		++changes;
	});
	connectTo(session, device.listener.serverPort());
	CHECK(await([&] {
		return session.pushSupported();
	}));
	const auto capability = session.pushCapability();
	CHECK(capability && capability->maxItems == sw::defaultMaxItems &&
	      capability->minPeriodMs == 10 && capability->pushBytes == sw::defaultPushBytes &&
	      capability->modes == (sw::modeEvery | sw::modeChanged));

	// Watches the capability does not take: nothing is sent.
	const qt::ConnectionSession::WatchOptions every{sw::Mode::Every, 20, 0, 4000};
	const auto sink = [](const en::PushEvent&, qint64) {
	};
	const std::array<std::uint32_t, 1> one{valueId};
	std::array<std::uint32_t, 33> many{};
	for (std::size_t i = 0; i < many.size(); ++i)
		many[i] = valueId + static_cast<std::uint32_t>(i);
	const std::array<std::uint32_t, 2> twice{valueId, valueId};
	CHECK(!session.watch({}, every, sink));
	CHECK(!session.watch(one, every, {}));
	CHECK(!session.watch(one, {sw::Mode::Every, 5, 0, 4000}, sink));     // below the period
	CHECK(!session.watch(one, {sw::Mode::Every, 20, 0, 2000}, sink));    // a lease under 3 s
	CHECK(!session.watch(one, {sw::Mode::Every, 20, 0, 70000}, sink));   // above the lease
	CHECK(!session.watch(many, every, sink));                            // more than 32
	CHECK(!session.watch(twice, every, sink));                           // an id twice
	CHECK(!session.watch(one, {sw::Mode::Changed, 20, 10, 4000}, sink)); // a heartbeat < period
	CHECK(session.watchState() == State::Off && changes == 0 && !device.endpoint.active());

	// Watched before any read: the profile's session is the device's at once.
	unsigned taken = 0, stamped = 0;
	std::uint32_t last = 0;
	CHECK(session.watch(one, every, [&](const en::PushEvent& event, qint64 arrivalNs) {
		for (const auto item : event.items)
			if (item.id == valueId && item.payload.size() == 4)
				std::memcpy(&last, item.payload.data(), 4);
		stamped += arrivalNs > 0;
		++taken;
	}));
	CHECK(session.watchState() == State::Starting && changes == 1);
	CHECK(await([&] {
		return taken >= 3;
	}));
	CHECK(session.watchState() == State::Running && changes == 2 && device.endpoint.active() &&
	      device.endpoint.items().size() == 1 && last == 42 && stamped == taken);
	value = 43;
	CHECK(await([&] {
		return last == 43;
	}));

	// Requests share the connection: each completes with its own reply.
	unsigned reads = 0, readsOk = 0;
	for (int i = 0; i < 5; ++i) {
		CHECK(session.readFieldValue(
		    valueId, [&](const telemetry::integration::dynamic::DynamicResult& result) noexcept {
			    const auto read = result.value.get<std::uint32_t>();
			    readsOk += result.operation.succeeded() && read && read.value == 43;
		    }));
		++reads;
		settle(15);
	}
	CHECK(await([&] {
		return readsOk == reads;
	}));

	// The renewal at half the lease keeps it past the first lease.
	settle(4500);
	const auto before = taken;
	settle(300);
	CHECK(device.endpoint.active() && taken > before && session.watchState() == State::Running);

	// The session owns subscribe.bin: a write from outside is refused.
	CHECK(session.protocolFile(QStringLiteral("/telemetry/subscribe.bin")));
	const auto index = static_cast<std::uint32_t>(
	    session.discoveredPaths().indexOf(QStringLiteral("/telemetry/subscribe.bin")));
	std::array<std::byte, 64> request{};
	const std::array<std::byte, 4> body{};
	CHECK(resource::protocol::client::makeWrite(request, index, 0, body, true).status ==
	      resource::protocol::client::BuildStatus::Ok);
	CHECK(session
	          .submitResource(request, 16,
	                          [](const cl::ResultView&) noexcept {
	                          })
	          .status == cl::Status::ReadOnly);

	// Changed replaces Every: everything first, then only what changed, and a
	// heartbeat when nothing did.
	std::vector<std::vector<std::uint32_t>> carried;
	unsigned heartbeats = 0;
	const std::array<std::uint32_t, 2> two{valueId, countId};
	CHECK(session.watch(two, {sw::Mode::Changed, 20, 300, 4000},
	                    [&](const en::PushEvent& event, qint64) {
		                    if (event.heartbeat) {
			                    ++heartbeats;
			                    return;
		                    }
		                    std::vector<std::uint32_t> ids;
		                    for (const auto item : event.items)
			                    ids.push_back(item.id);
		                    carried.push_back(ids);
	                    }));
	CHECK(await([&] {
		return !carried.empty();
	}));
	CHECK((carried.front() == std::vector<std::uint32_t>{valueId, countId}));
	count = 9;
	CHECK(await([&] {
		return carried.size() >= 2;
	}));
	CHECK((carried.back() == std::vector<std::uint32_t>{countId}));
	CHECK(await([&] {
		return heartbeats >= 1;
	}));
	CHECK(session.watchState() == State::Running && device.endpoint.items().size() == 2);

	// The stop: the device ends it, and no callback runs after it.
	session.stopWatching();
	CHECK(session.watchState() == State::Off);
	const auto heard = carried.size() + heartbeats;
	CHECK(await([&] {
		return !device.endpoint.active();
	}));
	count = 10;
	settle(400);
	CHECK(carried.size() + heartbeats == heard);

	// A Field the device cannot push is refused by the device, and said so.
	const std::array<std::uint32_t, 1> structOnly{pairId};
	CHECK(session.watch(structOnly, every, sink));
	CHECK(await([&] {
		return session.watchState() == State::Refused;
	}));
	CHECK(!session.watchProblem().isEmpty() && !device.endpoint.active());

	// Watched again after a refusal; the connection's end ends it.
	const auto takenBefore = taken;
	CHECK(session.watch(one, every, [&](const en::PushEvent&, qint64) {
		++taken;
	}));
	CHECK(await([&] {
		return session.watchState() == State::Running && taken > takenBefore;
	}));
	CHECK(session.watchProblem().isEmpty());
	session.disconnect();
	CHECK(await([&] {
		return session.watchState() == State::Off;
	}));
	CHECK(!session.pushSupported() && !session.pushCapability());
}

void withoutPush()
{
	Device<false> device;
	qt::ConnectionSession session;
	connectTo(session, device.listener.serverPort());
	settle(300);
	const std::array<std::uint32_t, 1> one{valueId};
	CHECK(!session.pushSupported() && !session.pushCapability());
	CHECK(!session.watch(one, {}, [](const en::PushEvent&, qint64) {
	}));
	CHECK(session.watchState() == State::Off);
	session.disconnect();
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	watching();
	withoutPush();
	std::printf("Watch: %u checks, 0 failures\n", checks);
	return 0;
}
